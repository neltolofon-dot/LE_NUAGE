#include "nimbus/api/Server.hpp"
#include "nimbus/api/RealCloudEngine.hpp"
#include "nimbus/core/audit/AuditLog.hpp"
#include "nimbus/core/billing/Metering.hpp"
#include "nimbus/core/iam/PolicyJson.hpp"
#include <QTcpSocket>
#include <QTimer>
#include <QSqlQuery>
#include <QVariant>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <limits>
#include <algorithm>
#include <functional>
#include <set>
#include <cmath>
#include <deque>

namespace nimbus::api {
using namespace contracts;
class SessionIssuer {
public:
    static Result<core::iam::SessionRecord> issue(core::iam::IamService& iam,
                                                 const UserId& actor, Tick duration) {
        return iam.issueAuthenticatedSession(actor,duration);
    }
};
namespace {
QByteArray bytes(const std::string& s) { return QByteArray::fromStdString(s); }
QByteArray text(const Json::Object& o,const char* key) {
    const auto it=o.find(key); return it!=o.end() && it->second.string()?*it->second.string():QByteArray();
}
std::int64_t number(const Json::Object& o,const char* key,std::int64_t fallback=0) {
    const auto it=o.find(key); return it!=o.end() && it->second.integer()?*it->second.integer():fallback;
}
bool keys(const Json::Object& o,std::initializer_list<const char*> allowed) {
    for(const auto& [k,v]:o) {
        Q_UNUSED(v);
        if(std::none_of(allowed.begin(),allowed.end(),[&](const char* a){return k==a;})) return false;
    }
    return true;
}
int status(ErrorCode c) {
    switch(c) {
    case ErrorCode::Ok:return 200;
    case ErrorCode::InvalidArgument:case ErrorCode::ValidationFailed:return 400;
    case ErrorCode::Unauthenticated:case ErrorCode::SignatureInvalid:case ErrorCode::Expired:case ErrorCode::ReplayDetected:return 401;
    case ErrorCode::Forbidden:return 403;
    case ErrorCode::NotFound:return 404;
    case ErrorCode::Conflict:case ErrorCode::AlreadyExists:return 409;
    case ErrorCode::RateLimited:case ErrorCode::QuotaExceeded:return 429;
    case ErrorCode::PreconditionFailed:return 412;
    default:return 503;
    }
}
Json response(ErrorCode c,Json body={},int success=200) {
    // Authentication failures are deliberately indistinguishable on the wire.
    if(status(c)==401) c=ErrorCode::Unauthenticated;
    if(c!=ErrorCode::Ok) body=Json::Object{{"code",int(c)},{"message",bytes(publicMessage(c))}};
    return Json::Object{{"status",c==ErrorCode::Ok?success:status(c)},{"code",int(c)},
                        {"body",body},{"requestId",randomNonce()}};
}
Json sessionBody(const core::iam::SessionRecord& s) {
    return Json::Object{{"sessionToken",bytes(s.token)},{"sessionId",bytes(s.id.toString())},
                        {"expiresAt",s.expiresAt}};
}
Json resourceBody(const ResourceSnapshot& s) {
    Json::Object tagObject;
    for(const auto& [key,value]:s.tags) tagObject.emplace(bytes(key),bytes(value));
    const Json tags{tagObject};
    return Json::Object{{"id",bytes(s.id.toString())},{"name",bytes(s.name)},
                        {"kind",toString(s.kind)},{"desired",int(s.desired)},{"observed",int(s.observed)},
                        {"tenant",bytes(s.tenant.toString())},
                        {"project",s.project?bytes(s.project->toString()):QByteArray()},
                        {"zone",bytes(s.zone)},
                        {"host",s.host?bytes(s.host->toString()):QByteArray()},
                        {"cpuMilli",s.capacity.cpuMilli},{"ramMiB",s.capacity.ramMiB},
                        {"storageMiB",s.capacity.storageMiB},{"tags",tags}};
}
// Authorization reserves worst-case autoscale plus rollout surge, without
// modifying the per-replica capacity consumed by the engine.
bool authorizationCapacity(ResourceKind kind,const Capacity& actual,const Tags& tags,Capacity& out) {
    out=actual;
    if(actual.isNegative()) return false;
    if(kind!=ResourceKind::Deployment) return true;
    auto bounded=[&](const char* name,std::int64_t fallback,std::int64_t& value) {
        const auto it=tags.find(name);
        if(it==tags.end()) { value=fallback; return true; }
        if(it->second.empty() || it->second.size()>3) return false;
        value=0;
        for(const char c:it->second) {
            if(c<'0' || c>'9') return false;
            value=value*10+(c-'0');
        }
        return value>=1 && value<=100;
    };
    std::int64_t maximum=0,batch=0;
    if(!bounded("max",4,maximum) || !bounded("batchSize",1,batch)) return false;
    const auto replicas=maximum+batch;
    const auto checked=[&](std::int64_t input,std::int64_t& output) {
        if(input>std::numeric_limits<std::int64_t>::max()/replicas) return false;
        output=input*replicas;
        return true;
    };
    return checked(actual.cpuMilli,out.cpuMilli) && checked(actual.ramMiB,out.ramMiB) &&
           checked(actual.storageMiB,out.storageMiB);
}
Json auditBody(const AuditEvent& e) {
    return Json::Object{{"at",e.at},{"tenant",e.tenant?bytes(e.tenant->toString()):QByteArray()},
        {"actor",e.actor?bytes(e.actor->toString()):QByteArray()},
        {"method",bytes(e.method)},{"path",bytes(e.path)},{"host",bytes(e.origin.host)},
        {"port",int(e.origin.port)},{"result",int(e.result)},{"policyId",bytes(e.policyId)},
        {"requestHash",bytes(e.requestHash)}};
}
bool readEvent(const QByteArray& payload,AuditEvent& e) {
    Json j;
    if(!parse(payload,j) || !j.object()) return false;
    const auto& o=*j.object();
    if(o.size()!=10 || !keys(o,{"at","tenant","actor","method","path","host","port",
                               "result","policyId","requestHash"})) return false;
    for(const char* field:{"tenant","actor","method","path","host","policyId","requestHash"})
        if(!o.at(field).string()) return false;
    for(const char* field:{"at","port","result"})
        if(!o.at(field).integer()) return false;
    e.at=number(o,"at",-1);
    const auto tenant=TenantId::fromString(text(o,"tenant").toStdString());
    const auto actor=UserId::fromString(text(o,"actor").toStdString());
    if(!tenant.isValid() || !actor.isValid() || e.at<0 || number(o,"port",-1)<0 ||
       number(o,"port")>65535 || number(o,"result",-1)<0 || number(o,"result")>16 ||
       text(o,"requestHash").size()!=64) return false;
    e.tenant=tenant; e.actor=actor;
    e.method=text(o,"method").toStdString(); e.path=text(o,"path").toStdString();
    e.origin={text(o,"host").toStdString(),std::uint16_t(number(o,"port"))};
    e.result=ErrorCode(number(o,"result")); e.policyId=text(o,"policyId").toStdString();
    e.requestHash=text(o,"requestHash").toStdString(); return true;
}
std::uint32_t length(const QByteArray& b) {
    std::uint32_t n=0;
    for(int i=0;i<4;++i) n=(n<<8)|static_cast<unsigned char>(b[i]);
    return n;
}
struct Bucket { double tokens=0; Tick at=0; };
bool consume(Bucket& b,Tick now,unsigned burst,unsigned refill) {
    if(now<b.at) return false;
    const auto elapsed=std::uint64_t(now)-std::uint64_t(b.at);
    b.tokens=std::min(double(burst),b.tokens+double(elapsed)*refill/1000.);
    b.at=now;
    if(b.tokens<1) return false;
    b.tokens-=1; return true;
}
}
struct Server::Impl {
    Server& owner;
    core::iam::IamService& iam;
    ISimClock& clock;
    ICloudEngine* engine;
    IAuditLog* audit;
    ApplicationServices services;
    std::map<QByteArray,Credential> credentials;
    Limits limits;
    QTcpServer listener;
    QSqlDatabase db;
    QString connection;
    bool valid=false;
    unsigned connections=0;
    Bucket global;
    QElapsedTimer acceptClock;
    Bucket originConnections{64,0};
    std::map<QByteArray,Bucket> tenants;
    std::map<QByteArray,std::deque<qint64>> callTimes;
    Tick watermark=0;
    QByteArray callId;
    std::string policy;
    Origin origin{"127.0.0.1",0};
    void beginCall() {
        const auto nonce=randomNonce();
        callId=nonce.isEmpty()?QByteArray():QCryptographicHash::hash(
            canonical(Json::Object{{"publicCallId",nonce}}),QCryptographicHash::Sha256).toHex();
        policy.clear();
    }
    Impl(Server& o,core::iam::IamService& i,ISimClock& c,ICloudEngine* e,IAuditLog* a,
         const QString& path,std::map<QByteArray,Credential> cred,Limits lim)
        :owner(o),iam(i),clock(c),engine(e),audit(a),credentials(std::move(cred)),limits(lim),
         listener(&o) {
        if(credentials.empty() || credentials.size()>4096 || limits.tenantBurst==0 ||
           limits.tenantBurst>100 || limits.tenantRefill>20 || limits.maxConnections==0 ||
           limits.maxConnections>128 || limits.requestsPerConnection==0 ||
           limits.requestsPerConnection>1024 || limits.timeoutMs<1 || limits.timeoutMs>30000 ||
           limits.globalBurst==0 || limits.globalBurst>10000 || limits.globalRefill>10000 ||
           limits.maxTenants==0 || limits.maxTenants>4096 || limits.maxNonces>1000000 ||
           limits.maxIdempotency>1000000) return;
        for(const auto& [key,credValue]:credentials)
            if(key.isEmpty() || key.size()>128 || credValue.secret.size()<32 ||
               credValue.secret.size()>1024 || !credValue.actor.isValid()) return;
        connection=QString::fromLatin1(randomNonce());
        if(connection.isEmpty()) return;
        db=QSqlDatabase::addDatabase("QSQLITE",connection); db.setDatabaseName(path);
        if(!db.open()) return;
        for(const auto* sql:{
            "PRAGMA journal_mode=WAL","PRAGMA synchronous=FULL","PRAGMA busy_timeout=1000",
            "CREATE TABLE IF NOT EXISTS api_meta(id INTEGER PRIMARY KEY CHECK(id=1),watermark INTEGER NOT NULL)",
            "CREATE TABLE IF NOT EXISTS api_nonces(principal TEXT NOT NULL,nonce TEXT NOT NULL,until_tick INTEGER NOT NULL,PRIMARY KEY(principal,nonce))",
             "CREATE INDEX IF NOT EXISTS api_nonces_expiry ON api_nonces(until_tick)",
             "CREATE TABLE IF NOT EXISTS api_audit_delivery(tenant TEXT NOT NULL,key TEXT NOT NULL,payload BLOB NOT NULL,PRIMARY KEY(tenant,key))",
             "CREATE TABLE IF NOT EXISTS api_audit_meta(id INTEGER PRIMARY KEY CHECK(id=1),version INTEGER NOT NULL)",
             "INSERT OR IGNORE INTO api_audit_meta VALUES(1,1)",
            "CREATE TABLE IF NOT EXISTS api_commands(tenant TEXT NOT NULL,key TEXT NOT NULL,fingerprint BLOB NOT NULL,state INTEGER NOT NULL,response BLOB,PRIMARY KEY(tenant,key))",
            "CREATE TABLE IF NOT EXISTS api_flows(id INTEGER PRIMARY KEY AUTOINCREMENT,tenant TEXT NOT NULL,at INTEGER NOT NULL,resource TEXT NOT NULL,subject TEXT NOT NULL,ingress INTEGER NOT NULL,protocol TEXT NOT NULL,port INTEGER NOT NULL,remote TEXT NOT NULL,allowed INTEGER NOT NULL)"})
            if(!exec(sql)) return;
        QSqlQuery q(db);
        if(!q.exec("SELECT version FROM api_audit_meta WHERE id=1") ||
           !q.next() || q.value(0).toInt()!=1) return;
        if(!q.exec("SELECT tenant,key,payload FROM api_audit_delivery LIMIT 0")) return;
        if(!q.exec("SELECT watermark FROM api_meta WHERE id=1")) return;
        watermark=clock.now();
        if(q.next()) watermark=q.value(0).toLongLong();
        else if(!exec("INSERT INTO api_meta VALUES(1,?)",{qlonglong(watermark)})) return;
        if(clock.now()<watermark) return;
        global={double(limits.globalBurst),clock.now()};
        acceptClock.start();
        valid=true;
        listener.setMaxPendingConnections(int(limits.maxConnections));
        QObject::connect(&listener,&QTcpServer::newConnection,&owner,[this]{ accept(); });
    }
    ~Impl() {
        listener.close();
        // Sockets are QObject children; destroy them before callbacks capture this impl.
        const auto sockets=listener.findChildren<QTcpSocket*>();
        for(auto* s:sockets) { QObject::disconnect(s,nullptr,&owner,nullptr); s->abort(); }
        const QString name=connection;
        db.close(); db=QSqlDatabase(); QSqlDatabase::removeDatabase(name);
    }
    bool exec(const QString& sql,const QVariantList& args={}) {
        QSqlQuery q(db); if(!q.prepare(sql)) return false;
        for(const auto& v:args) q.addBindValue(v);
        return q.exec();
    }
    bool recordFlow(const TenantId& tenant,const ResourceId& resource,const ResourceId& subject,
                    bool ingress,const std::string& protocol,int port,const std::string& remote,
                    bool allowed) {
        if(!tenant.isValid() || !resource.isValid() || !subject.isValid() ||
           port<0 || port>65535 || protocol.size()>8 || remote.size()>64) return false;
        const auto key=bytes(tenant.toString());
        if(!exec("INSERT INTO api_flows(tenant,at,resource,subject,ingress,protocol,port,remote,allowed) "
                 "VALUES(?,?,?,?,?,?,?,?,?)",
                 {key,qlonglong(clock.now()),bytes(resource.toString()),bytes(subject.toString()),
                  int(ingress),QString::fromStdString(protocol),port,QString::fromStdString(remote),
                  int(allowed)})) return false;
        return exec("DELETE FROM api_flows WHERE tenant=? AND id NOT IN "
                    "(SELECT id FROM api_flows WHERE tenant=? ORDER BY id DESC LIMIT 512)",
                    {key,key});
    }
    qlonglong count(const QString& table) {
        QSqlQuery q(db);
        if(!q.exec("SELECT count(*) FROM "+table) || !q.next()) return -1;
        return q.value(0).toLongLong();
    }
    AuditEvent eventFor(const QByteArray& method,const QByteArray& path,ErrorCode code,
                       const AuthContext* ctx=nullptr) {
        AuditEvent event; event.at=clock.now(); event.method=method.toStdString();
        // Path is a fixed route label, never untrusted ID/token material.
        event.path=path.toStdString(); event.result=code; event.origin=origin;
        if(ctx) { event.tenant=ctx->tenant; event.actor=ctx->actor; }
        // Hash only sanitized route/method, not credentials, params or their hashes.
        event.requestHash=callId.toStdString();
        event.policyId=policy;
        return event;
    }
    bool deliver(const AuditEvent& event) {
        if(!audit || event.requestHash.size()!=64) return false;
        try { return bool(audit->append(event)); } catch(...) { return false; }
    }
    bool record(const QByteArray& method,const QByteArray& path,ErrorCode code,
                const AuthContext* ctx=nullptr) {
        return deliver(eventFor(method,path,code,ctx));
    }
    Json reply(ErrorCode code,Json body={},int success=200) {
        auto out=response(code,std::move(body),success);
        std::get<Json::Object>(out.value)["requestId"]=callId;
        return out;
    }
    Json finish(ErrorCode code,const QByteArray& method,const QByteArray& route,
                const AuthContext* ctx=nullptr,Json body={},int success=200) {
        if(!record(method,route,code,ctx)) return reply(ErrorCode::Unavailable);
        return reply(code,std::move(body),success);
    }
    ErrorCode replay(const QByteArray& principal,const QByteArray& nonce,Tick ts,Tick now) {
        // Reject negative/near-overflow ticks, plus any rewind, durably across restarts.
        if(now<0 || ts<0 || now<watermark || now>std::numeric_limits<Tick>::max()-60000 ||
           ts>std::numeric_limits<Tick>::max()-60000) return ErrorCode::Unauthenticated;
        if(ts<now-std::min<Tick>(now,30000) || ts>now+30000) return ErrorCode::Unauthenticated;
        if(!db.transaction()) return ErrorCode::StorageFailure;
        QSqlQuery durable(db);
        if(!durable.exec("SELECT watermark FROM api_meta WHERE id=1") || !durable.next() ||
           now<durable.value(0).toLongLong()) {
            db.rollback(); return ErrorCode::Unauthenticated;
        }
        bool ok=exec("UPDATE api_meta SET watermark=? WHERE id=1",{qlonglong(now)}) &&
                exec("DELETE FROM api_nonces WHERE until_tick < ?",{qlonglong(now)});
        const auto rows=count("api_nonces");
        if(!ok || rows<0 || rows>=limits.maxNonces) { db.rollback(); return ErrorCode::Unavailable; }
        QSqlQuery q(db); q.prepare("SELECT 1 FROM api_nonces WHERE principal=? AND nonce=?");
        q.addBindValue(principal); q.addBindValue(nonce);
        if(!q.exec()) { db.rollback(); return ErrorCode::StorageFailure; }
        if(q.next()) {
            if(!db.commit()) { db.rollback(); return ErrorCode::StorageFailure; }
            watermark=now;
            return ErrorCode::ReplayDetected;
        }
        ok=exec("INSERT INTO api_nonces VALUES(?,?,?)",{principal,nonce,qlonglong(ts+30000)});
        if(!ok || !db.commit()) { db.rollback(); return ErrorCode::StorageFailure; }
        watermark=now; return ErrorCode::Ok;
    }
    Json handle(const QByteArray& input) {
        beginCall();
        const Tick now=clock.now();
        if(now<watermark) return finish(ErrorCode::Unauthenticated,"INVALID","/invalid");
        if(!consume(global,now,limits.globalBurst,limits.globalRefill))
            return finish(ErrorCode::RateLimited,"INVALID","/invalid");
        Json parsed;
        if(!parse(input,parsed) || !parsed.object())
            return finish(ErrorCode::InvalidArgument,"INVALID","/invalid");
        const auto& e=*parsed.object();
        if(!keys(e,{"method","path","params","keyId","timestamp","nonce","signatureHex","idempotencyKey"}) || e.size()!=8)
            return finish(ErrorCode::InvalidArgument,"INVALID","/invalid");
        const auto method=text(e,"method"),path=text(e,"path"),key=text(e,"keyId"),nonce=text(e,"nonce");
        const auto pit=e.find("params");
        const auto tit=e.find("timestamp"),kit=e.find("idempotencyKey");
        if(pit==e.end() || !pit->second.object() || tit==e.end() || !tit->second.integer() ||
           kit==e.end() || !kit->second.integer() || number(e,"idempotencyKey")<0 ||
           std::uint64_t(number(e,"idempotencyKey"))>UINT32_MAX ||
           method.isEmpty() || method.size()>16 || path.isEmpty() || path.size()>2048 ||
           !path.startsWith('/') || path.contains('?') || path.contains('%') ||
           key.isEmpty() || key.size()>128 || nonce.size()<16 || nonce.size()>128)
            return finish(ErrorCode::InvalidArgument,"INVALID","/invalid");
        for(char c:method) if(c<'A'||c>'Z') return finish(ErrorCode::InvalidArgument,"INVALID","/invalid");
        for(char c:nonce) if(c<33||c>126) return finish(ErrorCode::InvalidArgument,"INVALID","/invalid");
        const QByteArray route=path=="/sessions"?"/sessions":path=="/roles/assume"?"/roles/assume":
                path=="/audit"?"/audit":path=="/audit.csv"?"/audit.csv":path=="/audit/anomalies"?"/audit/anomalies":
                path=="/sessions/revoke"||path.startsWith("/sessions/")?"/sessions/revoke":
                 path=="/snapshot"?"/snapshot":path=="/privileges"?"/privileges":
                  path=="/privileges/simulate"?"/privileges/simulate":
                  path=="/permissions/simulate"?"/permissions/simulate":
                  path=="/identity"||path.startsWith("/identity/")?"/identity":
                  path=="/usage"?"/usage":path=="/quotas"?"/quotas":path=="/dashboard"?"/dashboard":
                 path=="/policies"?"/policies":path=="/policies/validate"?"/policies/validate":
                 path=="/billing/invoice"?"/billing/invoice":path=="/billing/recompute"?"/billing/recompute":
                 path=="/billing/invoice.pdf"?"/billing/invoice.pdf":
                 path=="/secrets"?"/secrets":path.startsWith("/secrets/")?"/secrets/:id":
                 path=="/simulation/advance"?"/simulation/advance":
                 path=="/simulation/inject"?"/simulation/inject":
                 path.startsWith("/networks/")?"/networks/:id":
                 path.startsWith("/deployments/")?"/deployments/:id":
                 path.startsWith("/security-groups/")?"/security-groups/:id":
                 path.startsWith("/resources/") && path.endsWith("/traffic")?"/resources/:id/traffic":
                 path=="/resources/preview"?"/resources/preview":
                 path=="/resources"?"/resources":path.startsWith("/resources/")?"/resources/:id":"/unknown";
        const auto credential=credentials.find(key);
        if(credential==credentials.end() || !equalSignature(hmac(credential->second.secret,signedBytes(e)),text(e,"signatureHex")))
            return finish(ErrorCode::Unauthenticated,method,route);
        const auto user=iam.store().userById(credential->second.actor);
        if(!user || !user.value().active) return finish(ErrorCode::Unauthenticated,method,route);
        AuthContext account; // Audit attribution only, never an IAM authority/capability.
        account.actor=user.value().id; account.tenant=user.value().tenant;
        const QByteArray principal=bytes(user.value().tenant.toString())+':'+bytes(user.value().id.toString());
        const auto replayCode=replay(principal,nonce,number(e,"timestamp"),now);
        if(replayCode!=ErrorCode::Ok) return finish(replayCode,method,route,&account);
        const auto trustedTenant=bytes(user.value().tenant.toString());
        auto bucket=tenants.find(trustedTenant);
        if(bucket==tenants.end()) {
            if(tenants.size()>=limits.maxTenants) return finish(ErrorCode::RateLimited,method,route,&account);
            bucket=tenants.emplace(trustedTenant,Bucket{double(limits.tenantBurst),now}).first;
        }
        if(!consume(bucket->second,now,limits.tenantBurst,limits.tenantRefill))
            return finish(ErrorCode::RateLimited,method,route,&account);
        const auto& p=*pit->second.object();
        if(method=="POST" && path=="/sessions") {
            if(!keys(p,{"durationMs"})) return finish(ErrorCode::InvalidArgument,method,route,&account);
            if(p.count("durationMs") && !p.at("durationMs").integer())
                return finish(ErrorCode::InvalidArgument,method,route,&account);
            const auto duration=number(p,"durationMs",3600000);
            if(duration<1 || duration>3600000) return finish(ErrorCode::InvalidArgument,method,route,&account);
            if(!record(method,route,ErrorCode::Ok,&account)) return reply(ErrorCode::Unavailable);
            const auto s=SessionIssuer::issue(iam,credential->second.actor,duration);
            if(!s) return finish(s.code(),method,route,&account);
            if(!record(method,route,ErrorCode::Ok,&account)) {
                const auto minted=iam.contextForToken(s.value().token,origin);
                if(minted) (void)iam.revokeSession(minted.value(),s.value().id);
                return reply(ErrorCode::Unavailable);
            }
            return reply(ErrorCode::Ok,sessionBody(s.value()),201);
        }
        const auto context=iam.contextForToken(text(p,"sessionToken").toStdString(),origin);
        if(!context || context.value().actor!=credential->second.actor)
            return finish(ErrorCode::Unauthenticated,method,route,&account);
        const auto& ctx=context.value();
        auto& times=callTimes[trustedTenant];
        const auto elapsed=acceptClock.elapsed();
        while(!times.empty() && times.front()<=elapsed-1000) times.pop_front();
        if(times.size()<10000) times.push_back(elapsed);
        if(path=="/dashboard" && method=="GET") return dashboard(p,ctx,method,route);
        if(path=="/identity" || path.startsWith("/identity/"))
            return identity(e,p,ctx,method,path,route);
        if(path=="/usage" || path=="/quotas")
            return billingConsole(e,p,ctx,method,path,route);
        if(method=="GET" && path=="/policies") {
            if(!keys(p,{"sessionToken"})) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            const auto rows=iam.store().policies();
            if(!rows) return finish(rows.code(),method,route,&ctx);
            Json::Array documents;
            for(const auto& row:rows.value()) {
                if(row.tenant!=ctx.tenant) continue;
                const auto decision=iam.can(ctx,"nimbus:iam:policy:read",ResourceId(row.id.raw()),"policy",{});
                policy=decision.policyId;
                if(!decision.allowed) continue;
                Json document;
                if(!parse(QJsonDocument(row.toJson()).toJson(QJsonDocument::Compact),document) || !document.object())
                    return finish(ErrorCode::Unavailable,method,route,&ctx);
                std::get<Json::Object>(document.value)["id"]=bytes(row.id.toString());
                Json::Array attachedUsers,attachedRoles;
                for(const auto& id:row.attachedUsers) attachedUsers.emplace_back(bytes(id.toString()));
                for(const auto& id:row.attachedRoles) attachedRoles.emplace_back(bytes(id.toString()));
                std::get<Json::Object>(document.value)["attachedUsers"]=attachedUsers;
                std::get<Json::Object>(document.value)["attachedRoles"]=attachedRoles;
                documents.push_back(document);
            }
            Json body=Json::Object{{"policies",documents}};
            if(canonical(body).size()>512*1024) return finish(ErrorCode::Unavailable,method,route,&ctx);
            return finish(ErrorCode::Ok,method,route,&ctx,body);
        }
        if(method=="POST" && path=="/permissions/simulate") {
            if(!keys(p,{"sessionToken","actorId","action","resourceId"}) || text(p,"action").size()>128)
                return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            const auto decision=iam.can(ctx,"nimbus:iam:analyze",ResourceId(ctx.tenant.raw()),"Tenant",{});
            policy=decision.policyId;
            if(!decision.allowed) return finish(ErrorCode::Forbidden,method,route,&ctx);
            const auto actor=UserId::fromString(text(p,"actorId").toStdString());
            const auto resource=ResourceId::fromString(text(p,"resourceId").toStdString());
            const auto action=text(p,"action").toStdString();
            if(!actor.isValid() || !resource.isValid() ||
               std::find(core::iam::knownActions().begin(),core::iam::knownActions().end(),action)==core::iam::knownActions().end())
                return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            const auto user=iam.store().userById(actor);
            if(!user || user.value().tenant!=ctx.tenant) return finish(ErrorCode::NotFound,method,route,&ctx);
            std::string type;
            Tags tags;
            if(action=="nimbus:iam:role:assume") {
                const auto role=iam.store().roleById(RoleId(resource.raw()));
                if(!role || role.value().tenant!=ctx.tenant) return finish(ErrorCode::NotFound,method,route,&ctx);
                if(!iam.can(ctx,"nimbus:iam:identity:read",ResourceId(ctx.tenant.raw()),"Tenant",{}).allowed)
                    return finish(ErrorCode::Forbidden,method,route,&ctx);
                type="role";
            } else {
                if(!engine) return finish(ErrorCode::Unavailable,method,route,&ctx);
                const auto target=engine->getResource(ctx,resource);
                if(!target || target.value().tenant!=ctx.tenant) return finish(ErrorCode::NotFound,method,route,&ctx);
                type=toString(target.value().kind); tags=target.value().tags;
                if(!iam.can(ctx,"nimbus:resource:read",resource,type,tags).allowed)
                    return finish(ErrorCode::Forbidden,method,route,&ctx);
            }
            const auto answer=iam.simulateCan(ctx.tenant,actor,action,resource,type,tags);
            Json::Array explanations;
            for(const auto& item:answer.explanations) explanations.emplace_back(bytes(item));
            return finish(ErrorCode::Ok,method,route,&ctx,Json::Object{
                {"question",bytes(answer.question)},{"answer",bytes(answer.answer)},{"explanations",explanations}});
        }
        if(method=="POST" && (path=="/policies" || path=="/policies/validate")) {
            if(!keys(p,path=="/policies"?
                     std::initializer_list<const char*>{"sessionToken","idempotencyKey","document"}:
                     std::initializer_list<const char*>{"sessionToken","document"}) ||
               !p.count("document") || !p.at("document").object())
                return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            const auto document=canonical(p.at("document"));
            if(document.isEmpty() || document.size()>64*1024)
                return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            const auto decision=iam.can(ctx,"nimbus:iam:policy:write",ResourceId(ctx.actor.raw()),"user",{});
            policy=decision.policyId;
            if(!decision.allowed) return finish(ErrorCode::Forbidden,method,route,&ctx);
            const auto& doc=*p.at("document").object();
            if(doc.count("id")) {
                const auto id=PolicyId::fromString(text(doc,"id").toStdString());
                const auto rows=iam.store().policies();
                if(!rows) return finish(rows.code(),method,route,&ctx);
                const auto found=std::find_if(rows.value().begin(),rows.value().end(),
                    [&](const auto& row){return row.tenant==ctx.tenant && row.id==id;});
                if(found==rows.value().end()) return finish(ErrorCode::NotFound,method,route,&ctx);
                if(!iam.can(ctx,"nimbus:iam:policy:write",ResourceId(id.raw()),"policy",{}).allowed)
                    return finish(ErrorCode::Forbidden,method,route,&ctx);
            }
            if(path=="/policies/validate") {
                // Parsing validates without persistence, generated IDs or IAM reload.
                const auto parsed=core::iam::parsePolicyJson(document,ctx.tenant,
                    doc.count("id")?PolicyId::fromString(text(doc,"id").toStdString()):PolicyId(ctx.actor.raw()));
                if(!parsed) return finish(parsed.code(),method,route,&ctx);
                const auto issues=core::iam::validatePolicy(parsed.value());
                if(!issues.empty()) return finish(ErrorCode::ValidationFailed,method,route,&ctx);
                return finish(ErrorCode::Ok,method,route,&ctx,Json::Object{{"valid",true}});
            }
            return command(e,p,ctx,method,route,[&](const std::string&) {
                const auto installed=iam.installPolicy(ctx,document);
                return installed?reply(ErrorCode::Ok,Json::Object{{"id",bytes(installed.value().toString())}},201):
                                 reply(installed.code());
            });
        }
        if(method=="POST" && path=="/privileges/simulate") {
            if(!keys(p,{"sessionToken","question"}) || !p.count("question") ||
               !p.at("question").string() || text(p,"question").isEmpty() || text(p,"question").size()>256)
                return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            const auto decision=iam.can(ctx,"nimbus:iam:analyze",ResourceId(ctx.tenant.raw()),"Tenant",{});
            policy=decision.policyId;
            if(!decision.allowed) return finish(ErrorCode::Forbidden,method,route,&ctx);
            const auto answer=iam.simulatePrivilegeQuestion(ctx.tenant,text(p,"question").toStdString());
            Json::Array explanations;
            for(const auto& explanation:answer.explanations) {
                if(explanations.size()>=200) break;
                explanations.emplace_back(bytes(explanation));
            }
            Json body=Json::Object{{"question",bytes(answer.question)},{"answer",bytes(answer.answer)},
                                   {"explanations",explanations}};
            if(canonical(body).size()>512*1024) return finish(ErrorCode::Unavailable,method,route,&ctx);
            return finish(ErrorCode::Ok,method,route,&ctx,body);
        }
        if(path=="/simulation/advance" || path=="/simulation/inject" || path.startsWith("/networks/") || path.startsWith("/deployments/") || path.startsWith("/security-groups/") ||
           (path.startsWith("/resources/") && path.endsWith("/traffic")))
            return integrated(e,p,ctx,method,path,route);
        if(method=="GET" && path=="/privileges") {
            if(!keys(p,{"sessionToken"})) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            const auto decision=iam.can(ctx,"nimbus:iam:analyze",ResourceId(ctx.tenant.raw()),"Tenant",{});
            policy=decision.policyId;
            if(!decision.allowed) return finish(ErrorCode::Forbidden,method,route,&ctx);
            if(!services.privileges) return finish(ErrorCode::Unavailable,method,route,&ctx);
            Json::Array paths,findings;
            for(const auto& row:services.privileges->findEscalationPaths(ctx.tenant)) {
                if(paths.size()>=200) break;
                Json::Array steps,policies;
                for(const auto& step:row.steps) steps.emplace_back(bytes(step));
                for(const auto& id:row.policies) policies.emplace_back(bytes(id.toString()));
                paths.emplace_back(Json::Object{{"kind",int(row.kind)},{"steps",steps},{"policies",policies},
                    {"explanation",bytes(row.explanation)},{"minimalFix",bytes(row.minimalFix)},{"severity",row.severity}});
            }
            for(const auto& finding:services.privileges->findings(ctx.tenant)) {
                if(findings.size()>=200) break;
                findings.emplace_back(bytes(finding));
            }
            Json body=Json::Object{{"paths",paths},{"findings",findings}};
            if(canonical(body).size()>512*1024) return finish(ErrorCode::Unavailable,method,route,&ctx);
            return finish(ErrorCode::Ok,method,route,&ctx,body);
        }
        if(method=="GET" && (path=="/billing/invoice" || path=="/billing/recompute" || path=="/billing/invoice.pdf")) {
            if(!keys(p,{"sessionToken","from","to"}) || !p.count("from") || !p.count("to") ||
               !p.at("from").integer() || !p.at("to").integer() ||
               number(p,"from")<0 || number(p,"to")<=number(p,"from"))
                return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            const auto decision=iam.can(ctx,"nimbus:billing:read",ResourceId(ctx.tenant.raw()),"Billing",{});
            policy=decision.policyId;
            if(!decision.allowed) return finish(ErrorCode::Forbidden,method,route,&ctx);
            if(!services.billing) return finish(ErrorCode::Unavailable,method,route,&ctx);
            if(auto* real=dynamic_cast<RealCloudEngine*>(engine)) {
                const auto settled=real->settleUsage(ctx);
                if(!settled) return finish(settled.code(),method,route,&ctx);
            }
            const auto from=number(p,"from"),to=number(p,"to");
            if(path=="/billing/recompute") {
                const auto r=services.billing->independentRecompute(ctx.tenant,from,to);
                return finish(r.code(),method,route,&ctx,r?Json(Json::Object{{"total",r.value()}}):Json());
            }
            const auto r=services.billing->invoice(ctx.tenant,from,to);
            if(!r) return finish(r.code(),method,route,&ctx);
            if(r.value().tenant!=ctx.tenant) return finish(ErrorCode::Unavailable,method,route,&ctx);
            if(path=="/billing/invoice.pdf") {
                const auto pdf=services.billing->renderPdf(r.value());
                if(pdf.isEmpty() || pdf.size()>384*1024) return finish(ErrorCode::Unavailable,method,route,&ctx);
                return finish(ErrorCode::Ok,method,route,&ctx,Json::Object{{"pdfBase64",pdf.toBase64()}});
            }
            Json::Array lines;
            for(const auto& line:r.value().lines)
                lines.emplace_back(Json::Object{{"label",bytes(line.label)},{"quantity",line.quantity},
                    {"unitPrice",line.unitPrice},{"amount",line.amount}});
            Json body=Json::Object{{"from",from},{"to",to},{"lines",lines},{"subtotal",r.value().subtotal},
                {"tax",r.value().tax},{"total",r.value().total},{"verificationDigest",bytes(r.value().verificationDigest)}};
            if(canonical(body).size()>512*1024) return finish(ErrorCode::Unavailable,method,route,&ctx);
            return finish(ErrorCode::Ok,method,route,&ctx,body);
        }
        if(path=="/secrets" || path.startsWith("/secrets/"))
            return secrets(e,p,ctx,method,path,route);
        if(method=="GET" && path=="/snapshot") {
            if(!keys(p,{"sessionToken"})) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            if(!engine) return finish(ErrorCode::Unavailable,method,route,&ctx);
            const auto snapshot=engine->snapshot(ctx);
            if(!snapshot) return finish(snapshot.code(),method,route,&ctx);
            Json::Array resources,nodes,links,flows;
            std::set<std::string> visible,hosts,zones;
            for(const auto& item:snapshot.value().resources) {
                if(item.tenant!=ctx.tenant) continue;
                const auto decision=iam.can(ctx,"nimbus:resource:read",item.id,toString(item.kind),item.tags);
                policy=decision.policyId;
                if(!record(method,"/resources/:id",decision.allowed?ErrorCode::Ok:ErrorCode::Forbidden,&ctx))
                    return reply(ErrorCode::Unavailable);
                if(decision.allowed && resources.size()<200) {
                    visible.insert(item.id.toString());
                    if(!item.zone.empty()) zones.insert(item.zone);
                    if(item.host) hosts.insert(item.host->toString());
                    resources.push_back(resourceBody(item));
                }
            }
            for(const auto& node:snapshot.value().nodes)
                if(visible.count(node.id) || (node.kind==ResourceKind::Host && hosts.count(node.id))) {
                    if(!node.zone.empty()) zones.insert(node.zone);
                    nodes.emplace_back(Json::Object{{"id",bytes(node.id)},
                    {"label",bytes(node.label)},{"zone",bytes(node.zone)},{"kind",toString(node.kind)},{"state",int(node.state)}});
                }
            for(const auto& link:snapshot.value().links)
                if((visible.count(link.from) && (visible.count(link.to) || hosts.count(link.to))) ||
                   (visible.count(link.to) && hosts.count(link.from)) ||
                   (zones.count(link.from) && zones.count(link.to)))
                    links.emplace_back(Json::Object{{"from",bytes(link.from)},{"to",bytes(link.to)},
                        {"label",bytes(link.label)},{"degraded",link.degraded}});
            // Flow decisions come from real engine evaluations persisted in this
            // API database; a restart never turns them into invented history.
            if(QSqlQuery flowQuery(db); flowQuery.prepare(QStringLiteral(
                   "SELECT at,resource,subject,ingress,protocol,port,remote,allowed FROM api_flows "
                   "WHERE tenant=? ORDER BY at DESC,id DESC LIMIT 64"))) {
                flowQuery.addBindValue(bytes(ctx.tenant.toString()));
                if(flowQuery.exec()) {
                    while(flowQuery.next() && flows.size()<64) {
                        const auto resource=flowQuery.value(1).toString().toStdString();
                        const auto subject=flowQuery.value(2).toString().toStdString();
                        if(!visible.count(resource) && !visible.count(subject)) continue;
                        flows.emplace_back(Json::Object{{"at",static_cast<std::int64_t>(flowQuery.value(0).toLongLong())},
                            {"resource",QByteArray::fromStdString(resource)},
                            {"subject",QByteArray::fromStdString(subject)},
                            {"ingress",flowQuery.value(3).toInt()!=0},
                            {"protocol",flowQuery.value(4).toString().toUtf8()},
                            {"port",flowQuery.value(5).toInt()},
                            {"remote",flowQuery.value(6).toString().toUtf8()},
                            {"allowed",flowQuery.value(7).toInt()!=0}});
                    }
                }
            }
            // Global metrics/alerts and host-only topology are intentionally not disclosed.
            Json body=Json::Object{{"at",snapshot.value().at},{"resources",resources},{"nodes",nodes},
                                   {"links",links},{"flows",flows}};
            if(canonical(body).size()>512*1024) return finish(ErrorCode::Unavailable,method,route,&ctx);
            return finish(ErrorCode::Ok,method,route,&ctx,body);
        }
        if(method=="POST" && path.startsWith("/resources/") && path.endsWith("/desired")) {
            if(!keys(p,{"sessionToken","idempotencyKey","desired"}) || !p.count("desired") ||
               !p.at("desired").integer() || number(p,"desired")<1 || number(p,"desired")>4)
                return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            const auto id=ResourceId::fromString(path.mid(11,path.size()-19).toStdString());
            if(!id.isValid()) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            if(!engine) return finish(ErrorCode::Unavailable,method,route,&ctx);
            const auto resource=engine->getResource(ctx,id);
            if(!resource) return finish(resource.code(),method,route,&ctx);
            if(resource.value().tenant!=ctx.tenant) return finish(ErrorCode::NotFound,method,route,&ctx);
            Capacity requested;
            if(!authorizationCapacity(resource.value().kind,resource.value().capacity,resource.value().tags,requested))
                return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            const auto decision=iam.can(ctx,"nimbus:resource:update",id,toString(resource.value().kind),
                resource.value().tags,requested);
            policy=decision.policyId;
            if(!decision.allowed) return finish(ErrorCode::Forbidden,method,route,&ctx);
            return command(e,p,ctx,method,route,[&](const std::string&) {
                return reply(engine->setDesiredState(ctx,id,DesiredState(number(p,"desired"))).code());
            });
        }
        if(method=="GET" && (path=="/audit" || path=="/audit.csv" || path=="/audit/anomalies")) {
            if(!keys(p,{"sessionToken","from","to","limit"}))
                return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            for(const char* name:{"from","to","limit"})
                if(p.count(name) && !p.at(name).integer())
                    return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            AuditQuery query; query.tenant=ctx.tenant;
            query.from=number(p,"from",0);
            query.to=number(p,"to",std::numeric_limits<Tick>::max());
            const auto limit=number(p,"limit",200);
            if(query.from<0 || query.to<query.from || limit<1 || limit>200)
                return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            query.limit=std::size_t(limit);
            const auto decision=iam.can(ctx,"nimbus:audit:read",ResourceId(ctx.tenant.raw()),"Audit",{});
            policy=decision.policyId;
            if(!decision.allowed) return finish(ErrorCode::Forbidden,method,route,&ctx);
            if(!audit) return finish(ErrorCode::Unavailable,method,route,&ctx);
            Json body;
            if(path=="/audit.csv") {
                const auto rows=audit->query(query);
                if(!rows) return finish(rows.code(),method,route,&ctx);
                QByteArray csv="at,tenant,actor,method,path,host,port,result,policyId,requestHash\r\n";
                auto cell=[](QByteArray value) {
                    // Treat every exported cell as text: safe even with Unicode
                    // whitespace/BOM or control characters before a formula.
                    value.prepend('\'');
                    value.replace("\"","\"\"");
                    return '"'+value+'"';
                };
                std::size_t count=0;
                for(const auto& row:rows.value()) {
                    if(count>=query.limit) break;
                    if(!row.tenant || *row.tenant!=ctx.tenant) continue;
                    ++count;
                    const QList<QByteArray> fields{QByteArray::number(row.at),bytes(row.tenant->toString()),
                        row.actor?bytes(row.actor->toString()):QByteArray(),bytes(row.method),bytes(row.path),
                        bytes(row.origin.host),QByteArray::number(row.origin.port),QByteArray::number(int(row.result)),
                        bytes(row.policyId),bytes(row.requestHash)};
                    bool first=true;
                    for(const auto& field:fields) {
                        if(!first) csv+=',';
                        first=false; csv+=cell(field);
                    }
                    csv+="\r\n";
                    if(csv.size()>256*1024) return finish(ErrorCode::Unavailable,method,route,&ctx);
                }
                body=Json::Object{{"csv",csv}};
            } else if(path=="/audit") {
                const auto rows=audit->query(query);
                if(!rows) return finish(rows.code(),method,route,&ctx);
                Json::Array a;
                for(const auto& row:rows.value()) {
                    if(a.size()>=query.limit) break;
                    if(row.tenant && *row.tenant==ctx.tenant) a.push_back(auditBody(row));
                }
                body=std::move(a);
            } else {
                const auto rows=audit->anomalies(ctx.tenant);
                if(!rows) return finish(rows.code(),method,route,&ctx);
                Json::Array a;
                for(const auto& row:rows.value()) {
                    if(a.size()>=query.limit) break;
                    if(row.tenant && *row.tenant==ctx.tenant && row.at>=query.from && row.at<=query.to)
                        a.push_back(Json::Object{{"kind",int(row.kind)},{"at",row.at},
                            {"host",bytes(row.origin.host)},{"detail",bytes(row.detail)},{"confidence",row.confidence}});
                }
                body=std::move(a);
            }
            if(canonical(body).size()>512*1024)
                return finish(ErrorCode::Unavailable,method,route,&ctx);
            return finish(ErrorCode::Ok,method,route,&ctx,std::move(body));
        }
        if(method=="POST" && path=="/roles/assume") {
            if(!keys(p,{"sessionToken","roleId","durationMs"})) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            if(p.count("durationMs") && !p.at("durationMs").integer())
                return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            const auto id=RoleId::fromString(text(p,"roleId").toStdString());
            const auto duration=number(p,"durationMs",60000);
            if(!id.isValid() || duration<1 || duration>3600000) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            const auto role=iam.store().roleById(id);
            if(role && role.value().tenant==ctx.tenant)
                policy=iam.can(ctx,"nimbus:iam:role:assume",ResourceId(id.raw()),"role",{}).policyId;
            if(!record(method,route,ErrorCode::Ok,&ctx)) return reply(ErrorCode::Unavailable);
            const auto s=iam.assumeRole(ctx,id,duration);
            if(!s) return finish(s.code(),method,route,&ctx);
            if(!record(method,route,ErrorCode::Ok,&ctx)) {
                const auto minted=iam.contextForToken(s.value().token,origin);
                if(minted) (void)iam.revokeSession(minted.value(),s.value().id);
                return reply(ErrorCode::Unavailable);
            }
            return reply(ErrorCode::Ok,sessionBody(s.value()),201);
        }
        if((method=="POST" && path=="/sessions/revoke") || (method=="DELETE" && path.startsWith("/sessions/"))) {
            if(!keys(p,{"sessionToken","sessionId"})) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            const auto id=SessionId::fromString((method=="DELETE"?path.mid(10):text(p,"sessionId")).toStdString());
            if(!id.isValid()) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            const auto target=iam.store().sessionById(id);
            if(id!=ctx.session && target && target.value().tenant==ctx.tenant)
                policy=iam.can(ctx,"nimbus:iam:session:revoke",ResourceId(id.raw()),"session",{}).policyId;
            if(!record(method,route,ErrorCode::Ok,&ctx)) return reply(ErrorCode::Unavailable);
            const auto r=iam.revokeSession(ctx,id);
            return finish(r.code(),method,route,&ctx);
        }
        if(method=="GET" && path=="/resources") {
            if(!keys(p,{"sessionToken"})) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            if(!engine) return finish(ErrorCode::Unavailable,method,route,&ctx);
            ResourceFilter filter; filter.limit=200;
            const auto r=engine->listResources(ctx,filter);
            if(!r) return finish(r.code(),method,route,&ctx);
            Json::Array a;
            for(const auto& item:r.value()) {
                if(a.size()>=200) break;
                if(item.tenant==ctx.tenant) {
                    const auto decision=iam.can(ctx,"nimbus:resource:read",item.id,toString(item.kind),item.tags);
                    policy=decision.policyId;
                    if(!record(method,"/resources/:id",decision.allowed?ErrorCode::Ok:ErrorCode::Forbidden,&ctx))
                        return reply(ErrorCode::Unavailable);
                    if(decision.allowed) a.push_back(resourceBody(item));
                }
            }
            return finish(ErrorCode::Ok,method,route,&ctx,Json(a));
        }
        if(method=="GET" && path.startsWith("/resources/")) {
            if(!keys(p,{"sessionToken"})) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            const auto id=ResourceId::fromString(path.mid(11).toStdString());
            if(!engine) return finish(ErrorCode::Unavailable,method,route,&ctx);
            // Internal tenant-scoped authorization metadata lookup, not disclosure.
            // Only the actual resource kind/tags/ID may be used to decide access.
            const auto r=engine->getResource(ctx,id);
            if(!r) return finish(r.code()==ErrorCode::NotFound?ErrorCode::NotFound:ErrorCode::Unavailable,method,route,&ctx);
            if(r.value().tenant!=ctx.tenant) return finish(ErrorCode::NotFound,method,route,&ctx);
            const auto decision=iam.can(ctx,"nimbus:resource:read",id,toString(r.value().kind),r.value().tags);
            policy=decision.policyId;
            if(!decision.allowed)
                return finish(ErrorCode::Forbidden,method,route,&ctx);
            return finish(ErrorCode::Ok,method,route,&ctx,resourceBody(r.value()));
        }
        if(method=="POST" && (path=="/resources" || path=="/resources/preview"))
            return create(e,p,ctx,method,route,path=="/resources/preview");
        return finish(ErrorCode::InvalidArgument,method,route,&ctx);
    }
    Json dashboard(const Json::Object& p,const AuthContext& ctx,const QByteArray& method,const QByteArray& route) {
        if(!keys(p,{"sessionToken"})) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
        if(!iam.can(ctx,"nimbus:billing:read",ResourceId(ctx.tenant.raw()),"Billing",{}).allowed ||
           !iam.can(ctx,"nimbus:audit:read",ResourceId(ctx.tenant.raw()),"Audit",{}).allowed)
            return finish(ErrorCode::Forbidden,method,route,&ctx);
        if(!engine || !services.billing || !audit) return finish(ErrorCode::Unavailable,method,route,&ctx);
        ResourceFilter filter; filter.limit=1000;
        const auto rows=engine->listResources(ctx,filter);
        if(!rows || rows.value().size()>=1000) return finish(ErrorCode::Unavailable,method,route,&ctx);
        Capacity reserved;
        std::int64_t count=0,running=0;
        for(const auto& row:rows.value()) {
            if(row.tenant!=ctx.tenant || !iam.can(ctx,"nimbus:resource:read",row.id,toString(row.kind),row.tags).allowed) continue;
            if(row.capacity.isNegative() || reserved.cpuMilli>INT64_MAX-row.capacity.cpuMilli ||
               reserved.ramMiB>INT64_MAX-row.capacity.ramMiB || reserved.storageMiB>INT64_MAX-row.capacity.storageMiB)
                return finish(ErrorCode::Unavailable,method,route,&ctx);
            reserved=reserved+row.capacity; ++count;
            if(row.observed==ObservedState::Running) ++running;
        }
        if(auto* real=dynamic_cast<RealCloudEngine*>(engine)) {
            const auto settled=real->settleUsage(ctx);
            if(!settled) return finish(settled.code(),method,route,&ctx);
        }
        // Dashboard cost covers the last simulated 24 hours, never auth wall time.
        const auto now=engine->clock().now();
        if(now<0) return finish(ErrorCode::Unavailable,method,route,&ctx);
        const auto invoice=services.billing->invoice(ctx.tenant,std::max<Tick>(0,now-86400000),std::max<Tick>(1,now));
        const auto anomalies=audit->anomalies(ctx.tenant);
        if(!invoice || !anomalies) return finish(ErrorCode::Unavailable,method,route,&ctx);
        std::int64_t alerts=0;
        for(const auto& alert:anomalies.value()) if(alert.tenant && *alert.tenant==ctx.tenant) ++alerts;
        const auto rate=std::int64_t(callTimes[bytes(ctx.tenant.toString())].size())*1000;
        Json::Object body{{"scope","tenant"},{"at",now},{"resourceCount",count},{"runningResources",running},
            {"reservedCapacity",Json::Object{{"cpuMilli",reserved.cpuMilli},{"ramMiB",reserved.ramMiB},{"storageMiB",reserved.storageMiB}}},
            {"cost",invoice.value().total},{"callsPerSecondMilli",rate},{"activeAlerts",alerts}};
        if(ctx.actor==services.simulationOperator &&
           iam.can(ctx,"nimbus:platform:read",ResourceId(ctx.tenant.raw()),"Tenant",{}).allowed) {
            const auto utilization=engine->utilization(ctx);
            if(!utilization || !std::isfinite(utilization.value().fillRatio) || !std::isfinite(utilization.value().fragmentation))
                return finish(ErrorCode::Unavailable,method,route,&ctx);
            body["scope"]="platform";
            body["fillRatioPermille"]=std::int64_t(std::clamp(utilization.value().fillRatio,0.,1.)*1000);
            body["fragmentationPermille"]=std::int64_t(std::clamp(utilization.value().fragmentation,0.,1.)*1000);
        }
        return finish(ErrorCode::Ok,method,route,&ctx,body);
    }
    Json billingConsole(const Json::Object& e,const Json::Object& p,const AuthContext& ctx,
                        const QByteArray& method,const QByteArray& path,const QByteArray& route) {
        const auto decision=iam.can(ctx,method=="POST"?"nimbus:billing:manage":"nimbus:billing:read",
                                    ResourceId(ctx.tenant.raw()),"Billing",{});
        policy=decision.policyId;
        if(!decision.allowed) return finish(ErrorCode::Forbidden,method,route,&ctx);
        if(!services.billing) return finish(ErrorCode::Unavailable,method,route,&ctx);
        if(path=="/quotas" && method=="GET") {
            if(!keys(p,{"sessionToken"})) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            auto* real=dynamic_cast<RealCloudEngine*>(engine);
            if(!real) return finish(ErrorCode::Unavailable,method,route,&ctx);
            const auto quota=services.billing->getQuota(ctx.tenant);
            const auto usage=real->quotaUsage(ctx);
            if(!quota || !usage) return finish(ErrorCode::Unavailable,method,route,&ctx);
            const auto& q=quota.value(); const auto& u=usage.value();
            return finish(ErrorCode::Ok,method,route,&ctx,Json::Object{
                {"quota",Json::Object{{"maxVms",q.maxVms},{"maxCpuMilli",q.maxCpuMilli},{"maxRamMiB",q.maxRamMiB},
                    {"maxStorageMiB",q.maxStorageMiB},{"maxNetworks",q.maxNetworks},{"softSpendLimit",q.softSpendLimit},
                    {"hardSpendLimit",q.hardSpendLimit}}},
                {"usage",Json::Object{{"vms",u.vms},{"cpuMilli",u.cpuMilli},{"ramMiB",u.ramMiB},{"storageMiB",u.storageMiB},
                    {"networks",u.networks},{"spent",u.spent}}}});
        }
        if(path=="/usage" && method=="GET") {
            if(!keys(p,{"sessionToken","from","to"}) || !p.count("from") || !p.count("to") ||
               !p.at("from").integer() || !p.at("to").integer() || number(p,"from")<0 ||
               number(p,"to")<number(p,"from") || number(p,"to")-number(p,"from")>31622400000LL)
                return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            if(auto* real=dynamic_cast<RealCloudEngine*>(engine)) {
                const auto settled=real->settleUsage(ctx);
                if(!settled) return finish(settled.code(),method,route,&ctx);
            }
            const auto rows=services.billing->usageEvents(ctx.tenant,number(p,"from"),number(p,"to"));
            if(!rows) return finish(rows.code(),method,route,&ctx);
            std::int64_t cpu=0,storage=0,traffic=0;
            auto add=[](std::int64_t& sum,std::int64_t value) {
                if(value<0 || sum>std::numeric_limits<std::int64_t>::max()-value) return false;
                sum+=value; return true;
            };
            Json::Array events;
            for(const auto& row:rows.value()) {
                if(row.tenant!=ctx.tenant) return finish(ErrorCode::Unavailable,method,route,&ctx);
                if(!add(cpu,row.cpuSeconds) || !add(storage,row.storageMiBSeconds) || !add(traffic,row.trafficMiB))
                    return finish(ErrorCode::Unavailable,method,route,&ctx);
                events.emplace_back(Json::Object{{"resourceId",bytes(row.resource.toString())},
                    {"templateName",bytes(row.templateName)},{"from",row.periodStart},{"to",row.periodEnd},
                    {"cpuSeconds",row.cpuSeconds},{"storageMiBSeconds",row.storageMiBSeconds},{"trafficMiB",row.trafficMiB}});
            }
            Json body=Json::Object{{"from",number(p,"from")},{"to",number(p,"to")},{"events",events},
                {"cpuSeconds",cpu},{"storageMiBSeconds",storage},{"trafficMiB",traffic}};
            if(canonical(body).size()>512*1024) return finish(ErrorCode::Unavailable,method,route,&ctx);
            return finish(ErrorCode::Ok,method,route,&ctx,body);
        }
        if(path=="/quotas" && method=="POST") {
            if(p.size()!=9 || !keys(p,{"sessionToken","idempotencyKey","maxVms","maxCpuMilli","maxRamMiB",
                                      "maxStorageMiB","maxNetworks","softSpendLimit","hardSpendLimit"}))
                return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            for(const char* field:{"maxVms","maxCpuMilli","maxRamMiB","maxStorageMiB","maxNetworks","softSpendLimit","hardSpendLimit"})
                if(!p.at(field).integer() || number(p,field)<0 ||
                   number(p,field)>((QByteArray(field)=="maxVms" || QByteArray(field)=="maxNetworks")?
                                    std::int64_t(INT32_MAX):std::numeric_limits<std::int64_t>::max()))
                    return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            Quota quota;
            quota.maxVms=std::int32_t(number(p,"maxVms")); quota.maxNetworks=std::int32_t(number(p,"maxNetworks"));
            quota.maxCpuMilli=number(p,"maxCpuMilli"); quota.maxRamMiB=number(p,"maxRamMiB");
            quota.maxStorageMiB=number(p,"maxStorageMiB"); quota.softSpendLimit=number(p,"softSpendLimit");
            quota.hardSpendLimit=number(p,"hardSpendLimit");
            if(quota.hardSpendLimit && quota.softSpendLimit>quota.hardSpendLimit)
                return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            return command(e,p,ctx,method,route,[&](const std::string&) {
                try { services.billing->setQuota(ctx.tenant,quota); return reply(ErrorCode::Ok); }
                catch(...) { return reply(ErrorCode::Unavailable); }
            });
        }
        return finish(ErrorCode::InvalidArgument,method,route,&ctx);
    }
    Json identity(const Json::Object& e,const Json::Object& p,const AuthContext& ctx,
                  const QByteArray& method,const QByteArray& path,const QByteArray& route) {
        const auto decision=iam.can(ctx,method=="GET"?"nimbus:iam:identity:read":"nimbus:iam:identity:write",
                                    ResourceId(ctx.tenant.raw()),"Tenant",{});
        policy=decision.policyId;
        if(!decision.allowed) return finish(ErrorCode::Forbidden,method,route,&ctx);
        auto boundBody=[](const PermissionBound& bound) {
            Json::Array actions;
            for(const auto& action:bound.maxActions) actions.emplace_back(bytes(action));
            return Json(Json::Object{{"maxActions",actions},{"maxResources",Json::Object{
                {"cpuMilli",bound.maxResources.cpuMilli},{"ramMiB",bound.maxResources.ramMiB},
                {"storageMiB",bound.maxResources.storageMiB}}},{"maxSpend",bound.maxSpend}});
        };
        if(method=="GET" && (path=="/identity" || path=="/identity/users" ||
                            path=="/identity/groups" || path=="/identity/roles")) {
            if(!keys(p,{"sessionToken"})) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            const auto users=iam.store().users();
            const auto groups=iam.store().groups();
            const auto roles=iam.store().roles();
            if(!users || !groups || !roles) return finish(ErrorCode::Unavailable,method,route,&ctx);
            std::set<std::string> localGroups,localRoles;
            Json::Array us,gs,rs;
            for(const auto& row:roles.value()) if(row.tenant==ctx.tenant) {
                localRoles.insert(row.id.toString());
                rs.emplace_back(Json::Object{{"id",bytes(row.id.toString())},{"name",bytes(row.name)},{"bound",boundBody(row.bound)}});
            }
            for(const auto& row:groups.value()) if(row.tenant==ctx.tenant) localGroups.insert(row.id.toString());
            for(const auto& row:groups.value()) if(row.tenant==ctx.tenant) {
                const auto members=iam.store().rolesOfGroup(row.id);
                if(!members) return finish(ErrorCode::Unavailable,method,route,&ctx);
                Json::Array ids;
                for(const auto& id:members.value()) if(localRoles.count(id.toString())) ids.emplace_back(bytes(id.toString()));
                gs.emplace_back(Json::Object{{"id",bytes(row.id.toString())},{"name",bytes(row.name)},{"roleIds",ids}});
            }
            for(const auto& row:users.value()) if(row.tenant==ctx.tenant) {
                const auto memberships=iam.store().groupsOfUser(row.id);
                const auto assignments=iam.store().rolesOfUser(row.id);
                if(!memberships || !assignments) return finish(ErrorCode::Unavailable,method,route,&ctx);
                Json::Array gids,rids;
                for(const auto& id:memberships.value()) if(localGroups.count(id.toString())) gids.emplace_back(bytes(id.toString()));
                for(const auto& id:assignments.value()) if(localRoles.count(id.toString())) rids.emplace_back(bytes(id.toString()));
                us.emplace_back(Json::Object{{"id",bytes(row.id.toString())},{"name",bytes(row.name)},
                    {"active",row.active},{"groupIds",gids},{"roleIds",rids}});
            }
            Json body=Json::Object{{"users",us},{"groups",gs},{"roles",rs}};
            if(canonical(body).size()>512*1024) return finish(ErrorCode::Unavailable,method,route,&ctx);
            return finish(ErrorCode::Ok,method,route,&ctx,body);
        }
        if(method!="POST") return finish(ErrorCode::InvalidArgument,method,route,&ctx);
        if(path=="/identity/users" || path=="/identity/groups" || path=="/identity/roles") {
            if(!keys(p,{"sessionToken","idempotencyKey","name","bound"}) ||
               !p.count("name") || !p.at("name").string() || text(p,"name").trimmed().isEmpty() ||
               text(p,"name").size()>128 || (path!="/identity/roles" && p.count("bound")))
                return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            PermissionBound bound;
            if(path=="/identity/roles") {
                if(!p.count("bound") || !p.at("bound").object()) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
                const auto& b=*p.at("bound").object();
                if(b.size()!=3 || !keys(b,{"maxActions","maxResources","maxSpend"}) ||
                   !std::get_if<Json::Array>(&b.at("maxActions").value) || !b.at("maxResources").object() || !b.at("maxSpend").integer())
                    return finish(ErrorCode::InvalidArgument,method,route,&ctx);
                for(const auto& action:*std::get_if<Json::Array>(&b.at("maxActions").value)) {
                    if(!action.string()) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
                    bound.maxActions.push_back(action.string()->toStdString());
                }
                const auto& capacity=*b.at("maxResources").object();
                if(capacity.size()!=3 || !keys(capacity,{"cpuMilli","ramMiB","storageMiB"}))
                    return finish(ErrorCode::InvalidArgument,method,route,&ctx);
                for(const auto& item:capacity) if(!item.second.integer()) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
                bound.maxResources={number(capacity,"cpuMilli"),number(capacity,"ramMiB"),number(capacity,"storageMiB")};
                bound.maxSpend=number(b,"maxSpend");
                if(!core::iam::validPermissionBound(bound)) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            }
            return command(e,p,ctx,method,route,[&](const std::string&) {
                if(path=="/identity/users") {
                    const auto r=iam.createUser(ctx,text(p,"name").toStdString());
                    return r?reply(ErrorCode::Ok,Json::Object{{"id",bytes(r.value().toString())}},201):reply(r.code());
                }
                if(path=="/identity/groups") {
                    const auto r=iam.createGroup(ctx,text(p,"name").toStdString());
                    return r?reply(ErrorCode::Ok,Json::Object{{"id",bytes(r.value().toString())}},201):reply(r.code());
                }
                const auto r=iam.createRole(ctx,text(p,"name").toStdString(),bound);
                return r?reply(ErrorCode::Ok,Json::Object{{"id",bytes(r.value().toString())}},201):reply(r.code());
            });
        }
        if(path=="/identity/group-members" || path=="/identity/role-members") {
            if(!keys(p,{"sessionToken","idempotencyKey","userId","groupId","roleId"}))
                return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            const auto user=UserId::fromString(text(p,"userId").toStdString());
            const auto group=core::iam::GroupId::fromString(text(p,"groupId").toStdString());
            const auto role=RoleId::fromString(text(p,"roleId").toStdString());
            if(path=="/identity/group-members" && (!user.isValid() || !group.isValid() || p.count("roleId")))
                return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            if(path=="/identity/role-members" && (!role.isValid() || bool(p.count("userId"))==bool(p.count("groupId")) ||
               (p.count("userId") && !user.isValid()) || (p.count("groupId") && !group.isValid())))
                return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            if(user.isValid()) {
                const auto row=iam.store().userById(user);
                if(!row || row.value().tenant!=ctx.tenant) return finish(ErrorCode::NotFound,method,route,&ctx);
            }
            if(group.isValid()) {
                const auto rows=iam.store().groups();
                if(!rows) return finish(ErrorCode::Unavailable,method,route,&ctx);
                if(std::none_of(rows.value().begin(),rows.value().end(),
                    [&](const auto& row){return row.id==group && row.tenant==ctx.tenant;}))
                    return finish(ErrorCode::NotFound,method,route,&ctx);
            }
            if(role.isValid()) {
                const auto row=iam.store().roleById(role);
                if(!row || row.value().tenant!=ctx.tenant) return finish(ErrorCode::NotFound,method,route,&ctx);
            }
            return command(e,p,ctx,method,route,[&](const std::string&) {
                const auto r=path=="/identity/group-members"?iam.addGroupMember(ctx,user,group):
                    iam.addRoleMember(ctx,role,user.isValid()?std::optional<UserId>(user):std::nullopt,
                                      group.isValid()?std::optional<core::iam::GroupId>(group):std::nullopt);
                return reply(r.code());
            });
        }
        return finish(ErrorCode::InvalidArgument,method,route,&ctx);
    }
    Json integrated(const Json::Object& e,const Json::Object& p,const AuthContext& ctx,
                    const QByteArray& method,const QByteArray& path,const QByteArray& route) {
        auto* real=dynamic_cast<RealCloudEngine*>(engine);
        if(!real) return finish(ErrorCode::Unavailable,method,route,&ctx);
        if(method=="POST" && (path=="/simulation/advance" || path=="/simulation/inject")) {
            if(!services.simulationOperator.isValid() || ctx.actor!=services.simulationOperator)
                return finish(ErrorCode::Forbidden,method,route,&ctx);
            const auto decision=iam.can(ctx,"nimbus:simulation:inject",ResourceId(ctx.tenant.raw()),"Simulation",{});
            policy=decision.policyId;
            if(!decision.allowed) return finish(ErrorCode::Forbidden,method,route,&ctx);
            if(path=="/simulation/inject") {
                if(!keys(p,{"sessionToken","idempotencyKey","type","subject","detail"}) ||
                   !p.count("type") || !p.at("type").string() ||
                   !p.count("subject") || !p.at("subject").string() ||
                   !p.count("detail") || !p.at("detail").string() ||
                   text(p,"subject").isEmpty() || text(p,"subject").size()>128 ||
                   text(p,"detail").size()>4096)
                    return finish(ErrorCode::InvalidArgument,method,route,&ctx);
                const auto type=text(p,"type");
                if(type!="host.failed" && type!="host.recovered" && type!="zone.failed" &&
                   type!="zone.recovered" && type!="link.latency" && type!="link.loss" &&
                   type!="load.spike" && type!="load.normal")
                    return finish(ErrorCode::InvalidArgument,method,route,&ctx);
                Json detail;
                if(!parse(text(p,"detail"),detail) || !detail.object())
                    return finish(ErrorCode::InvalidArgument,method,route,&ctx);
                SimulationEvent event; event.at=real->clock().now();
                event.type=type.toStdString(); event.subject=text(p,"subject").toStdString();
                event.detail=text(p,"detail").toStdString();
                return command(e,p,ctx,method,route,[&](const std::string&) {
                    return reply(real->applySimulationEvent(event).code());
                });
            }
            if(!keys(p,{"sessionToken","idempotencyKey","milliseconds"}) || !p.count("milliseconds") ||
               !p.at("milliseconds").integer() || number(p,"milliseconds")<1 || number(p,"milliseconds")>60000 ||
               real->clock().now()<0 || real->clock().now()>std::numeric_limits<Tick>::max()-60000)
                return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            return command(e,p,ctx,method,route,[&](const std::string&) {
                real->clock().advance(number(p,"milliseconds"));
                return reply(real->tick(ctx).code());
            });
        }
        const auto parts=path.split('/');
        if(parts.size()<3 || parts.size()>4) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
        const auto id=ResourceId::fromString(parts[2].toStdString());
        if(!id.isValid()) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
        const auto resource=real->getResource(ctx,id);
        if(!resource) return finish(resource.code(),method,route,&ctx);
        if(resource.value().tenant!=ctx.tenant) return finish(ErrorCode::NotFound,method,route,&ctx);
        Capacity requested;
        if(!authorizationCapacity(resource.value().kind,resource.value().capacity,resource.value().tags,requested))
            return finish(ErrorCode::InvalidArgument,method,route,&ctx);
        const auto decision=iam.can(ctx,method=="GET"?"nimbus:resource:read":"nimbus:resource:update",
            id,toString(resource.value().kind),resource.value().tags,requested);
        policy=decision.policyId;
        if(!decision.allowed) return finish(ErrorCode::Forbidden,method,route,&ctx);
        if(parts[1]=="deployments" && method=="GET" && parts.size()==3) {
            if(!keys(p,{"sessionToken"})) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            const auto r=real->deploymentSnapshot(ctx,id);
            if(!r) return finish(r.code(),method,route,&ctx);
            const auto& s=r.value();
            Json::Array replicas;
            for(const auto& replica:s.replicas)
                replicas.emplace_back(Json::Object{{"id",bytes(replica.id.toString())},
                    {"revision",bytes(replica.revision)},{"observed",int(replica.observed)},{"healthy",replica.healthy}});
            return finish(ErrorCode::Ok,method,route,&ctx,Json::Object{
                {"id",bytes(s.id.toString())},{"currentRevision",bytes(s.currentRevision)},{"targetRevision",bytes(s.targetRevision)},
                {"phase",f4::toString(s.phase)},{"desired",int(s.desired)},{"observed",int(s.observed)},
                {"desiredInstances",std::int64_t(s.desiredInstances)},{"observedInstances",std::int64_t(s.observedInstances)},
                {"healthyInstances",std::int64_t(s.healthyInstances)},{"rollbacks",std::int64_t(s.metrics.rollbacks)},
                {"replicas",replicas}});
        }
        if(method!="POST" || parts.size()!=4) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
        if(parts[1]=="security-groups" && parts[3]=="configure") {
            if(!keys(p,{"sessionToken","idempotencyKey","rules"}) || !p.count("rules"))
                return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            const auto* rules=std::get_if<Json::Array>(&p.at("rules").value);
            if(!rules || rules->size()>64) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            std::vector<SecurityGroupRule> parsed;
            for(const auto& value:*rules) {
                const auto* obj=value.object();
                if(!obj || !keys(*obj,{"ingress","protocol","portFrom","portTo","cidr","stateful"}) ||
                   obj->size()!=6 || !obj->at("protocol").string() || !obj->at("cidr").string() ||
                   !obj->at("portFrom").integer() || !obj->at("portTo").integer() ||
                   !std::get_if<bool>(&obj->at("ingress").value) || !std::get_if<bool>(&obj->at("stateful").value) ||
                   number(*obj,"portFrom")<0 || number(*obj,"portFrom")>65535 ||
                   number(*obj,"portTo")<0 || number(*obj,"portTo")>65535)
                    return finish(ErrorCode::InvalidArgument,method,route,&ctx);
                SecurityGroupRule rule;
                rule.ingress=std::get<bool>(obj->at("ingress").value);
                rule.stateful=std::get<bool>(obj->at("stateful").value);
                rule.protocol=text(*obj,"protocol").toStdString();
                rule.cidr=text(*obj,"cidr").toStdString();
                rule.portFrom=std::uint16_t(number(*obj,"portFrom"));
                rule.portTo=std::uint16_t(number(*obj,"portTo"));
                parsed.push_back(rule);
            }
            return command(e,p,ctx,method,route,[&](const std::string&) {
                return reply(real->configureSecurityGroup(ctx,id,parsed).code());
            },true);
        }
        if((parts[1]=="security-groups" && parts[3]=="evaluate") ||
           (parts[1]=="resources" && parts[3]=="traffic")) {
            const bool traffic=parts[1]=="resources";
            ResourceId trafficGroup;
            if(traffic) {
                if(resource.value().kind!=ResourceKind::VirtualMachine ||
                   resource.value().desired==DesiredState::Absent)
                    return finish(ErrorCode::InvalidArgument,method,route,&ctx);
                const auto tag=resource.value().tags.find("nimbus/securityGroup");
                if(tag==resource.value().tags.end())
                    return finish(ErrorCode::PreconditionFailed,method,route,&ctx);
                const auto groupId=ResourceId::fromString(tag->second);
                if(!groupId.isValid() || tag->second!=groupId.toString())
                    return finish(ErrorCode::StorageFailure,method,route,&ctx);
                trafficGroup=groupId;
                const auto group=real->getResource(ctx,groupId);
                if(!group) return finish(group.code(),method,route,&ctx);
                if(group.value().kind!=ResourceKind::SecurityGroup || group.value().desired==DesiredState::Absent)
                    return finish(ErrorCode::InvalidArgument,method,route,&ctx);
                const auto access=iam.can(ctx,"nimbus:resource:read",groupId,"SecurityGroup",group.value().tags);
                policy=access.policyId;
                if(!access.allowed) return finish(ErrorCode::Forbidden,method,route,&ctx);
            }
            if(!keys(p,{"sessionToken","idempotencyKey","ingress","protocol","port","remote"}) ||
               !p.count("ingress") || !std::get_if<bool>(&p.at("ingress").value) ||
               !p.count("protocol") || !p.at("protocol").string() ||
               !p.count("remote") || !p.at("remote").string() ||
               !p.count("port") || !p.at("port").integer() || number(p,"port")<0 || number(p,"port")>65535)
                return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            return command(e,p,ctx,method,route,[&](const std::string&) {
                const auto result=traffic?
                    real->evaluateResourceTraffic(ctx,id,std::get<bool>(p.at("ingress").value),
                        text(p,"protocol").toStdString(),int(number(p,"port")),text(p,"remote").toStdString()):
                    real->evaluateSecurityGroup(ctx,id,std::get<bool>(p.at("ingress").value),
                        text(p,"protocol").toStdString(),int(number(p,"port")),text(p,"remote").toStdString());
                if(result)
                    recordFlow(ctx.tenant,traffic?id:id,traffic?trafficGroup:id,
                               std::get<bool>(p.at("ingress").value),text(p,"protocol").toStdString(),
                               int(number(p,"port")),text(p,"remote").toStdString(),result.value());
                return result?reply(ErrorCode::Ok,Json::Object{{"allowed",result.value()}}):reply(result.code());
            },true);
        }
        if(parts[1]=="networks" && parts[3]=="configure") {
            if(!keys(p,{"sessionToken","idempotencyKey","cidr"}) || !p.count("cidr") ||
               !p.at("cidr").string() || text(p,"cidr").isEmpty() || text(p,"cidr").size()>32)
                return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            return command(e,p,ctx,method,route,[&](const std::string&) {
                return reply(real->configureNetwork(ctx,id,text(p,"cidr").toStdString()).code());
            });
        }
        if(parts[1]=="networks" && parts[3]=="allocate") {
            if(!keys(p,{"sessionToken","idempotencyKey","ownerId"}) || !p.count("ownerId") || !p.at("ownerId").string())
                return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            const auto owner=ResourceId::fromString(text(p,"ownerId").toStdString());
            if(!owner.isValid()) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            const auto target=real->getResource(ctx,owner);
            if(!target) return finish(target.code(),method,route,&ctx);
            if(target.value().tenant!=ctx.tenant) return finish(ErrorCode::NotFound,method,route,&ctx);
            const auto access=iam.can(ctx,"nimbus:resource:update",owner,toString(target.value().kind),target.value().tags);
            policy=access.policyId;
            if(!access.allowed) return finish(ErrorCode::Forbidden,method,route,&ctx);
            return command(e,p,ctx,method,route,[&](const std::string&) {
                const auto r=real->allocateAddress(ctx,id,owner);
                return r?reply(ErrorCode::Ok,Json::Object{{"address",bytes(r.value())}}):reply(r.code());
            });
        }
        if(parts[1]=="deployments" && parts[3]=="revision") {
            if(!keys(p,{"sessionToken","idempotencyKey","revision"}) || !p.count("revision") ||
               !p.at("revision").string() || text(p,"revision").isEmpty() || text(p,"revision").size()>128)
                return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            return command(e,p,ctx,method,route,[&](const std::string&) {
                return reply(real->requestRevision(ctx,id,text(p,"revision").toStdString()).code());
            });
        }
        if(parts[1]=="deployments" && parts[3]=="load") {
            if(!keys(p,{"sessionToken","idempotencyKey","percent"}) || !p.count("percent") ||
               !p.at("percent").integer() || number(p,"percent")<0 || number(p,"percent")>100)
                return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            return command(e,p,ctx,method,route,[&](const std::string&) {
                return reply(real->observeLoad(ctx,id,int(number(p,"percent"))).code());
            });
        }
        if(parts[1]=="deployments" && parts[3]=="health") {
            if(!keys(p,{"sessionToken","idempotencyKey","replicaId","healthy"}) || !p.count("replicaId") ||
               !p.at("replicaId").string() || !p.count("healthy") ||
               !std::holds_alternative<bool>(p.at("healthy").value))
                return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            const auto replica=ResourceId::fromString(text(p,"replicaId").toStdString());
            if(!replica.isValid()) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            return command(e,p,ctx,method,route,[&](const std::string&) {
                return reply(real->setReplicaHealth(ctx,id,replica,std::get<bool>(p.at("healthy").value)).code());
            });
        }
        return finish(ErrorCode::InvalidArgument,method,route,&ctx);
    }
    Json secrets(const Json::Object& e,const Json::Object& p,const AuthContext& ctx,
                 const QByteArray& method,const QByteArray& path,const QByteArray& route) {
        if(!services.secrets) return finish(ErrorCode::Unavailable,method,route,&ctx);
        if(path=="/secrets" && method=="GET") {
            if(!keys(p,{"sessionToken"})) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            const auto rows=services.secrets->list(ctx);
            if(!rows) return finish(rows.code(),method,route,&ctx);
            Json::Array body;
            for(const auto& row:rows.value()) {
                if(row.tenant!=ctx.tenant || body.size()>=200) continue;
                const auto decision=iam.can(ctx,"nimbus:secret:read",ResourceId(row.id.raw()),"secret",{});
                policy=decision.policyId;
                if(!record(method,"/secrets/:id",decision.allowed?ErrorCode::Ok:ErrorCode::Forbidden,&ctx))
                    return reply(ErrorCode::Unavailable);
                if(!decision.allowed) continue;
                body.emplace_back(Json::Object{{"id",bytes(row.id.toString())},{"name",bytes(row.name)},
                    {"currentVersion",std::int64_t(row.currentVersion)},{"createdAt",row.createdAt},{"rotatedAt",row.rotatedAt}});
            }
            return finish(ErrorCode::Ok,method,route,&ctx,body);
        }
        if(path=="/secrets" && method=="POST") {
            if(!keys(p,{"sessionToken","idempotencyKey","name","plaintext"}) ||
               !p.count("name") || !p.at("name").string() || text(p,"name").isEmpty() || text(p,"name").size()>128 ||
               !p.count("plaintext") || !p.at("plaintext").string() ||
               text(p,"plaintext").isEmpty() || text(p,"plaintext").size()>65536)
                return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            // SecretVault rechecks authoritative IAM. Preflight also gates durable claims.
            const auto decision=iam.can(ctx,"nimbus:secret:write",ResourceId(ctx.tenant.raw()),"secret",{});
            policy=decision.policyId;
            if(!decision.allowed) return finish(ErrorCode::Forbidden,method,route,&ctx);
            return command(e,p,ctx,method,route,[&](const std::string&) {
                const auto r=services.secrets->put(ctx,text(p,"name").toStdString(),text(p,"plaintext").toStdString());
                return r?reply(ErrorCode::Ok,Json::Object{{"id",bytes(r.value().toString())}},201):reply(r.code());
            },true);
        }
        const auto parts=path.split('/');
        if(parts.size()<3 || parts.size()>4) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
        const auto id=SecretId::fromString(parts[2].toStdString());
        if(!id.isValid()) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
        if(method=="POST" && parts.size()==4 && parts[3]=="rotate") {
            if(!keys(p,{"sessionToken","idempotencyKey"})) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            // SecretVault performs authoritative tenant isolation and write authorization.
            const auto decision=iam.can(ctx,"nimbus:secret:write",ResourceId(id.raw()),"secret",{});
            policy=decision.policyId;
            if(!decision.allowed) return finish(ErrorCode::Forbidden,method,route,&ctx);
            return command(e,p,ctx,method,route,[&](const std::string&) {
                return reply(services.secrets->rotate(ctx,id).code());
            },true);
        }
        if(method=="GET" && parts.size()==4 && parts[3]=="versions") {
            if(!keys(p,{"sessionToken"})) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            const auto r=services.secrets->versions(ctx,id);
            if(!r) return finish(r.code(),method,route,&ctx);
            Json::Array body;
            for(const auto& row:r.value()) {
                if(body.size()>=200) break;
                body.emplace_back(Json::Object{{"version",std::int64_t(row.version)},{"createdAt",row.createdAt},{"active",row.active}});
            }
            return finish(ErrorCode::Ok,method,route,&ctx,body);
        }
        if(method=="GET" && parts.size()==3) {
            if(!keys(p,{"sessionToken","version"}) || (p.count("version") && !p.at("version").integer()) ||
               number(p,"version")<0 || std::uint64_t(number(p,"version"))>UINT32_MAX)
                return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            const auto r=services.secrets->get(ctx,id,std::uint32_t(number(p,"version")));
            if(!r) return finish(r.code(),method,route,&ctx);
            // Deliberately read-only: plaintext never enters api_commands.
            return finish(ErrorCode::Ok,method,route,&ctx,Json::Object{{"plaintext",bytes(r.value())}});
        }
        return finish(ErrorCode::InvalidArgument,method,route,&ctx);
    }
    Json create(const Json::Object& e,const Json::Object& p,const AuthContext& ctx,
                const QByteArray& method,const QByteArray& route,bool preview=false) {
        if(!keys(p,{"sessionToken","idempotencyKey","kind","name","image","flavor","zone","cpuMilli","ramMiB","storageMiB","tags","affinity","antiAffinity","priority"}))
            return finish(ErrorCode::InvalidArgument,method,route,&ctx);
        for(const char* k:{"kind","name","image","flavor","zone"})
            if(p.count(k) && !p.at(k).string()) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
        const auto key=number(e,"idempotencyKey");
        if(key==0 || number(p,"idempotencyKey")!=key) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
        ResourceSpec spec;
        if(p.count("priority") && (!p.at("priority").integer() ||
           number(p,"priority") < -1000 || number(p,"priority") > 1000))
            return finish(ErrorCode::InvalidArgument,method,route,&ctx);
        spec.priority=int(number(p,"priority"));
        for(const char* field:{"affinity","antiAffinity"}) {
            if(!p.count(field)) continue;
            const auto* list=std::get_if<Json::Array>(&p.at(field).value);
            if(!list || list->size()>32) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            auto& target=QByteArray(field)=="affinity"?spec.affinity:spec.antiAffinity;
            for(const auto& value:*list) {
                if(!value.string()) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
                const auto id=ResourceId::fromString(value.string()->toStdString());
                if(!id.isValid()) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
                target.push_back(id);
            }
        }
        const auto kind=text(p,"kind");
        if(kind=="VirtualMachine") spec.kind=ResourceKind::VirtualMachine;
        else if(kind=="Container") spec.kind=ResourceKind::Container;
        else if(kind=="Volume") spec.kind=ResourceKind::Volume;
        else if(kind=="Network") spec.kind=ResourceKind::Network;
        else if(kind=="SecurityGroup") spec.kind=ResourceKind::SecurityGroup;
        else if(kind=="PublicAddress") spec.kind=ResourceKind::PublicAddress;
        else if(kind=="Deployment") spec.kind=ResourceKind::Deployment;
        else return finish(ErrorCode::InvalidArgument,method,route,&ctx);
        if(spec.kind!=ResourceKind::VirtualMachine && spec.kind!=ResourceKind::Container &&
           (!spec.affinity.empty() || !spec.antiAffinity.empty() || spec.priority!=0))
            return finish(ErrorCode::InvalidArgument,method,route,&ctx);
        spec.name=text(p,"name").toStdString(); spec.image=text(p,"image").toStdString();
        for(const char* field:{"cpuMilli","ramMiB","storageMiB"})
            if(p.count(field) && !p.at(field).integer()) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
        if(p.count("tags")) {
            if(!p.at("tags").object() || p.at("tags").object()->size()>32)
                return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            for(const auto& [tag,value]:*p.at("tags").object()) {
                if(tag.isEmpty() || tag.size()>64 || !value.string() || value.string()->size()>256)
                    return finish(ErrorCode::InvalidArgument,method,route,&ctx);
                spec.tags.emplace(tag.toStdString(),value.string()->toStdString());
            }
        }
        spec.templateName=text(p,"flavor").toStdString(); spec.availabilityZone=text(p,"zone").toStdString();
        spec.requested={number(p,"cpuMilli",-1),number(p,"ramMiB",-1),number(p,"storageMiB",-1)};
        if(spec.name.empty() || spec.name.size()>128 || spec.image.size()>128 || spec.templateName.size()>128 ||
           spec.availabilityZone.size()>128 || spec.requested.isNegative() ||
           spec.requested.cpuMilli>1000000000 || spec.requested.ramMiB>1000000000 ||
           spec.requested.storageMiB>1000000000) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
        spec.desired=DesiredState::Present;
        Capacity requested;
        if(!authorizationCapacity(spec.kind,spec.requested,spec.tags,requested))
            return finish(ErrorCode::InvalidArgument,method,route,&ctx);
        const auto decision=iam.can(ctx,"nimbus:resource:create",ResourceId(ctx.tenant.raw()),toString(spec.kind),spec.tags,requested);
        policy=decision.policyId;
        if(!decision.allowed)
            return finish(ErrorCode::Forbidden,method,route,&ctx);
        if(!engine || !audit) return finish(ErrorCode::Unavailable,method,route,&ctx);
        const auto groupTag=spec.tags.find("nimbus/securityGroup");
        if(groupTag!=spec.tags.end()) {
            const auto groupId=ResourceId::fromString(groupTag->second);
            if(spec.kind!=ResourceKind::VirtualMachine || !groupId.isValid() ||
               groupTag->second!=groupId.toString())
                return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            const auto group=engine->getResource(ctx,groupId);
            if(!group) return finish(group.code(),method,route,&ctx);
            if(group.value().kind!=ResourceKind::SecurityGroup || group.value().desired==DesiredState::Absent)
                return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            const auto access=iam.can(ctx,"nimbus:resource:read",groupId,"SecurityGroup",group.value().tags);
            policy=access.policyId;
            if(!access.allowed) return finish(ErrorCode::Forbidden,method,route,&ctx);
        }
        for(const auto* list:{&spec.affinity,&spec.antiAffinity}) {
            for(const auto& id:*list) {
                const auto row=engine->getResource(ctx,id);
                if(!row) return finish(row.code(),method,route,&ctx);
                const auto access=iam.can(ctx,"nimbus:resource:read",id,toString(row.value().kind),row.value().tags);
                policy=access.policyId;
                if(!access.allowed) return finish(ErrorCode::Forbidden,method,route,&ctx);
            }
        }
        if(preview) {
            PlacementRequest request;
            request.tenant=ctx.tenant; request.required=spec.requested;
            request.preferredZone=spec.availabilityZone;
            request.affinity=spec.affinity; request.antiAffinity=spec.antiAffinity;
            request.priority=spec.priority; request.at=engine->clock().now();
            const auto result=engine->previewPlacement(ctx,request);
            if(!result) return finish(result.code(),method,route,&ctx);
            Json::Array rejections;
            for(const auto& rejection:result.value().rejections)
                rejections.emplace_back(Json::Object{{"host",bytes(rejection.host.toString())},{"reason",bytes(rejection.reason)}});
            return finish(ErrorCode::Ok,method,route,&ctx,Json::Object{
                {"placed",result.value().placed},{"host",result.value().host?Json(bytes(result.value().host->toString())):Json(nullptr)},
                {"explanation",bytes(result.value().explanation)},{"rejections",rejections}});
        }
        return command(e,p,ctx,method,route,[&](const std::string& keyValue) {
            const auto result=engine->createResource(ctx,spec,keyValue);
            return result?reply(ErrorCode::Ok,Json::Object{{"id",bytes(result.value().toString())}},201):reply(result.code());
        });
    }
    Json command(const Json::Object& e,const Json::Object& p,const AuthContext& ctx,
                 const QByteArray& method,const QByteArray& route,
                 const std::function<Json(const std::string&)>& effect,bool oneUse=false) {
        const auto key=number(e,"idempotencyKey");
        if(key==0 || !p.count("idempotencyKey") || !p.at("idempotencyKey").integer() ||
           number(p,"idempotencyKey")!=key) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
        if(!audit) return reply(ErrorCode::Unavailable);
        Json::Object business=p; business.erase("sessionToken"); business.erase("plaintext");
        business.emplace("method",method); business.emplace("path",text(e,"path"));
        business.emplace("actor",bytes(ctx.actor.toString())); // same-tenant actor cannot recover another's response
        const auto fingerprint=QCryptographicHash::hash(canonical(business),QCryptographicHash::Sha256);
        const auto tenant=bytes(ctx.tenant.toString()), idem=QByteArray::number(qlonglong(key));
        QSqlQuery q(db);
        q.prepare("SELECT fingerprint,state,response FROM api_commands WHERE tenant=? AND key=?");
        q.addBindValue(tenant); q.addBindValue(idem);
        if(!q.exec()) return finish(ErrorCode::StorageFailure,method,route,&ctx);
        if(q.next()) {
            if(q.value(0).toByteArray()!=fingerprint) return finish(ErrorCode::Conflict,method,route,&ctx);
            const auto state=q.value(1).toInt();
            if(oneUse && state==1) return finish(ErrorCode::Conflict,method,route,&ctx);
            if(state!=1 && state!=2) return finish(ErrorCode::Unavailable,method,route,&ctx);
            Json saved;
            if(!parse(q.value(2).toByteArray(),saved)) return finish(ErrorCode::Unavailable,method,route,&ctx);
            if(!saved.object()) return finish(ErrorCode::Unavailable,method,route,&ctx);
            const auto resultCode=number(*saved.object(),"code",-1);
            if(resultCode<0 || resultCode>16) return finish(ErrorCode::Unavailable,method,route,&ctx);
            if(!record(method,route,ErrorCode(resultCode),&ctx)) return reply(ErrorCode::Unavailable);
            if(state==2) {
                QSqlQuery delivery(db);
                delivery.prepare("SELECT payload FROM api_audit_delivery WHERE tenant=? AND key=?");
                delivery.addBindValue(tenant); delivery.addBindValue(idem);
                AuditEvent original;
                if(!delivery.exec() || !delivery.next() ||
                   !readEvent(delivery.value(0).toByteArray(),original) ||
                   original.tenant!=ctx.tenant || original.actor!=ctx.actor ||
                   original.requestHash!=text(*saved.object(),"requestId").toStdString() ||
                   original.method!=method.toStdString() || original.path!=route.toStdString() ||
                   original.result!=ErrorCode(resultCode) || !deliver(original))
                    return reply(ErrorCode::Unavailable);
            }
            if(state==2 && !exec("UPDATE api_commands SET state=1 WHERE tenant=? AND key=? AND state=2",{tenant,idem}))
                return reply(ErrorCode::Unavailable);
            return saved;
        }
        const auto rows=count("api_commands");
        if(rows<0 || rows>=limits.maxIdempotency) return finish(ErrorCode::Unavailable,method,route,&ctx);
        // Durable pending claim precedes audit intent and effect. Never automatically retried.
        if(!exec("INSERT INTO api_commands VALUES(?,?,?,0,NULL)",{tenant,idem,fingerprint}))
            return finish(ErrorCode::Unavailable,method,route,&ctx);
        if(!record(method,route,ErrorCode::Ok,&ctx)) return reply(ErrorCode::Unavailable);
        const auto out=effect((tenant+':'+idem).toStdString());
        const auto resultCode=ErrorCode(number(*out.object(),"code",int(ErrorCode::Unavailable)));
        // Persist credential-free outcome before delivery. Crash before this write
        // remains state0 (uncertain); state2 can redeliver audit, never rerun effect.
        const auto completion=eventFor(method,route,resultCode,&ctx);
        if(!db.transaction()) return reply(ErrorCode::Unavailable);
        if(!exec("INSERT INTO api_audit_delivery VALUES(?,?,?)",
                 {tenant,idem,canonical(auditBody(completion))}) ||
           !exec("UPDATE api_commands SET state=2,response=? WHERE tenant=? AND key=? AND state=0",
                 {canonical(out),tenant,idem}) || !db.commit()) {
            db.rollback(); return reply(ErrorCode::Unavailable);
        }
        if(!deliver(completion)) return reply(ErrorCode::Unavailable);
        if(!exec("UPDATE api_commands SET state=1 WHERE tenant=? AND key=? AND state=2",
                 {tenant,idem})) return reply(ErrorCode::Unavailable);
        return out;
    }
    void accept() {
        while(listener.hasPendingConnections()) {
            auto* socket=listener.nextPendingConnection(); // Qt parent-owned by listener.
            origin={socket->peerAddress().toString().toStdString(),socket->peerPort()};
            beginCall();
            // One possible network origin (loopback), wall-time pre-auth accept bucket.
            if(connections>=limits.maxConnections ||
               !consume(originConnections,acceptClock.elapsed(),64,16)) {
                record("INVALID","/connection-limit",ErrorCode::RateLimited);
                socket->abort(); socket->deleteLater(); continue;
            }
            ++connections;
            socket->setReadBufferSize(MaxFrame+4);
            struct State { QByteArray buffer; unsigned requests=0; std::uint64_t bytes=0; };
            auto state=std::make_shared<State>();
            auto* timer=new QTimer(socket); // Qt parent ownership.
            timer->setSingleShot(true); timer->start(limits.timeoutMs);
            QObject::connect(timer,&QTimer::timeout,&owner,[this,socket] {
                origin={socket->peerAddress().toString().toStdString(),socket->peerPort()};
                beginCall();
                record("INVALID","/timeout",ErrorCode::InvalidArgument); socket->abort();
            });
            QObject::connect(socket,&QTcpSocket::disconnected,&owner,[this,socket] {
                --connections; socket->deleteLater();
            });
            QObject::connect(socket,&QTcpSocket::readyRead,&owner,[this,socket,state,timer] {
              origin={socket->peerAddress().toString().toStdString(),socket->peerPort()};
              beginCall();
              for(;;) {
                state->buffer+=socket->read(MaxFrame+4-state->buffer.size());
                while(state->buffer.size()>=4) {
                    const auto size=length(state->buffer);
                    if(size==0 || size>MaxFrame) {
                        record("INVALID","/frame",ErrorCode::InvalidArgument); socket->abort(); return;
                    }
                    if(state->buffer.size()<qsizetype(size+4)) {
                        if(socket->bytesAvailable()>0) break;
                        return;
                    }
                    if(++state->requests>limits.requestsPerConnection ||
                       (state->bytes+=size)>8*MaxFrame) {
                        record("INVALID","/connection-limit",ErrorCode::RateLimited); socket->abort(); return;
                    }
                    const auto input=state->buffer.mid(4,size); state->buffer.remove(0,size+4);
                    Json output;
                    try { output=handle(input); }
                    catch(...) { output=finish(ErrorCode::Unavailable,"INVALID","/exception"); }
                    const auto wire=frame(canonical(output));
                    if(wire.size()>MaxFrame || socket->bytesToWrite()+wire.size()>MaxFrame) {
                        record("INVALID","/write-limit",ErrorCode::Unavailable); socket->abort(); return;
                    }
                    if(socket->write(wire)!=wire.size()) { socket->abort(); return; }
                    timer->start(limits.timeoutMs);
                }
                if(socket->bytesAvailable()==0) return;
              }
            });
        }
    }
};
Server::Server(core::iam::IamService& iam,ISimClock& clock,ICloudEngine* engine,IAuditLog* audit,
               QString path,std::map<QByteArray,Credential> credentials,Limits limits,QObject* parent)
    :QObject(parent),d(std::make_unique<Impl>(*this,iam,clock,engine,audit,path,std::move(credentials),limits)) {}
Server::~Server()=default;
bool Server::setApplicationServices(ApplicationServices services) {
    if(d->listener.isListening()) return false;
    d->services=services;
    return true;
}
bool Server::listen(quint16 p) { return d->valid && d->listener.listen(QHostAddress::LocalHost,p); }
quint16 Server::port() const { return d->listener.serverPort(); }
bool Server::ready() const noexcept { return d->valid; }

TcpApiClient::TcpApiClient(quint16 port,QByteArray secret,int timeoutMs)
    :port_(port),secret_(std::move(secret)),timeout_(std::clamp(timeoutMs,1,30000)) {}
Result<ApiResponse> TcpApiClient::call(const ApiRequest& request) {
    connected_=false;
    struct ResetConnection {
        bool& connected;
        ~ResetConnection() { connected=false; }
    } reset{connected_};
    Json params;
    if(!parse(bytes(request.body),params) || !params.object() || secret_.size()<32)
        return Error{ErrorCode::InvalidArgument,""};
    const auto nonce=request.nonce.empty()?randomNonce():bytes(request.nonce);
    if(nonce.isEmpty()) return Error{ErrorCode::Unavailable,""};
    Json::Object e{{"method",bytes(request.method)},{"path",bytes(request.path)},{"params",params},
                   {"keyId",bytes(request.keyId)},{"timestamp",request.timestamp},{"nonce",nonce},
                   {"idempotencyKey",std::int64_t(request.idempotencyKey)}};
    e.emplace("signatureHex",hmac(secret_,signedBytes(e)));
    const auto wire=frame(canonical(e));
    if(wire.size()>MaxFrame+4) return Error{ErrorCode::InvalidArgument,""};
    QElapsedTimer elapsed; elapsed.start();
    auto left=[&] { return std::max(0,timeout_-int(elapsed.elapsed())); };
    QTcpSocket socket; socket.connectToHost(QHostAddress::LocalHost,port_);
    if(!socket.waitForConnected(left())) return Error{ErrorCode::Unavailable,""};
    connected_=true;
    if(socket.write(wire)!=wire.size()) return Error{ErrorCode::Unavailable,""};
    while(socket.bytesToWrite()>0) {
        if(left()==0 || !socket.waitForBytesWritten(left())) return Error{ErrorCode::Unavailable,""};
    }
    QByteArray input; socket.setReadBufferSize(MaxFrame+4);
    for(;;) {
        input+=socket.read(MaxFrame+4-input.size());
        if(input.size()>=4) {
            const auto size=length(input);
            if(size==0 || size>MaxFrame) return Error{ErrorCode::InvalidArgument,""};
            if(input.size()>=qsizetype(size+4)) {
                Json out;
                if(!parseResponse(input.mid(4,size),out) || !out.object()) return Error{ErrorCode::InvalidArgument,""};
                const auto& o=*out.object();
                const auto b=o.find("body");
                if(!keys(o,{"status","code","body","requestId"}) || o.size()!=4 || b==o.end() ||
                   number(o,"status")<100 || number(o,"status")>599 || number(o,"code",-1)<0 ||
                   number(o,"code")>16) return Error{ErrorCode::InvalidArgument,""};
                ApiResponse r; r.status=std::uint16_t(number(o,"status")); r.code=ErrorCode(number(o,"code"));
                r.body=canonical(b->second).toStdString(); r.requestId=text(o,"requestId").toStdString();
                return r;
            }
        }
        if(left()==0 || !socket.waitForReadyRead(left())) return Error{ErrorCode::Unavailable,""};
    }
}
}
