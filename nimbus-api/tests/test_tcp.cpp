#include <QtTest>
#include <QThread>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QCryptographicHash>
#include <QSqlQuery>
#include <QFile>
#include <deque>
#include <functional>
#include <future>
#include <mutex>
#include "nimbus/api/Server.hpp"
#include "nimbus/core/iam/SecureToken.hpp"
#include "nimbus/core/audit/AuditLog.hpp"
using namespace nimbus::api;
using namespace nimbus::contracts;
using namespace nimbus::core::iam;
namespace {
QByteArray b(const std::string& s) { return QByteArray::fromStdString(s); }
// Explicit local TEST engine, survives Server recreation inside the worker.
// Not Steve's scheduler/reconciler, never linked in production.
struct TestEngine final : ICloudEngine {
    ManualSimClock& time;
    std::vector<ResourceSnapshot> rows;
    int effects=0;
    bool failRead=false;
    explicit TestEngine(ManualSimClock& c):time(c) {}
    Result<std::vector<ResourceSnapshot>> listResources(const AuthContext& c,const ResourceFilter&) const override {
        std::vector<ResourceSnapshot> out;
        for(const auto& r:rows) if(r.tenant==c.tenant) out.push_back(r);
        return out;
    }
    Result<ResourceSnapshot> getResource(const AuthContext& c,const ResourceId& id) const override {
        if(failRead) return Error{ErrorCode::StorageFailure,"private database detail"};
        for(const auto& r:rows) if(r.tenant==c.tenant && r.id==id) return r;
        return Error{ErrorCode::NotFound,""};
    }
    Result<ResourceId> createResource(const AuthContext& c,const ResourceSpec& s,const std::string&) override {
        ++effects; ResourceSnapshot r; r.id=makeSecureId<ResourceId>(); r.tenant=c.tenant;
        r.kind=s.kind; r.name=s.name; rows.push_back(r); return r.id;
    }
    Result<void> setDesiredState(const AuthContext&,const ResourceId&,DesiredState) override { return Error{ErrorCode::Unavailable,""}; }
    Result<PlacementDecision> previewPlacement(const AuthContext&,const PlacementRequest&) const override { return Error{ErrorCode::Unavailable,""}; }
    Result<ConsoleSnapshot> snapshot(const AuthContext&) const override { return Error{ErrorCode::Unavailable,""}; }
    Result<PlatformUtilization> utilization(const AuthContext&) const override { return Error{ErrorCode::Unavailable,""}; }
    void inject(const SimulationEvent&) override {}
    ISimClock& clock() noexcept override { return time; }
};
struct TestAudit final : IAuditLog {
    nimbus::core::audit::AuditLog real;
    TestAudit(const QString& path,const ISimClock& clock):real(path,QByteArray(32,'a'),clock) {}
    bool fail=false;
    int calls=0, failAt=-1;
    std::vector<AuditEvent> events;
    AuditEvent attempted;
    Result<void> append(const AuditEvent& e) override {
        ++calls;
        attempted=e;
        if(fail || calls==failAt) return Error{ErrorCode::Unavailable,""};
        const auto result=real.append(e);
        if(result) events.push_back(e);
        return result;
    }
    Result<std::vector<AuditEvent>> query(const AuditQuery& q) const override { return real.query(q); }
    Result<std::vector<Anomaly>> anomalies(const TenantId& t) const override { return real.anomalies(t); }
    Result<std::size_t> verifyChain() const override { return real.verifyChain(); }
};
struct Local : QObject {
    Q_OBJECT
public:
    // Jobs cross the thread boundary through this mutex-protected mailbox.
    // Qt's event queue only wakes the worker; it never carries user data, so
    // the happens-before edge is visible to ThreadSanitizer.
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
    IamService iam{dir.filePath("iam.sqlite"),clock};
    TestEngine engine{clock};
    TestAudit audit{dir.filePath("audit.sqlite"),clock};
    QByteArray secret=QByteArray::fromHex(randomNonce());
    UserId user,other,peer,denied;
    RoleId role,foreignRole;
    TenantId tenant,foreign;
    std::unique_ptr<Server> server;
    Limits limits;
    Local() {
        tenant=iam.bootstrapTenant("alpha").value(); foreign=iam.bootstrapTenant("beta").value();
        user=iam.bootstrapUser(tenant,"alice","ref").value();
        peer=iam.bootstrapUser(tenant,"bob","ref").value();
        other=iam.bootstrapUser(foreign,"carol","ref").value();
        denied=iam.bootstrapUser(tenant,"denied","ref").value();
        PermissionBound bound; bound.maxActions={"nimbus:resource:read"};
        role=iam.bootstrapRole(tenant,"reader",bound).value();
        foreignRole=iam.bootstrapRole(foreign,"foreign",bound).value();
        for(const auto& pair:{std::make_pair(tenant,std::vector<UserId>{user,peer}),std::make_pair(foreign,std::vector<UserId>{other})}) {
            QJsonArray users;
            for(auto id:pair.second) users.append(QString::fromStdString(id.toString()));
            QJsonObject statement{{"effect","Allow"},{"actions",QJsonArray{"nimbus:audit:read","nimbus:resource:read","nimbus:resource:create","nimbus:iam:session:revoke","nimbus:iam:role:assume","nimbus:iam:policy:write"}},
                                  {"resources",QJsonArray{QString::fromStdString("nimbus:tenant/"+pair.first.toString()+"/*")}}};
            QJsonObject p{{"version","2026-10-01"},{"name","allow"},{"statements",QJsonArray{statement}},{"attachedUsers",users}};
            if(!iam.bootstrapPolicy(pair.first,QJsonDocument(p).toJson(QJsonDocument::Compact))) throw std::runtime_error("policy");
        }
        iam.sealBootstrap(); restart();
    }
    void restart() {
        server.reset();
        server=std::make_unique<Server>(iam,clock,&engine,&audit,dir.filePath("api.sqlite"),
                                       std::map<QByteArray,Credential>{{"alpha",{user,secret}},{"beta",{other,secret}},{"peer",{peer,secret}},{"denied",{denied,secret}}},limits);
        if(!server->listen()) throw std::runtime_error("listen");
    }
};
struct Worker final : QThread {
    std::promise<Local*> promise;
    void run() override {
        try { Local local; promise.set_value(&local); exec(); }
        catch(...) { promise.set_exception(std::current_exception()); }
    }
    ~Worker() override { quit(); wait(); }
};
struct Fixture {
    Worker worker;
    Local* local;
    quint16 port;
    QByteArray secret;
    Fixture() {
        auto ready=worker.promise.get_future(); worker.start(); local=ready.get();
        control([&] { port=local->server->port(); secret=local->secret; });
    }
    template<typename F> void control(F f) {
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
    void restart() { control([&] { local->restart(); port=local->server->port(); }); }
    ApiRequest request(const char* method,const QByteArray& path,const Json::Object& params={},const char* key="alpha") {
        ApiRequest r; r.method=method; r.path=path.toStdString(); r.body=canonical(params).toStdString();
        r.keyId=key; r.nonce=randomNonce().toStdString(); control([&] { r.timestamp=local->clock.now(); }); return r;
    }
    ApiResponse call(ApiRequest r,QByteArray signing={}) {
        TcpApiClient client(port,signing.isEmpty()?secret:signing,2000);
        const auto result=client.call(r);
        if(!result) throw std::runtime_error("TCP client call failed");
        return result.value();
    }
    Json::Object login(const char* key="alpha") {
        auto r=call(request("POST","/sessions",{},key));
        if(r.status!=201) throw std::runtime_error("login refused "+std::to_string(r.status));
        Json j; if(!parse(b(r.body),j)||!j.object()) throw std::runtime_error("body");
        return *j.object();
    }
};
QByteArray field(const Json::Object& o,const char* k) { return *o.at(k).string(); }
Json::Object creation(const QByteArray& token,int key=1) {
    return {{"sessionToken",token},{"idempotencyKey",key},{"kind","VirtualMachine"},{"name","test"},
            {"cpuMilli",100},{"ramMiB",128},{"storageMiB",1000}};
}
QByteArray envelope(const ApiRequest& r,const QByteArray& secret) {
    Json p; parse(b(r.body),p);
    Json::Object e{{"method",b(r.method)},{"path",b(r.path)},{"params",p},{"keyId",b(r.keyId)},
                   {"timestamp",r.timestamp},{"nonce",b(r.nonce)},{"idempotencyKey",std::int64_t(r.idempotencyKey)}};
    e["signatureHex"]=hmac(secret,signedBytes(e));
    return frame(canonical(e));
}
}
class TcpTest : public QObject {
    Q_OBJECT
private slots:
    void realJournalTamperFailsClosed() {
        Fixture f;
        const auto token=field(f.login(),"sessionToken");
        f.control([&] {
            const auto name=QString::fromLatin1(randomNonce());
            {
                auto db=QSqlDatabase::addDatabase("QSQLITE",name);
                db.setDatabaseName(f.local->dir.filePath("audit.sqlite"));
                QVERIFY(db.open());
                QSqlQuery q(db);
                QVERIFY(q.exec("UPDATE audit_events SET path='/tampered' WHERE sequence=1"));
                db.close();
            }
            QSqlDatabase::removeDatabase(name);
            const auto broken=f.local->audit.verifyChain();
            QVERIFY(broken); QCOMPARE(broken.value(),std::size_t(1));
        });
        QCOMPARE(f.call(f.request("POST","/sessions")).status,503);
        QCOMPARE(f.call(f.request("GET","/audit",{{"sessionToken",token}})).status,503);
    }
    void realJournalRoutesAndCorrelation() {
        Fixture f;
        auto login=f.request("POST","/sessions");
        const auto issued=f.call(login);
        QCOMPARE(issued.status,201);
        QCOMPARE(issued.requestId.size(),std::size_t(64));
        Json session; QVERIFY(parse(b(issued.body),session));
        const auto token=field(*session.object(),"sessionToken");
        const auto foreign=f.login("beta");
        const auto denied=f.login("denied");
        QCOMPARE(f.call(f.request("GET","/audit",{{"sessionToken",field(denied,"sessionToken")}},"denied")).status,403);
        QCOMPARE(f.call(login).status,401);
        QCOMPARE(f.call(f.request("POST","/sessions"),QByteArray(32,'x')).status,401);
        f.control([&] {
            AuditEvent event;
            event.at=f.local->clock.now(); event.tenant=f.local->tenant; event.actor=f.local->user;
            event.method="GET"; event.path="=controlled-formula"; event.requestHash=std::string(64,'f');
            QVERIFY(f.local->audit.append(event));
            event.path=" "+QByteArray::fromHex("efbbbf").toStdString()+"=unicode-prefix";
            QVERIFY(f.local->audit.append(event));
        });
        const auto query=f.call(f.request("GET","/audit",{{"sessionToken",token}}));
        QCOMPARE(query.status,200);
        QVERIFY(b(query.body).contains(b(issued.requestId)));
        QVERIFY(!b(query.body).contains(field(foreign,"sessionId")));
        QVERIFY(!b(query.body).contains(token));
        QVERIFY(!b(query.body).contains(QCryptographicHash::hash(token,QCryptographicHash::Sha256).toHex()));
        const auto csv=f.call(f.request("GET","/audit.csv",{{"sessionToken",token}}));
        QCOMPARE(csv.status,200);
        QVERIFY(b(csv.body).contains("'=controlled-formula"));
        QVERIFY(b(csv.body).contains(QByteArray("' ")+QByteArray::fromHex("efbbbf")+"=unicode-prefix"));
        QCOMPARE(f.call(f.request("GET","/audit",{{"sessionToken",token},{"tenant","hostile"}})).status,400);
        QCOMPARE(f.call(f.request("GET","/audit",{{"sessionToken",token},{"limit",201}})).status,400);
        const auto anomalies=f.call(f.request("GET","/audit/anomalies",{{"sessionToken",token}}));
        QCOMPARE(anomalies.status,200);
        f.control([&] {
            const auto chain=f.local->audit.verifyChain(); QVERIFY(chain); QCOMPARE(chain.value(),std::size_t(0));
            AuditQuery q; q.tenant=f.local->tenant;
            const auto rows=f.local->audit.query(q); QVERIFY(rows);
            bool found=false,replay=false,policy=false;
            for(const auto& e:rows.value()) {
                QVERIFY(e.tenant && *e.tenant==f.local->tenant);
                if(e.requestHash==issued.requestId) {
                    found=true; QVERIFY(e.actor && *e.actor==f.local->user); QVERIFY(e.origin.port!=0);
                }
                replay|=e.result==ErrorCode::ReplayDetected;
                policy|=!e.policyId.empty();
            }
            QVERIFY(found); QVERIFY(replay); QVERIFY(policy);
            for(const auto& name:{"audit.sqlite","audit.sqlite-wal","api.sqlite","api.sqlite-wal"}) {
                QFile file(f.local->dir.filePath(name));
                if(!file.exists()) continue;
                QVERIFY(file.open(QIODevice::ReadOnly));
                const auto stored=file.readAll();
                QVERIFY(!stored.contains(token));
                QVERIFY(!stored.contains(QCryptographicHash::hash(token,QCryptographicHash::Sha256).toHex()));
                QVERIFY(!stored.contains(f.secret));
                QVERIFY(!stored.contains(QCryptographicHash::hash(f.secret,QCryptographicHash::Sha256).toHex()));
            }
        });
    }
    void corruptDeliveryCannotChangeActor() {
        Fixture f;
        const auto token=field(f.login(),"sessionToken");
        f.control([&] { f.local->audit.failAt=f.local->audit.calls+2; });
        auto create=f.request("POST","/resources",creation(token)); create.idempotencyKey=1;
        QCOMPARE(f.call(create).status,503);
        f.control([&] {
            f.local->audit.failAt=-1;
            const auto name=QString::fromLatin1(randomNonce());
            {
                auto db=QSqlDatabase::addDatabase("QSQLITE",name);
                db.setDatabaseName(f.local->dir.filePath("api.sqlite"));
                QVERIFY(db.open());
                QSqlQuery query(db);
                QVERIFY(query.exec("SELECT payload FROM api_audit_delivery"));
                QVERIFY(query.next());
                Json payload;
                QVERIFY(parse(query.value(0).toByteArray(),payload));
                QVERIFY(payload.object());
                std::get<Json::Object>(payload.value)["actor"]=b(f.local->other.toString());
                query.finish();
                QVERIFY(query.prepare("UPDATE api_audit_delivery SET payload=?"));
                query.addBindValue(canonical(payload));
                QVERIFY(query.exec());
                db.close();
            }
            QSqlDatabase::removeDatabase(name);
        });
        auto retry=f.request("POST","/resources",creation(token)); retry.idempotencyKey=1;
        QCOMPARE(f.call(retry).status,503);
        f.control([&] {
            QCOMPARE(f.local->engine.effects,1);
            AuditQuery query; query.tenant=f.local->foreign;
            const auto rows=f.local->audit.query(query);
            QVERIFY(rows); QVERIFY(rows.value().empty());
        });
    }
    void sessionsReplayAndRestart() {
        Fixture f;
        auto req=f.request("POST","/sessions");
        QCOMPARE(f.call(req,QByteArray(32,'x')).status,401);
        QCOMPARE(f.call(req).status,201);
        QCOMPARE(f.call(req).status,401);
        f.restart();
        QCOMPARE(f.call(req).status,401);
        auto stale=f.request("POST","/sessions"); stale.timestamp-=30001;
        QCOMPARE(f.call(stale).status,401);
        auto future=f.request("POST","/sessions"); future.timestamp+=30000;
        QCOMPARE(f.call(future).status,201);
        f.control([&] { f.local->clock.advance(30001); });
        // A future-admissible nonce must remain protected after old now+window.
        QCOMPARE(f.call(future).status,401);
        auto rewind=f.request("POST","/sessions");
        f.control([&] { f.local->clock.set(100000); });
        QCOMPARE(f.call(rewind).status,401);
        f.control([&] { f.local->server.reset(); });
        bool ready=true;
        f.control([&] {
            f.local->server=std::make_unique<Server>(f.local->iam,f.local->clock,&f.local->engine,&f.local->audit,
                f.local->dir.filePath("api.sqlite"),std::map<QByteArray,Credential>{{"alpha",{f.local->user,f.secret}}});
            ready=f.local->server->ready();
        });
        QVERIFY(!ready);
    }
    void integrationAndIdempotency() {
        Fixture f;
        const auto login=f.login(), beta=f.login("beta"),peer=f.login("peer");
        const auto token=field(login,"sessionToken"),other=field(beta,"sessionToken");
        Json::Object params{{"sessionToken",token}};
        auto req=f.request("POST","/resources",creation(token)); req.idempotencyKey=1;
        const auto first=f.call(req); QCOMPARE(first.status,201);
        auto retry=f.request("POST","/resources",creation(token)); retry.idempotencyKey=1;
        QCOMPARE(f.call(retry).body,first.body);
        int effects=0; f.control([&] { effects=f.local->engine.effects; }); QCOMPARE(effects,1);
        f.restart();
        retry=f.request("POST","/resources",creation(token)); retry.idempotencyKey=1;
        QCOMPARE(f.call(retry).body,first.body);
        auto changed=creation(token); changed["name"]="changed";
        req=f.request("POST","/resources",changed); req.idempotencyKey=1;
        QCOMPARE(f.call(req).status,409);
        req=f.request("POST","/resources",creation(field(peer,"sessionToken")), "peer"); req.idempotencyKey=1;
        QCOMPARE(f.call(req).status,409);
        req=f.request("POST","/resources",creation(other),"beta"); req.idempotencyKey=1;
        QCOMPARE(f.call(req).status,201); // isolated tenant namespace
        Json body; QVERIFY(parse(b(first.body),body));
        const auto id=field(*body.object(),"id");
        QCOMPARE(f.call(f.request("GET","/resources/"+id,params)).status,200);
        const auto foreign=f.call(f.request("GET","/resources/"+id,{{"sessionToken",other}},"beta"));
        const auto missing=f.call(f.request("GET","/resources/"+b(makeSecureId<ResourceId>().toString()),{{"sessionToken",other}},"beta"));
        QCOMPARE(foreign.status,404); QCOMPARE(foreign.body,missing.body);
        QCOMPARE(f.call(f.request("GET","/resources",{{"sessionToken",token}},"beta")).status,401);
        QCOMPARE(f.call(f.request("GET","/resources",params)).status,200);
        params["actor"]="client-claim"; QCOMPARE(f.call(f.request("GET","/resources",params)).status,400);
        params.erase("actor");
        auto revoke=params; revoke["sessionId"]=field(login,"sessionId");
        QCOMPARE(f.call(f.request("POST","/sessions/revoke",revoke)).status,200);
        QCOMPARE(f.call(f.request("GET","/resources",params)).status,401);
        // Cached result must never bypass current revocation.
        retry=f.request("POST","/resources",creation(token)); retry.idempotencyKey=1;
        QCOMPARE(f.call(retry).status,401);
        f.control([&] { effects=f.local->engine.effects; }); QCOMPARE(effects,2);
    }
    void auditFailurePendingAndExpiration() {
        Fixture f;
        f.control([&] { f.local->audit.fail=true; });
        QCOMPARE(f.call(f.request("POST","/sessions")).status,503);
        f.control([&] { f.local->audit.fail=false; });
        const auto token=field(f.login(),"sessionToken");
        // Audit append after effect fails; durable pending claim prevents retry/restart duplication.
        f.control([&] { f.local->audit.failAt=f.local->audit.calls+2; });
        auto req=f.request("POST","/resources",creation(token)); req.idempotencyKey=1;
        QCOMPARE(f.call(req).status,503);
        int effects=0;
        AuditEvent original;
        f.control([&] {
            original=f.local->audit.attempted;
            effects=f.local->engine.effects; f.local->audit.failAt=-1;
            f.local->clock.advance(100);
        }); QCOMPARE(effects,1);
        QCOMPARE(f.call(f.request("GET","/audit",{{"sessionToken",token}})).status,200);
        f.restart();
        req=f.request("POST","/resources",creation(token)); req.idempotencyKey=1;
        const auto recovered=f.call(req);
        QCOMPARE(recovered.status,201); // delivery recovery, not engine re-execution
        QCOMPARE(recovered.requestId,original.requestHash);
        f.control([&] {
            const auto& delivered=f.local->audit.attempted;
            QCOMPARE(delivered.at,original.at);
            QCOMPARE(delivered.actor,original.actor);
            QCOMPARE(delivered.tenant,original.tenant);
            QCOMPARE(delivered.origin.port,original.origin.port);
            QCOMPARE(delivered.origin.host,original.origin.host);
            QCOMPARE(delivered.policyId,original.policyId);
            QCOMPARE(delivered.requestHash,original.requestHash);
        });
        f.control([&] { effects=f.local->engine.effects; }); QCOMPARE(effects,1);
        // A failed pre-effect audit leaves a durable uncertain claim, not a retryable effect.
        f.control([&] { f.local->audit.fail=true; });
        req=f.request("POST","/resources",creation(token,2)); req.idempotencyKey=2;
        QCOMPARE(f.call(req).status,503);
        f.control([&] { f.local->audit.fail=false; });
        f.restart();
        req=f.request("POST","/resources",creation(token,2)); req.idempotencyKey=2;
        QCOMPARE(f.call(req).status,503);
        f.control([&] { effects=f.local->engine.effects; }); QCOMPARE(effects,1);
        auto shortSession=f.call(f.request("POST","/sessions",{{"durationMs",1}}));
        Json j; QVERIFY(parse(b(shortSession.body),j)); auto shortToken=field(*j.object(),"sessionToken");
        f.control([&] { f.local->clock.advance(2); });
        QCOMPARE(f.call(f.request("GET","/resources",{{"sessionToken",shortToken}})).status,401);
        bool clean=true;
        f.control([&] {
            for(const auto& e:f.local->audit.events)
                if(b(e.path).contains(token)||b(e.method).contains(token)||e.requestHash==QCryptographicHash::hash(token,QCryptographicHash::Sha256).toHex().toStdString())
                    clean=false;
        }); QVERIFY(clean);
    }
    void iamAuthorizationAndAssumption() {
        Fixture f;
        const auto login=f.login(),denied=f.login("denied");
        const auto token=field(login,"sessionToken");
        bool nonMfa=false,attributed=false;
        f.control([&] {
            const auto context=f.local->iam.contextForToken(token.toStdString(),{"127.0.0.1",0});
            nonMfa=context && !context.value().mfaVerified && context.value().level==AuthenticationLevel::Signed;
            for(const auto& e:f.local->audit.events)
                if(e.path=="/sessions" && e.actor==f.local->user && e.tenant==f.local->tenant) attributed=true;
        });
        QVERIFY(nonMfa); QVERIFY(attributed);
        auto req=f.request("POST","/resources",creation(field(denied,"sessionToken")),"denied"); req.idempotencyKey=1;
        QCOMPARE(f.call(req).status,403);
        QCOMPARE(f.call(f.request("GET","/resources/"+b(makeSecureId<ResourceId>().toString()),
                                {{"sessionToken",field(denied,"sessionToken")}},"denied")).status,404);
        QByteArray role,foreignRole;
        f.control([&] { role=b(f.local->role.toString()); foreignRole=b(f.local->foreignRole.toString()); });
        QCOMPARE(f.call(f.request("POST","/roles/assume",{{"sessionToken",token},{"roleId",foreignRole}})).status,404);
        auto assumed=f.call(f.request("POST","/roles/assume",{{"sessionToken",token},{"roleId",role}}));
        QCOMPARE(assumed.status,201);
        Json j; QVERIFY(parse(b(assumed.body),j));
        const auto assumedToken=field(*j.object(),"sessionToken");
        req=f.request("POST","/resources",creation(assumedToken)); req.idempotencyKey=1;
        QCOMPARE(f.call(req).status,403); // role maximum action bound is enforced by actual F5
        req=f.request("POST","/resources",creation(token)); req.idempotencyKey=1;
        QCOMPARE(f.call(req).status,201);
        bool installed=false;
        f.control([&] {
            const auto ctx=f.local->iam.contextForToken(token.toStdString(),{"127.0.0.1",0});
            QJsonObject statement{{"effect","Deny"},{"actions",QJsonArray{"nimbus:resource:create"}},
                                  {"resources",QJsonArray{QString::fromStdString("nimbus:tenant/"+f.local->tenant.toString()+"/*")}}};
            QJsonObject policy{{"version","2026-10-01"},{"name","deny-after-create"},{"statements",QJsonArray{statement}},
                               {"attachedUsers",QJsonArray{QString::fromStdString(f.local->user.toString())}}};
            installed=ctx && bool(f.local->iam.installPolicy(ctx.value(),QJsonDocument(policy).toJson(QJsonDocument::Compact)));
        });
        QVERIFY(installed);
        req=f.request("POST","/resources",creation(token)); req.idempotencyKey=1;
        QCOMPARE(f.call(req).status,403); // completed replay is reauthorized, not just authenticated
        int effects=0; f.control([&] { effects=f.local->engine.effects; }); QCOMPARE(effects,1);
    }
    void exactResourceReadAndGlobalRate() {
        Fixture f;
        const auto admin=field(f.login(),"sessionToken"), reader=field(f.login("denied"),"sessionToken");
        auto req=f.request("POST","/resources",creation(admin)); req.idempotencyKey=1;
        const auto created=f.call(req); QCOMPARE(created.status,201);
        Json j; QVERIFY(parse(b(created.body),j)); const auto id=field(*j.object(),"id");
        const auto denied=f.call(f.request("GET","/resources/"+id,{{"sessionToken",reader}},"denied"));
        QCOMPARE(denied.status,403); QVERIFY(!b(denied.body).contains("\"name\""));
        bool installed=false;
        f.control([&] {
            const auto ctx=f.local->iam.contextForToken(admin.toStdString(),{"127.0.0.1",0});
            const std::string urn="nimbus:tenant/"+f.local->tenant.toString()+"/"+
                                   toString(ResourceKind::VirtualMachine)+"/"+id.toStdString();
            QJsonObject statement{{"effect","Allow"},{"actions",QJsonArray{"nimbus:resource:read"}},
                                  {"resources",QJsonArray{QString::fromStdString(urn)}}};
            QJsonObject p{{"version","2026-10-01"},{"name","one-resource"},{"statements",QJsonArray{statement}},
                          {"attachedUsers",QJsonArray{QString::fromStdString(f.local->denied.toString())}}};
            installed=ctx && bool(f.local->iam.installPolicy(ctx.value(),QJsonDocument(p).toJson(QJsonDocument::Compact)));
        });
        QVERIFY(installed);
        QCOMPARE(f.call(f.request("GET","/resources/"+id,{{"sessionToken",reader}},"denied")).status,200);
        const auto list=f.call(f.request("GET","/resources",{{"sessionToken",reader}},"denied"));
        QCOMPARE(list.status,200); QVERIFY(parse(b(list.body),j));
        QCOMPARE(std::get<Json::Array>(j.value).size(),std::size_t(1));
        f.control([&] { f.local->engine.failRead=true; });
        const auto unavailable=f.call(f.request("GET","/resources/"+id,{{"sessionToken",reader}},"denied"));
        QCOMPARE(unavailable.status,503); QVERIFY(!b(unavailable.body).contains("private"));
        f.control([&] { f.local->limits.globalBurst=2; f.local->limits.globalRefill=0; });
        f.restart();
        QCOMPARE(f.call(f.request("POST","/sessions",{},"alpha")).status,201);
        QCOMPARE(f.call(f.request("POST","/sessions",{},"beta")).status,201);
        QCOMPARE(f.call(f.request("POST","/sessions",{},"peer")).status,429); // across tenant keys
    }
    void rateAndFraming() {
        Fixture f;
        const auto token=field(f.login(),"sessionToken");
        f.control([&] { f.local->limits.tenantBurst=2; f.local->limits.tenantRefill=0; });
        f.restart();
        for(int i=0;i<2;++i) QCOMPARE(f.call(f.request("GET","/resources",{{"sessionToken",token}})).status,200);
        QCOMPARE(f.call(f.request("GET","/resources",{{"sessionToken",token}})).status,429);
        QCOMPARE(f.call(f.request("POST","/sessions")).status,429);
        f.control([&] { f.local->limits.tenantBurst=100; f.local->limits.tenantRefill=20; });
        f.restart();
        QTcpSocket socket; socket.connectToHost(QHostAddress::LocalHost,f.port); QVERIFY(socket.waitForConnected(2000));
        const auto one=envelope(f.request("POST","/sessions"),f.secret);
        const auto two=envelope(f.request("POST","/sessions"),f.secret);
        QCOMPARE(socket.write(one.left(2)),2); QVERIFY(socket.waitForBytesWritten(2000));
        QCOMPARE(socket.write(one.mid(2)+two),one.size()-2+two.size()); QVERIFY(socket.waitForBytesWritten(2000));
        QByteArray input;
        QElapsedTimer t; t.start();
        int frames=0;
        while(frames<2 && t.elapsed()<3000) {
            if(!socket.bytesAvailable()) socket.waitForReadyRead(500);
            input+=socket.readAll();
            while(input.size()>=4) {
                std::uint32_t n=0; for(int i=0;i<4;++i) n=(n<<8)|static_cast<unsigned char>(input[i]);
                if(input.size()<qsizetype(n+4)) break;
                Json out; QVERIFY(parse(input.mid(4,n),out)); QCOMPARE(*out.object()->at("status").integer(),201);
                input.remove(0,n+4); ++frames;
            }
        }
        QCOMPARE(frames,2);
        socket.write(QByteArray::fromHex("00100001")); socket.waitForBytesWritten(1000);
        QVERIFY(socket.waitForDisconnected(2000));
        QTcpSocket bad; bad.connectToHost(QHostAddress::LocalHost,f.port); QVERIFY(bad.waitForConnected(2000));
        bad.write(frame("{\"x\":1,\"x\":2}")); bad.waitForBytesWritten(1000); QVERIFY(bad.waitForReadyRead(2000));
        input=bad.readAll(); QVERIFY(input.size()>4); Json error; QVERIFY(parse(input.mid(4),error));
        QCOMPARE(*error.object()->at("status").integer(),400);
    }
};
QTEST_GUILESS_MAIN(TcpTest)
#include "test_tcp.moc"
