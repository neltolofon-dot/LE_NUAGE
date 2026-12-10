#include <QtTest>
#include <QThread>
#include <QTemporaryDir>
#include <QJsonDocument>
#include <QJsonArray>
#include <deque>
#include <functional>
#include <future>
#include <mutex>
#include "nimbus/api/Server.hpp"
#include "nimbus/core/audit/AuditLog.hpp"
#include "nimbus/core/billing/Metering.hpp"
using namespace nimbus::api;
using namespace nimbus::contracts;
using namespace nimbus::core::iam;
namespace {
// Explicit test double: only verifies API clock selection, not the real engine.
struct ClockEngine final : ICloudEngine {
    ManualSimClock time{1000};
    Result<std::vector<ResourceSnapshot>> listResources(const AuthContext&,const ResourceFilter&) const override { return std::vector<ResourceSnapshot>{}; }
    Result<ResourceSnapshot> getResource(const AuthContext&,const ResourceId&) const override { return Error{ErrorCode::NotFound,""}; }
    Result<ResourceId> createResource(const AuthContext&,const ResourceSpec&,const std::string&) override { return Error{ErrorCode::Unavailable,""}; }
    Result<void> setDesiredState(const AuthContext&,const ResourceId&,DesiredState) override { return Error{ErrorCode::Unavailable,""}; }
    Result<PlacementDecision> previewPlacement(const AuthContext&,const PlacementRequest&) const override { return Error{ErrorCode::Unavailable,""}; }
    Result<ConsoleSnapshot> snapshot(const AuthContext&) const override { return Error{ErrorCode::Unavailable,""}; }
    Result<PlatformUtilization> utilization(const AuthContext&) const override { return Error{ErrorCode::Unavailable,""}; }
    void inject(const SimulationEvent&) override {}
    ISimClock& clock() noexcept override { return time; }
};
struct Local : QObject {
    Q_OBJECT
public:
    // Mutex-protected mailbox: Qt wakes the worker thread, standard
    // synchronization publishes the job and its captured state.
    std::mutex mailboxMutex;
    std::deque<std::function<void()>> mailbox;
    Q_INVOKABLE void drainMailbox() {
        for (;;) {
            std::function<void()> job;
            {
                std::lock_guard<std::mutex> lock(mailboxMutex);
                if (mailbox.empty()) return;
                job = std::move(mailbox.front());
                mailbox.pop_front();
            }
            job();
        }
    }
    QTemporaryDir dir;
    ManualSimClock clock{1800000000000LL};
    IamService iam{dir.filePath("iam"),clock};
    nimbus::core::audit::AuditLog audit{dir.filePath("audit"),QByteArray(32,'a'),clock};
    QByteArray secret=QByteArray(32,'k');
    TenantId tenant=iam.bootstrapTenant("local").value();
    TenantId foreign=iam.bootstrapTenant("foreign").value();
    UserId admin=iam.bootstrapUser(tenant,"admin","ref").value();
    UserId denied=iam.bootstrapUser(tenant,"denied","ref").value();
    UserId outsider=iam.bootstrapUser(foreign,"FOREIGN_PRIVATE","ref").value();
    PermissionBound bound;
    RoleId deniedRole=iam.bootstrapRole(tenant,"denied-role",bound).value();
    ClockEngine engine;
    nimbus::core::billing::Meter meter{dir.filePath("meter"),engine.time};
    nimbus::core::billing::BillingEngine billing{dir.filePath("billing"),meter};
    Server server{iam,clock,&engine,&audit,dir.filePath("api"),
        {{"admin",{admin,secret}},{"denied",{denied,secret}}}};
    Local() {
        QJsonObject statement{{"effect","Allow"},{"actions",QJsonArray{"nimbus:iam:identity:read",
            "nimbus:iam:identity:write","nimbus:iam:policy:read","nimbus:iam:policy:write","nimbus:iam:analyze",
            "nimbus:billing:read","nimbus:audit:read"}},
            {"resources",QJsonArray{QString::fromStdString("nimbus:tenant/"+tenant.toString()+"/*")}}};
        QJsonObject policy{{"version","2026-10-01"},{"name","admin"},{"statements",QJsonArray{statement}},
            {"attachedUsers",QJsonArray{QString::fromStdString(admin.toString())}}};
        if(!iam.bootstrapPolicy(tenant,QJsonDocument(policy).toJson())) throw std::runtime_error("policy");
        auto denyPolicy=policy;
        denyPolicy["name"]="explicit-deny";
        auto denyStatement=statement;
        denyStatement["effect"]="Deny";
        denyPolicy["statements"]=QJsonArray{statement,denyStatement};
        denyPolicy["attachedUsers"]=QJsonArray{QString::fromStdString(denied.toString())};
        denyPolicy["attachedRoles"]=QJsonArray{QString::fromStdString(deniedRole.toString())};
        if(!iam.bootstrapPolicy(tenant,QJsonDocument(denyPolicy).toJson())) throw std::runtime_error("deny policy");
        iam.sealBootstrap();
        ApplicationServices services; services.billing=&billing;
        if(!server.setApplicationServices(services)) throw std::runtime_error("services");
        UsageEvent usage; usage.tenant=tenant; usage.periodStart=0; usage.periodEnd=1000; usage.cpuSeconds=600;
        usage.resource=ResourceId(admin.raw()); usage.templateName="clock-test";
        meter.record(usage);
        if(!server.listen()) throw std::runtime_error("listen");
    }
};
struct Worker : QThread {
    std::promise<Local*> ready;
    void run() override {
        try { Local local; ready.set_value(&local); exec(); }
        catch(...) { ready.set_exception(std::current_exception()); }
    }
    ~Worker() override { quit(); wait(); }
};
template<typename F> void control(Local* local,F f) {
    std::promise<void> done;
    auto ready=done.get_future();
    std::exception_ptr error;
    {
        std::lock_guard<std::mutex> lock(local->mailboxMutex);
        local->mailbox.emplace_back([&]{
            try { f(); } catch(...) { error=std::current_exception(); }
            done.set_value();
        });
    }
    if(!QMetaObject::invokeMethod(local,"drainMailbox",Qt::QueuedConnection))
        throw std::runtime_error("worker unavailable");
    ready.get();
    if(error) std::rethrow_exception(error);
}
}
class ConsoleApiTest : public QObject {
    Q_OBJECT
private slots:
    void identityIsolationAndDurableCommands() {
        Worker worker; auto ready=worker.ready.get_future(); worker.start(); auto* local=ready.get();
        quint16 port=0;
        control(local,[&]{port=local->server.port();});
        auto call=[&](const char* method,const char* path,Json::Object params={},const char* actor="admin",int key=0) {
            ApiRequest request; request.method=method; request.path=path; request.keyId=actor;
            request.timestamp=1800000000000LL; request.nonce=randomNonce().toStdString(); request.idempotencyKey=key;
            request.body=canonical(params).toStdString();
            TcpApiClient client(port,QByteArray(32,'k'));
            const auto response=client.call(request);
            if(!response) throw std::runtime_error("call");
            return response.value();
        };
        auto token=[&](const char* actor) {
            const auto response=call("POST","/sessions",{},actor);
            Json body; if(!parse(QByteArray::fromStdString(response.body),body)) throw std::runtime_error("login");
            return *body.object()->at("sessionToken").string();
        };
        const auto admin=token("admin"),denied=token("denied");
        const auto dashboard=call("GET","/dashboard",{{"sessionToken",admin}});
        QCOMPARE(dashboard.status,200);
        Json dashboardBody;
        QVERIFY(parse(QByteArray::fromStdString(dashboard.body),dashboardBody));
        QCOMPARE(*dashboardBody.object()->at("at").integer(),std::int64_t(1000));
        Money expectedCost=0;
        control(local,[&]{expectedCost=local->billing.invoice(local->tenant,0,1000).value().total;});
        QVERIFY(expectedCost>0);
        QCOMPARE(*dashboardBody.object()->at("cost").integer(),expectedCost);
        QCOMPARE(call("GET","/identity",{{"sessionToken",denied}},"denied").status,403);
        QCOMPARE(call("GET","/quotas",{{"sessionToken",denied}},"denied").status,403);
        QCOMPARE(call("POST","/quotas",{{"sessionToken",denied},{"idempotencyKey",40}},"denied",40).status,403);
        QCOMPARE(call("GET","/usage",{{"sessionToken",denied},{"from",0},{"to",100000}},"denied").status,403);
        QCOMPARE(call("GET","/dashboard",{{"sessionToken",denied}},"denied").status,403);
        auto response=call("GET","/identity",{{"sessionToken",admin}});
        QCOMPARE(response.status,200);
        QVERIFY(response.body.find("FOREIGN_PRIVATE")==std::string::npos);
        QVERIFY(response.body.find("secretRef")==std::string::npos);
        QVERIFY(response.body.find("sessionToken")==std::string::npos);
        Json::Object create{{"sessionToken",admin},{"idempotencyKey",41},{"name","new-user"}};
        response=call("POST","/identity/users",create,"admin",41);
        QCOMPARE(response.status,201);
        QCOMPARE(call("POST","/identity/users",create,"admin",41).body,response.body);
        QCOMPARE(call("POST","/identity/groups",create,"admin",41).status,409);
        create["tenant"]=QByteArray::fromStdString(local->foreign.toString());
        QCOMPARE(call("POST","/identity/users",create,"admin",42).status,400);
        QByteArray outsider;
        control(local,[&]{outsider=QByteArray::fromStdString(local->outsider.toString());});
        QCOMPARE(call("POST","/identity/group-members",{{"sessionToken",admin},{"idempotencyKey",43},
            {"userId",outsider},{"groupId",outsider}},"admin",43).status,404);
        response=call("GET","/policies",{{"sessionToken",denied}},"denied");
        QCOMPARE(response.status,200);
        QCOMPARE(response.body,std::string("{\"policies\":[]}"));
        QCOMPARE(call("POST","/permissions/simulate",{{"sessionToken",admin},{"actorId",outsider},
            {"resourceId",outsider},{"action","nimbus:resource:read"}}).status,404);
        response=call("GET","/policies",{{"sessionToken",admin}});
        QCOMPARE(response.status,200);
        Json listed;
        QVERIFY(parseResponse(QByteArray::fromStdString(response.body),listed));
        const auto* documents=std::get_if<Json::Array>(&listed.object()->at("policies").value);
        QVERIFY(documents && !documents->empty());
        const auto selected=std::find_if(documents->begin(),documents->end(),[](const Json& item){
            return *item.object()->at("name").string()=="explicit-deny";
        });
        QVERIFY(selected!=documents->end());
        auto document=*selected;
        const auto usersBefore=canonical(document.object()->at("attachedUsers"));
        const auto rolesBefore=canonical(document.object()->at("attachedRoles"));
        QVERIFY(usersBefore!="[]");
        QVERIFY(rolesBefore!="[]");
        const auto originalId=*document.object()->at("id").string();
        std::get<Json::Object>(document.value)["name"]="updated-policy";
        response=call("POST","/policies",{{"sessionToken",admin},{"idempotencyKey",44},{"document",document}},"admin",44);
        QCOMPARE(response.status,201);
        QVERIFY(response.body.find(originalId.toStdString())!=std::string::npos);
        response=call("GET","/policies",{{"sessionToken",admin}});
        QVERIFY(parseResponse(QByteArray::fromStdString(response.body),listed));
        const auto& updated=*std::get_if<Json::Array>(&listed.object()->at("policies").value);
        const auto found=std::find_if(updated.begin(),updated.end(),[&](const Json& item){
            return *item.object()->at("id").string()==originalId;
        });
        QVERIFY(found!=updated.end());
        QCOMPARE(canonical(found->object()->at("attachedUsers")),usersBefore);
        QCOMPARE(canonical(found->object()->at("attachedRoles")),rolesBefore);
        QCOMPARE(call("GET","/identity",{{"sessionToken",denied}},"denied").status,403);
        QCOMPARE(call("POST","/permissions/simulate",{{"sessionToken",denied},{"actorId",outsider},
            {"resourceId",outsider},{"action","nimbus:resource:read"}},"denied").status,403);
    }
};
QTEST_GUILESS_MAIN(ConsoleApiTest)
#include "test_console_api.moc"
