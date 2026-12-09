#include "nimbus/api/Server.hpp"
#include <QTcpSocket>
#include <QTimer>
#include <QSqlQuery>
#include <QVariant>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <limits>
#include <algorithm>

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
    return Json::Object{{"id",bytes(s.id.toString())},{"name",bytes(s.name)},
                        {"kind",toString(s.kind)},{"desired",int(s.desired)},{"observed",int(s.observed)}};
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
    Tick watermark=0;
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
            "CREATE TABLE IF NOT EXISTS api_commands(tenant TEXT NOT NULL,key TEXT NOT NULL,fingerprint BLOB NOT NULL,state INTEGER NOT NULL,response BLOB,PRIMARY KEY(tenant,key))"})
            if(!exec(sql)) return;
        QSqlQuery q(db);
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
    qlonglong count(const QString& table) {
        QSqlQuery q(db);
        if(!q.exec("SELECT count(*) FROM "+table) || !q.next()) return -1;
        return q.value(0).toLongLong();
    }
    bool record(const QByteArray& method,const QByteArray& path,ErrorCode code,
                const AuthContext* ctx=nullptr) {
        if(!audit) return false;
        AuditEvent event; event.at=clock.now(); event.method=method.toStdString();
        // Path is a fixed route label, never untrusted ID/token material.
        event.path=path.toStdString(); event.result=code; event.origin={"127.0.0.1",0};
        if(ctx) { event.tenant=ctx->tenant; event.actor=ctx->actor; }
        // Hash only sanitized route/method, not credentials, params or their hashes.
        event.requestHash=QCryptographicHash::hash(method+'\n'+path,QCryptographicHash::Sha256).toHex().toStdString();
        try { return bool(audit->append(event)); } catch(...) { return false; }
    }
    Json finish(ErrorCode code,const QByteArray& method,const QByteArray& route,
                const AuthContext* ctx=nullptr,Json body={},int success=200) {
        if(!record(method,route,code,ctx)) return response(ErrorCode::Unavailable);
        return response(code,std::move(body),success);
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
                path=="/sessions/revoke"||path.startsWith("/sessions/")?"/sessions/revoke":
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
            if(!record(method,route,ErrorCode::Ok,&account)) return response(ErrorCode::Unavailable);
            const auto s=SessionIssuer::issue(iam,credential->second.actor,duration);
            return s?finish(ErrorCode::Ok,method,route,&account,sessionBody(s.value()),201):
                     finish(s.code(),method,route,&account);
        }
        const auto context=iam.contextForToken(text(p,"sessionToken").toStdString(),{"127.0.0.1",0});
        if(!context || context.value().actor!=credential->second.actor)
            return finish(ErrorCode::Unauthenticated,method,route,&account);
        const auto& ctx=context.value();
        if(method=="POST" && path=="/roles/assume") {
            if(!keys(p,{"sessionToken","roleId","durationMs"})) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            if(p.count("durationMs") && !p.at("durationMs").integer())
                return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            const auto id=RoleId::fromString(text(p,"roleId").toStdString());
            const auto duration=number(p,"durationMs",60000);
            if(!id.isValid() || duration<1 || duration>3600000) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            if(!record(method,route,ErrorCode::Ok,&ctx)) return response(ErrorCode::Unavailable);
            const auto s=iam.assumeRole(ctx,id,duration);
            return s?finish(ErrorCode::Ok,method,route,&ctx,sessionBody(s.value()),201):finish(s.code(),method,route,&ctx);
        }
        if((method=="POST" && path=="/sessions/revoke") || (method=="DELETE" && path.startsWith("/sessions/"))) {
            if(!keys(p,{"sessionToken","sessionId"})) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            const auto id=SessionId::fromString((method=="DELETE"?path.mid(10):text(p,"sessionId")).toStdString());
            if(!id.isValid()) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
            if(!record(method,route,ErrorCode::Ok,&ctx)) return response(ErrorCode::Unavailable);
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
                if(item.tenant==ctx.tenant && iam.can(ctx,"nimbus:resource:read",item.id,toString(item.kind),item.tags).allowed)
                    a.push_back(resourceBody(item));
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
            if(!iam.can(ctx,"nimbus:resource:read",id,toString(r.value().kind),r.value().tags).allowed)
                return finish(ErrorCode::Forbidden,method,route,&ctx);
            return finish(ErrorCode::Ok,method,route,&ctx,resourceBody(r.value()));
        }
        if(method=="POST" && path=="/resources") return create(e,p,ctx,method,route);
        return finish(ErrorCode::InvalidArgument,method,route,&ctx);
    }
    Json create(const Json::Object& e,const Json::Object& p,const AuthContext& ctx,
                const QByteArray& method,const QByteArray& route) {
        if(!keys(p,{"sessionToken","idempotencyKey","kind","name","image","flavor","zone","cpuMilli","ramMiB","storageMiB"}))
            return finish(ErrorCode::InvalidArgument,method,route,&ctx);
        for(const char* k:{"kind","name","image","flavor","zone"})
            if(p.count(k) && !p.at(k).string()) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
        const auto key=number(e,"idempotencyKey");
        if(key==0 || number(p,"idempotencyKey")!=key) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
        ResourceSpec spec;
        const auto kind=text(p,"kind");
        if(kind=="VirtualMachine") spec.kind=ResourceKind::VirtualMachine;
        else if(kind=="Container") spec.kind=ResourceKind::Container;
        else if(kind=="Volume") spec.kind=ResourceKind::Volume;
        else return finish(ErrorCode::InvalidArgument,method,route,&ctx);
        spec.name=text(p,"name").toStdString(); spec.image=text(p,"image").toStdString();
        spec.templateName=text(p,"flavor").toStdString(); spec.availabilityZone=text(p,"zone").toStdString();
        spec.requested={number(p,"cpuMilli",-1),number(p,"ramMiB",-1),number(p,"storageMiB",-1)};
        if(spec.name.empty() || spec.name.size()>128 || spec.image.size()>128 || spec.templateName.size()>128 ||
           spec.availabilityZone.size()>128 || spec.requested.isNegative() ||
           spec.requested.cpuMilli>1000000000 || spec.requested.ramMiB>1000000000 ||
           spec.requested.storageMiB>1000000000) return finish(ErrorCode::InvalidArgument,method,route,&ctx);
        spec.desired=DesiredState::Present;
        if(!iam.can(ctx,"nimbus:resource:create",ResourceId(ctx.tenant.raw()),toString(spec.kind),{},spec.requested).allowed)
            return finish(ErrorCode::Forbidden,method,route,&ctx);
        if(!engine || !audit) return finish(ErrorCode::Unavailable,method,route,&ctx);
        Json::Object business=p; business.erase("sessionToken");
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
            if(state!=1 && state!=2) return finish(ErrorCode::Unavailable,method,route,&ctx);
            Json saved;
            if(!parse(q.value(2).toByteArray(),saved)) return finish(ErrorCode::Unavailable,method,route,&ctx);
            if(!saved.object()) return finish(ErrorCode::Unavailable,method,route,&ctx);
            const auto resultCode=number(*saved.object(),"code",-1);
            if(resultCode<0 || resultCode>16) return finish(ErrorCode::Unavailable,method,route,&ctx);
            if(!record(method,route,ErrorCode(resultCode),&ctx)) return response(ErrorCode::Unavailable);
            if(state==2 && !exec("UPDATE api_commands SET state=1 WHERE tenant=? AND key=? AND state=2",{tenant,idem}))
                return response(ErrorCode::Unavailable);
            return saved;
        }
        const auto rows=count("api_commands");
        if(rows<0 || rows>=limits.maxIdempotency) return finish(ErrorCode::Unavailable,method,route,&ctx);
        // Durable pending claim precedes audit intent and effect. Never automatically retried.
        if(!exec("INSERT INTO api_commands VALUES(?,?,?,0,NULL)",{tenant,idem,fingerprint}))
            return finish(ErrorCode::Unavailable,method,route,&ctx);
        if(!record(method,route,ErrorCode::Ok,&ctx)) return response(ErrorCode::Unavailable);
        const auto result=engine->createResource(ctx,spec,(tenant+':'+idem).toStdString());
        const auto out=result?response(ErrorCode::Ok,Json::Object{{"id",bytes(result.value().toString())}},201):
                              response(result.code());
        // Persist credential-free outcome before delivery. Crash before this write
        // remains state0 (uncertain); state2 can redeliver audit, never rerun effect.
        if(!exec("UPDATE api_commands SET state=2,response=? WHERE tenant=? AND key=? AND state=0",
                 {canonical(out),tenant,idem})) return response(ErrorCode::Unavailable);
        if(!record(method,route,result.code(),&ctx)) return response(ErrorCode::Unavailable);
        if(!exec("UPDATE api_commands SET state=1 WHERE tenant=? AND key=? AND state=2",
                 {tenant,idem})) return response(ErrorCode::Unavailable);
        return out;
    }
    void accept() {
        while(listener.hasPendingConnections()) {
            auto* socket=listener.nextPendingConnection(); // Qt parent-owned by listener.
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
                record("INVALID","/timeout",ErrorCode::InvalidArgument); socket->abort();
            });
            QObject::connect(socket,&QTcpSocket::disconnected,&owner,[this,socket] {
                --connections; socket->deleteLater();
            });
            QObject::connect(socket,&QTcpSocket::readyRead,&owner,[this,socket,state,timer] {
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
                if(!parse(input.mid(4,size),out) || !out.object()) return Error{ErrorCode::InvalidArgument,""};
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
