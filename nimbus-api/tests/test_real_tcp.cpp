#include <QtTest>
#include <QThread>
#include <QTemporaryDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <deque>
#include <functional>
#include <future>
#include <mutex>
#include <QFile>
#include <future>
#include "nimbus/api/Server.hpp"
#include "nimbus/api/RealCloudEngine.hpp"
#include "nimbus/core/iam/SecureToken.hpp"
#include "nimbus/core/audit/AuditLog.hpp"
#include "nimbus/core/billing/Metering.hpp"
#include "nimbus/core/secretvault/SecretVault.hpp"
#include "nimbus/core/privileges/PrivilegeAnalyzer.hpp"

using namespace nimbus::api;
using namespace nimbus::contracts;
using namespace nimbus::core;
using namespace nimbus::core::iam;
namespace {
QByteArray bytes(const std::string& s) { return QByteArray::fromStdString(s); }
Json decode(const ApiResponse& response) {
    Json result;
    if(!parse(bytes(response.body),result)) throw std::runtime_error("invalid response JSON");
    return result;
}
std::size_t arraySize(const ApiResponse& response) {
    const auto json=decode(response);
    const auto* array=std::get_if<Json::Array>(&json.value);
    if(!array) throw std::runtime_error("expected response array");
    return array->size();
}
QByteArray field(const ApiResponse& response,const char* key) {
    const auto json=decode(response);
    if(!json.object() || !json.object()->count(key) || !json.object()->at(key).string())
        throw std::runtime_error("missing response field");
    return *json.object()->at(key).string();
}
struct Local final : QObject {
    Q_OBJECT
public:
    // All handoffs use this mutex-protected mailbox; Qt only delivers the wake
    // call, keeping the shared-state edge visible to ThreadSanitizer.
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
    ManualSimClock clock{100000};
    ManualSimClock authClock{100000};
    SeededIdGenerator ids{42};
    IamService iam{dir.filePath("iam.sqlite"),authClock};
    audit::AuditLog audit{dir.filePath("audit.sqlite"),QByteArray(32,'a'),clock};
    billing::Meter meter{dir.filePath("meter.sqlite"),clock};
    billing::BillingEngine billing{dir.filePath("billing.sqlite"),meter};
    secrets::SecretStore secrets{dir.filePath("secrets.sqlite"),QByteArray(32,'s'),clock,iam};
    privileges::PrivilegeAnalyzer privileges{iam.store()};
    QByteArray secret=QByteArray::fromHex(randomNonce());
    TenantId tenant,foreign;
    UserId user,other,denied;
    std::unique_ptr<RealCloudEngine> engine;
    std::unique_ptr<Server> server;
    Local() {
        if(!dir.isValid()) throw std::runtime_error("temporary directory");
        tenant=iam.bootstrapTenant("alpha").value();
        foreign=iam.bootstrapTenant("beta").value();
        user=iam.bootstrapUser(tenant,"alice","fictional").value();
        other=iam.bootstrapUser(foreign,"bob","fictional").value();
        denied=iam.bootstrapUser(tenant,"denied","fictional").value();
        for(const auto& pair:{std::make_pair(tenant,user),std::make_pair(foreign,other)}) {
            QJsonObject statement{{"effect","Allow"},{"actions",QJsonArray{
                "nimbus:resource:*","nimbus:audit:*","nimbus:secret:*","nimbus:billing:*",
                "nimbus:iam:*","nimbus:simulation:inject"}},
                {"resources",QJsonArray{QString::fromStdString("nimbus:tenant/"+pair.first.toString()+"/*")}}};
            QJsonObject policy{{"version","2026-10-01"},{"name","integration"},
                {"statements",QJsonArray{statement}},
                {"attachedUsers",QJsonArray{QString::fromStdString(pair.second.toString())}}};
            if(!iam.bootstrapPolicy(pair.first,QJsonDocument(policy).toJson(QJsonDocument::Compact)))
                throw std::runtime_error("bootstrap policy");
            Quota quota; quota.maxVms=100; quota.maxNetworks=100;
            quota.maxCpuMilli=100000; quota.maxRamMiB=100000; quota.maxStorageMiB=1000000;
            billing.setQuota(pair.first,quota);
        }
        iam.sealBootstrap();
        secrets.setAuditSink(&audit);
        restart(true);
        if(!engine->seedDemoTenant(tenant,"alpha"))
            throw std::runtime_error("real engine seed");
    }
    void restart(bool rebuild=false) {
        server.reset();
        if(rebuild) {
            engine.reset();
            engine=std::make_unique<RealCloudEngine>(dir.filePath("engine.sqlite"),clock,ids,&billing,&meter,&audit);
        }
        server=std::make_unique<Server>(iam,authClock,engine.get(),&audit,dir.filePath("api.sqlite"),
            std::map<QByteArray,Credential>{{"alpha",{user,secret}},{"beta",{other,secret}},{"denied",{denied,secret}}});
        if(!server->setApplicationServices({&secrets,&privileges,&billing,user}) || !server->listen())
            throw std::runtime_error("real server start");
    }
};
struct Worker final : QThread {
    std::promise<Local*> ready;
    void run() override {
        try { Local local; ready.set_value(&local); exec(); }
        catch(...) { ready.set_exception(std::current_exception()); }
    }
    ~Worker() override { quit(); wait(); }
};
struct Fixture {
    Worker worker;
    Local* local;
    quint16 port=0;
    QByteArray secret;
    Fixture() {
        auto ready=worker.ready.get_future(); worker.start(); local=ready.get();
        control([&] { port=local->server->port(); secret=local->secret; });
    }
    template<class F> void control(F f) {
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
    ApiResponse call(const char* method,const QByteArray& path,Json::Object params={},const char* key="alpha",unsigned idem=0) {
        ApiRequest request; request.method=method; request.path=path.toStdString();
        request.body=canonical(params).toStdString(); request.keyId=key;
        request.idempotencyKey=idem; request.nonce=randomNonce().toStdString();
        control([&] { request.timestamp=local->authClock.now(); });
        const auto response=TcpApiClient(port,secret,5000).call(request);
        if(!response) throw std::runtime_error(std::string("real TCP transport failed: ")+method+" "+path.toStdString());
        return response.value();
    }
    QByteArray login(const char* key="alpha") {
        const auto response=call("POST","/sessions",{},key);
        if(response.status!=201) throw std::runtime_error("login");
        return field(response,"sessionToken");
    }
    Json::Object creation(const QByteArray& token,unsigned key=1) {
        return {{"sessionToken",token},{"idempotencyKey",std::int64_t(key)},
            {"kind","VirtualMachine"},{"name","tcp-real"},{"image","nimbus/debian:12"},
            {"flavor","standard-1"},{"zone","harmattan-a"},
            {"cpuMilli",100},{"ramMiB",128},{"storageMiB",1000}};
    }
    void restart(bool engine) { control([&] { local->restart(engine); port=local->server->port(); }); }
};
}
class RealTcpTest final : public QObject {
    Q_OBJECT
private slots:
    void absentResourceReactivationCannotBypassQuota() {
        Fixture f;
        const auto token=f.login();
        const auto created=f.call("POST","/resources",f.creation(token,130),"alpha",130);
        QCOMPARE(created.status,201);
        const auto id=field(created,"id");
        QCOMPARE(f.call("POST","/resources/"+id+"/desired",{{"sessionToken",token},
            {"idempotencyKey",131},{"desired",int(DesiredState::Absent)}},"alpha",131).status,200);
        QuotaUsage baseline;
        f.control([&] {
            const auto context=f.local->iam.contextForToken(token.toStdString(),Origin{});
            QVERIFY(context);
            const auto usage=f.local->engine->quotaUsage(context.value());
            QVERIFY(usage);
            baseline=usage.value();
            Quota quota;
            quota.maxCpuMilli=baseline.cpuMilli+150;
            f.local->billing.setQuota(f.local->tenant,quota);
        });
        QCOMPARE(f.call("POST","/resources",f.creation(token,132),"alpha",132).status,201);
        const auto before=f.call("GET","/resources",{{"sessionToken",token}});
        const auto activate=[&](unsigned key) {
            return f.call("POST","/resources/"+id+"/desired",{{"sessionToken",token},
                {"idempotencyKey",std::int64_t(key)},{"desired",int(DesiredState::Running)}},
                "alpha",key);
        };
        QCOMPARE(activate(133).code,ErrorCode::QuotaExceeded);
        QCOMPARE(f.call("GET","/resources",{{"sessionToken",token}}).body,before.body);
        f.control([&] {
            Quota quota;
            quota.maxVms=baseline.vms+1;
            f.local->billing.setQuota(f.local->tenant,quota);
        });
        QCOMPARE(activate(134).code,ErrorCode::QuotaExceeded);
        QCOMPARE(f.call("GET","/resources",{{"sessionToken",token}}).body,before.body);
    }
    void concurrentClientsRespectIdempotencyAndCumulativeQuota() {
        Fixture f;
        const auto token=f.login();
        const auto initial=f.call("GET","/resources",{{"sessionToken",token}});
        QCOMPARE(initial.status,200);
        constexpr unsigned clients=8;
        auto burst=[&](unsigned firstKey,bool sameKey) {
            std::vector<std::future<ApiResponse>> pending;
            for(unsigned i=0;i<clients;++i) {
                const unsigned key=firstKey+(sameKey?0:i);
                pending.push_back(std::async(std::launch::async,[&,key] {
                    return f.call("POST","/resources",f.creation(token,key),"alpha",key);
                }));
            }
            std::vector<ApiResponse> responses;
            for(auto& future:pending) responses.push_back(future.get());
            return responses;
        };
        const auto retries=burst(101,true);
        for(const auto& response:retries) {
            QCOMPARE(response.status,201);
            QCOMPARE(response.body,retries.front().body);
        }
        const auto once=f.call("GET","/resources",{{"sessionToken",token}});
        QCOMPARE(arraySize(once),arraySize(initial)+1);
        f.control([&] {
            const auto context=f.local->iam.contextForToken(token.toStdString(),Origin{});
            QVERIFY(context);
            const auto usage=f.local->engine->quotaUsage(context.value());
            QVERIFY(usage);
            Quota quota;
            quota.maxVms=100; quota.maxNetworks=100;
            quota.maxCpuMilli=usage.value().cpuMilli+150;
            quota.maxRamMiB=100000; quota.maxStorageMiB=1000000;
            f.local->billing.setQuota(f.local->tenant,quota);
        });
        const auto admissions=burst(110,false);
        unsigned accepted=0,refused=0;
        for(const auto& response:admissions) {
            if(response.status==201) ++accepted;
            else {
                QCOMPARE(response.code,ErrorCode::QuotaExceeded);
                ++refused;
            }
        }
        QCOMPARE(accepted,1U);
        QCOMPARE(refused,clients-1);
        const auto after=f.call("GET","/resources",{{"sessionToken",token}});
        QCOMPARE(arraySize(after),arraySize(once)+1);
        f.restart(true);
        QCOMPARE(f.call("GET","/resources",{{"sessionToken",token}}).body,after.body);
        f.control([&] {
            const auto verified=f.local->audit.verifyChain();
            QVERIFY(verified);
            QCOMPARE(verified.value(),std::size_t(0));
        });
    }
    void realFailureAndReplan() {
        Fixture f; const auto token=f.login(), foreign=f.login("beta");
        const auto initial=f.call("GET","/resources",{{"sessionToken",token}});
        QCOMPARE(initial.status,200);
        const auto initialJson=decode(initial);
        const auto* initialRows=std::get_if<Json::Array>(&initialJson.value);
        QVERIFY(initialRows);
        unsigned removalKey=45;
        for(const auto& row:*initialRows) {
            QVERIFY(row.object());
            if(*row.object()->at("kind").string()!="vm") continue;
            const auto key=removalKey++;
            QCOMPARE(f.call("POST","/resources/"+*row.object()->at("id").string()+"/desired",
                {{"sessionToken",token},{"idempotencyKey",std::int64_t(key)},{"desired",1}},
                "alpha",key).status,200);
        }
        QCOMPARE(removalKey,47U);
        const auto created=f.call("POST","/resources",f.creation(token,61),"alpha",61);
        QCOMPARE(created.status,201);
        const auto id=field(created,"id");
        QCOMPARE(f.call("POST","/resources/"+id+"/desired",{{"sessionToken",token},
            {"idempotencyKey",60},{"desired",3}},"alpha",60).status,200);
        const auto original=f.call("GET","/resources/"+id,{{"sessionToken",token}});
        QCOMPARE(original.status,200);
        QCOMPARE(*decode(original).object()->at("desired").integer(),std::int64_t(3));
        const auto host=field(original,"host"); QVERIFY(!host.isEmpty());
        QCOMPARE(f.call("POST","/simulation/advance",{{"sessionToken",foreign},
            {"idempotencyKey",62},{"milliseconds",1}},"beta",62).status,403);
        QCOMPARE(f.call("POST","/simulation/inject",{{"sessionToken",token},{"idempotencyKey",63},
            {"type","host.failed"},{"subject",host},{"detail","{\"reason\":\"integration failure\"}"}},"alpha",63).status,200);
        QCOMPARE(f.call("POST","/simulation/advance",{{"sessionToken",token},{"idempotencyKey",64},
            {"milliseconds",1000}},"alpha",64).status,200);
        f.control([&] {
            QCOMPARE(f.local->authClock.now(),Tick(100000));
            QCOMPARE(f.local->clock.now(),Tick(101000));
        });
        const auto recovered=f.call("GET","/resources/"+id,{{"sessionToken",token}});
        QCOMPARE(recovered.status,200);
        QVERIFY(field(recovered,"host")!=host);
        QCOMPARE(*decode(recovered).object()->at("desired").integer(),
                 *decode(original).object()->at("desired").integer());
        QCOMPARE(*decode(recovered).object()->at("observed").integer(),std::int64_t(ObservedState::Running));
        const auto snapshot=f.call("GET","/snapshot",{{"sessionToken",foreign}},"beta");
        QCOMPARE(snapshot.status,200); QVERIFY(!bytes(snapshot.body).contains(id));
    }
    void realAutoscaleRolloutAndRollback() {
        Fixture f; const auto token=f.login();
        auto params=f.creation(token,71); params["kind"]="Deployment"; params["image"]="v1";
        params["tags"]=Json::Object{{"instances","1"},{"min","1"},{"max","3"},
            {"upThreshold","70"},{"downThreshold","30"},{"cooldownMs","1000"},
            {"creationDelayMs","100"},{"healthTimeoutMs","500"},{"batchSize","1"}};
        const auto created=f.call("POST","/resources",params,"alpha",71);
        QCOMPARE(created.status,201);
        const auto id=field(created,"id"); unsigned key=72;
        auto advance=[&](int milliseconds) {
            const auto k=key++;
            return f.call("POST","/simulation/advance",{{"sessionToken",token},
                {"idempotencyKey",std::int64_t(k)},{"milliseconds",milliseconds}},"alpha",k);
        };
        auto view=[&] { return f.call("GET","/deployments/"+id,{{"sessionToken",token}}); };
        for(int i=0;i<4;++i) QCOMPARE(advance(1000).status,200);
        QCOMPARE(view().status,200);
        QCOMPARE(*decode(view()).object()->at("healthyInstances").integer(),std::int64_t(1));
        {
            const auto k=key++;
            QCOMPARE(f.call("POST","/deployments/"+id+"/load",{{"sessionToken",token},
                {"idempotencyKey",std::int64_t(k)},{"percent",95}},"alpha",k).status,200);
        }
        for(int i=0;i<4;++i) QCOMPARE(advance(1000).status,200);
        QVERIFY(*decode(view()).object()->at("desiredInstances").integer()>1);
        {
            const auto k=key++;
            QCOMPARE(f.call("POST","/deployments/"+id+"/revision",{{"sessionToken",token},
                {"idempotencyKey",std::int64_t(k)},{"revision","v2"}},"alpha",k).status,200);
        }
        for(int i=0;i<12;++i) QCOMPARE(advance(100).status,200);
        QCOMPARE(field(view(),"currentRevision"),QByteArray("v2"));
        {
            const auto k=key++;
            QCOMPARE(f.call("POST","/deployments/"+id+"/revision",{{"sessionToken",token},
                {"idempotencyKey",std::int64_t(k)},{"revision","broken-v3"}},"alpha",k).status,200);
        }
        QCOMPARE(advance(1).status,200);
        QByteArray replica;
        const auto snapshot=decode(view());
        const auto replicas=snapshot.object()->find("replicas");
        QVERIFY(replicas!=snapshot.object()->end());
        const auto* rows=std::get_if<Json::Array>(&replicas->second.value);
        QVERIFY(rows);
        for(const auto& row:*rows) {
            QVERIFY(row.object());
            if(*row.object()->at("revision").string()=="broken-v3") {
                replica=*row.object()->at("id").string(); break;
            }
        }
        QVERIFY(!replica.isEmpty());
        {
            const auto k=key++;
            QCOMPARE(f.call("POST","/deployments/"+id+"/health",{{"sessionToken",token},
                {"idempotencyKey",std::int64_t(k)},{"replicaId",replica},{"healthy",false}},"alpha",k).status,200);
        }
        for(int i=0;i<12;++i) QCOMPARE(advance(100).status,200);
        QVERIFY(*decode(view()).object()->at("rollbacks").integer()>0);
        QCOMPARE(field(view(),"currentRevision"),QByteArray("v2"));
    }
    void realNetworkAddressesAndSchedulerRefusal() {
        Fixture f; const auto token=f.login();
        auto network=f.creation(token,51);
        network["kind"]="Network"; network["name"]="tcp-network";
        network["tags"]=Json::Object{{"nimbus/cidr","10.99.0.0/30"}};
        network["cpuMilli"]=0; network["ramMiB"]=0; network["storageMiB"]=0;
        const auto created=f.call("POST","/resources",network,"alpha",51);
        QCOMPARE(created.status,201);
        const auto id=field(created,"id");
        QCOMPARE(f.call("POST","/networks/"+id+"/configure",
            {{"sessionToken",token},{"idempotencyKey",52},{"cidr","10.99.0.0/30"}},"alpha",52).status,200);
        const auto vm=f.call("POST","/resources",f.creation(token,53),"alpha",53);
        QCOMPARE(vm.status,201);
        const Json::Object allocation{{"sessionToken",token},{"idempotencyKey",54},{"ownerId",field(vm,"id")}};
        const auto address=f.call("POST","/networks/"+id+"/allocate",allocation,"alpha",54);
        QCOMPARE(address.status,200); QVERIFY(field(address,"address").startsWith("10.99.0."));
        QCOMPARE(f.call("POST","/networks/"+id+"/allocate",allocation,"alpha",54).body,address.body);
        const auto before=f.call("GET","/resources",{{"sessionToken",token}});
        f.control([&] {
            Quota quota; quota.maxVms=1000; quota.maxNetworks=1000;
            quota.maxCpuMilli=1000000000; quota.maxRamMiB=1000000000; quota.maxStorageMiB=1000000000;
            f.local->billing.setQuota(f.local->tenant,quota);
        });
        auto impossible=f.creation(token,55); impossible["cpuMilli"]=900000000;
        const auto refused=f.call("POST","/resources",impossible,"alpha",55);
        QVERIFY(refused.status>=400);
        QCOMPARE(f.call("GET","/resources",{{"sessionToken",token}}).body,before.body);
    }
    void realSnapshotExposesRealTopologyAndPersistedFlows() {
        Fixture f; const auto token=f.login();
        auto group=f.creation(token,70);
        group["kind"]="SecurityGroup"; group["name"]="tcp-group";
        group["cpuMilli"]=0; group["ramMiB"]=0; group["storageMiB"]=0;
        const auto groupCreated=f.call("POST","/resources",group,"alpha",70);
        QCOMPARE(groupCreated.status,201);
        const auto groupId=field(groupCreated,"id");
        const Json::Object rule{{"ingress",true},{"protocol","tcp"},
            {"portFrom",443},{"portTo",443},{"cidr","10.99.0.0/30"},{"stateful",true}};
        QCOMPARE(f.call("POST","/security-groups/"+groupId+"/configure",
            {{"sessionToken",token},{"idempotencyKey",71},{"rules",Json::Array{rule}}},"alpha",71).status,200);

        auto network=f.creation(token,72);
        network["kind"]="Network"; network["name"]="tcp-topology-network";
        network["tags"]=Json::Object{{"nimbus/cidr","10.99.0.0/30"}};
        network["cpuMilli"]=0; network["ramMiB"]=0; network["storageMiB"]=0;
        const auto networkCreated=f.call("POST","/resources",network,"alpha",72);
        QCOMPARE(networkCreated.status,201);
        const auto networkId=field(networkCreated,"id");
        QCOMPARE(f.call("POST","/networks/"+networkId+"/configure",
            {{"sessionToken",token},{"idempotencyKey",73},{"cidr","10.99.0.0/30"}},"alpha",73).status,200);

        auto machine=f.creation(token,74);
        machine["name"]="tcp-topology-vm";
        machine["tags"]=Json::Object{{"nimbus/securityGroup",groupId}};
        const auto machineCreated=f.call("POST","/resources",machine,"alpha",74);
        QCOMPARE(machineCreated.status,201);
        const auto vmId=field(machineCreated,"id");
        QCOMPARE(f.call("POST","/networks/"+networkId+"/allocate",
            {{"sessionToken",token},{"idempotencyKey",75},{"ownerId",vmId}},"alpha",75).status,200);

        const auto traffic=[&](int port,unsigned key) {
            return f.call("POST","/resources/"+vmId+"/traffic",{{"sessionToken",token},
                {"idempotencyKey",std::int64_t(key)}, {"ingress",true},{"protocol","tcp"},
                {"port",port},{"remote","10.99.0.2"}},"alpha",key);
        };
        const auto allowed=traffic(443,76);
        QCOMPARE(allowed.status,200);
        QCOMPARE(std::get<bool>(decode(allowed).object()->at("allowed").value), true);
        const auto denied=traffic(22,77);
        QCOMPARE(denied.status,200);
        QCOMPARE(std::get<bool>(decode(denied).object()->at("allowed").value), false);

        qsizetype persisted=0;
        const auto inspect=[&](const QByteArray& body) {
            const auto document=QJsonDocument::fromJson(body).object();
            const auto nodes=document.value("nodes").toArray();
            const auto links=document.value("links").toArray();
            const auto flows=document.value("flows").toArray();
            auto nodeId=[&](const QByteArray& id) {
                for(const auto& node:nodes) if(node.toObject().value("id").toString().toUtf8()==id) return true;
                return false;
            };
            auto link=[&](const QByteArray& from,const QByteArray& to) {
                for(const auto& value:links) {
                    const auto item=value.toObject();
                    if(item.value("from").toString().toUtf8()==from &&
                       item.value("to").toString().toUtf8()==to) return true;
                }
                return false;
            };
            QVERIFY(nodeId(groupId)); QVERIFY(nodeId(networkId));
            QVERIFY(link(vmId,groupId)); QVERIFY(link(networkId,vmId));
            bool allowedFlow=false, deniedFlow=false;
            for(const auto& value:flows) {
                const auto item=value.toObject();
                if(item.value("resource").toString().toUtf8()!=vmId) continue;
                if(item.value("port").toInt()==443 && item.value("allowed").toBool()) allowedFlow=true;
                if(item.value("port").toInt()==22 && !item.value("allowed").toBool()) deniedFlow=true;
            }
            QVERIFY(allowedFlow); QVERIFY(deniedFlow);
            persisted=flows.size();
        };
        const auto snapshot=f.call("GET","/snapshot",{{"sessionToken",token}});
        QCOMPARE(snapshot.status,200);
        inspect(bytes(snapshot.body));
        QVERIFY(persisted>=2);

        f.restart(false);
        const auto restartedToken=f.login();
        const auto restarted=f.call("GET","/snapshot",{{"sessionToken",restartedToken}});
        QCOMPARE(restarted.status,200);
        inspect(bytes(restarted.body));
        QCOMPARE(persisted,qsizetype{2});

        const auto foreignToken=f.login("beta");
        const auto foreign=f.call("GET","/snapshot",{{"sessionToken",foreignToken}},"beta");
        QCOMPARE(foreign.status,200);
        QVERIFY(!bytes(foreign.body).contains(vmId));
        QCOMPARE(QJsonDocument::fromJson(bytes(foreign.body)).object().value("flows").toArray().size(),qsizetype{0});
    }
    void realPrivilegesSecretsAndBilling() {
        Fixture f; const auto token=f.login(), denied=f.login("denied"), foreign=f.login("beta");
        const Json::Object document{{"version","2026-10-01"},{"name","tcp-policy"},
            {"statements",Json::Array{Json::Object{{"effect","Allow"},
                {"actions",Json::Array{"nimbus:resource:read"}},
                {"resources",Json::Array{"nimbus:tenant/"+bytes(f.local->tenant.toString())+"/*"}}}}}};
        QCOMPARE(f.call("POST","/policies/validate",{{"sessionToken",token},{"document",document}}).status,200);
        QCOMPARE(f.call("POST","/policies/validate",{{"sessionToken",denied},{"document",document}},"denied").status,403);
        QCOMPARE(f.call("POST","/policies",{{"sessionToken",token},{"idempotencyKey",30},
            {"document",document}},"alpha",30).status,201);
        QCOMPARE(f.call("POST","/privileges/simulate",{{"sessionToken",token},{"question","Can I read resources?"}}).status,200);
        QCOMPARE(f.call("POST","/privileges/simulate",{{"sessionToken",denied},{"question","Can I read resources?"}},"denied").status,403);
        QCOMPARE(f.call("GET","/privileges",{{"sessionToken",token}}).status,200);
        QCOMPARE(f.call("GET","/privileges",{{"sessionToken",denied}},"denied").status,403);
        const auto stored=f.call("POST","/secrets",{{"sessionToken",token},{"idempotencyKey",31},
            {"name","fictional-tcp"},{"plaintext","fictional-value-only"}},"alpha",31);
        QCOMPARE(stored.status,201);
        const auto id=field(stored,"id");
        const auto listed=f.call("GET","/secrets",{{"sessionToken",token}});
        QCOMPARE(listed.status,200); QVERIFY(bytes(listed.body).contains(id));
        QVERIFY(!bytes(listed.body).contains("fictional-value-only"));
        const auto value=f.call("GET","/secrets/"+id,{{"sessionToken",token}});
        QCOMPARE(value.status,200); QCOMPARE(field(value,"plaintext"),QByteArray("fictional-value-only"));
        QCOMPARE(f.call("GET","/secrets/"+id,{{"sessionToken",foreign}},"beta").status,404);
        QCOMPARE(f.call("POST","/secrets/"+id+"/rotate",{{"sessionToken",token},{"idempotencyKey",32}},"alpha",32).status,200);
        const auto versions=f.call("GET","/secrets/"+id+"/versions",{{"sessionToken",token}});
        QCOMPARE(versions.status,200); QCOMPARE(arraySize(versions),std::size_t(2));
        const Json::Object period{{"sessionToken",token},{"from",0},{"to",200000}};
        const auto invoice=f.call("GET","/billing/invoice",period);
        const auto recompute=f.call("GET","/billing/recompute",period);
        QCOMPARE(invoice.status,200); QCOMPARE(recompute.status,200);
        QCOMPARE(*decode(invoice).object()->at("total").integer(),*decode(recompute).object()->at("total").integer());
        const auto pdf=f.call("GET","/billing/invoice.pdf",period);
        QCOMPARE(pdf.status,200); QVERIFY(QByteArray::fromBase64(field(pdf,"pdfBase64")).startsWith("%PDF"));
        QCOMPARE(f.call("GET","/billing/invoice",{{"sessionToken",denied},{"from",0},{"to",200000}},"denied").status,403);
        const auto journal=f.call("GET","/audit",{{"sessionToken",token}});
        QCOMPARE(journal.status,200); QVERIFY(!bytes(journal.body).contains("fictional-value-only"));
        f.control([&] {
            for(const auto* name:{"secrets.sqlite","secrets.sqlite-wal","api.sqlite","api.sqlite-wal",
                                 "audit.sqlite","audit.sqlite-wal"}) {
                QFile file(f.local->dir.filePath(name));
                if(!file.exists()) continue;
                QVERIFY(file.open(QIODevice::ReadOnly));
                QVERIFY(!file.readAll().contains("fictional-value-only"));
            }
        });
    }
    void cumulativeQuotaRefusesBeforeEffect() {
        Fixture f; const auto token=f.login();
        const auto initial=f.call("GET","/resources",{{"sessionToken",token}});
        QCOMPARE(initial.status,200);
        std::int64_t cpu=0,ram=0,storage=0;
        f.control([&] {
            const auto context=f.local->iam.contextForToken(token.toStdString(),Origin{});
            QVERIFY(context);
            const auto rows=f.local->engine->listResources(context.value(),ResourceFilter{});
            QVERIFY(rows);
            for(const auto& row:rows.value()) {
                cpu+=row.capacity.cpuMilli; ram+=row.capacity.ramMiB; storage+=row.capacity.storageMiB;
            }
            Quota quota; quota.maxVms=100; quota.maxNetworks=100;
            quota.maxCpuMilli=cpu+150; quota.maxRamMiB=ram+10000; quota.maxStorageMiB=storage+10000;
            f.local->billing.setQuota(f.local->tenant,quota);
        });
        QCOMPARE(f.call("POST","/resources",f.creation(token,41),"alpha",41).status,201);
        const auto accepted=f.call("GET","/resources",{{"sessionToken",token}});
        const auto refused=f.call("POST","/resources",f.creation(token,42),"alpha",42);
        QVERIFY(refused.status>=400);
        QCOMPARE(f.call("GET","/resources",{{"sessionToken",token}}).body,accepted.body);
        QCOMPARE(arraySize(accepted),arraySize(initial)+1);
    }
    void createReadIsolationAndJournal() {
        Fixture f; const auto token=f.login(), foreign=f.login("beta"), denied=f.login("denied");
        const auto before=f.call("GET","/resources",{{"sessionToken",token}});
        QCOMPARE(before.status,200);
        const auto created=f.call("POST","/resources",f.creation(token), "alpha",1);
        QCOMPARE(created.status,201);
        const auto id=field(created,"id");
        const auto read=f.call("GET","/resources/"+id,{{"sessionToken",token}});
        QCOMPARE(read.status,200);
        QVERIFY(bytes(read.body).contains("tcp-real"));
        const auto after=f.call("GET","/resources",{{"sessionToken",token}});
        QCOMPARE(after.status,200);
        QCOMPARE(arraySize(after),arraySize(before)+1);
        QCOMPARE(f.call("GET","/resources/"+id,{{"sessionToken",foreign}},"beta").status,404);
        const auto foreignList=f.call("GET","/resources",{{"sessionToken",foreign}},"beta");
        QCOMPARE(foreignList.status,200); QVERIFY(!bytes(foreignList.body).contains(id));
        QCOMPARE(f.call("GET","/resources/"+id,{{"sessionToken",denied}},"denied").status,403);
        QCOMPARE(f.call("POST","/resources",f.creation(denied,2),"denied",2).status,403);
        const auto journal=f.call("GET","/audit",{{"sessionToken",token}});
        QCOMPARE(journal.status,200);
        QVERIFY(bytes(journal.body).contains(bytes(created.requestId)));
        QVERIFY(!bytes(journal.body).contains(token));
        f.control([&] {
            const auto chain=f.local->audit.verifyChain();
            QVERIFY(chain); QCOMPARE(chain.value(),std::size_t(0));
        });
    }
    void durableIdempotencyAcrossServerAndEngineRestart() {
        Fixture f; const auto token=f.login();
        auto params=f.creation(token,8);
        const auto created=f.call("POST","/resources",params,"alpha",8);
        QCOMPARE(created.status,201);
        const auto before=f.call("GET","/resources",{{"sessionToken",token}});
        for(const bool rebuild:{false,true}) {
            f.restart(rebuild);
            const auto retry=f.call("POST","/resources",params,"alpha",8);
            QCOMPARE(retry.status,201); QCOMPARE(retry.body,created.body);
            QCOMPARE(f.call("GET","/resources",{{"sessionToken",token}}).body,before.body);
            QCOMPARE(f.call("GET","/resources/"+field(created,"id"),{{"sessionToken",token}}).status,200);
        }
        params["name"]="changed";
        QCOMPARE(f.call("POST","/resources",params,"alpha",8).status,409);
        QCOMPARE(f.call("GET","/resources",{{"sessionToken",token}}).body,before.body);
    }
};
QTEST_MAIN(RealTcpTest)
#include "test_real_tcp.moc"
