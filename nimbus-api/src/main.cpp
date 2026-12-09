#include "nimbus/api/Server.hpp"
#include "nimbus/core/audit/AuditLog.hpp"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTextStream>
#include <QTimer>

#ifdef Q_OS_WIN
namespace {
// Qt exposes only the read-only attribute on Windows, never the NTFS ACL, so POSIX
// owner id and 0600 mode bits cannot be compared. The private state-directory ACL
// provisioned by the operator is the trust boundary on this platform.
bool privateEntry(const QFileInfo& info, bool directory) {
    return directory ? (info.isDir() && !info.isSymLink())
                     : (info.isFile() && !info.isSymLink() && info.size() <= 4096);
}
bool privateAuditKey(const QFileInfo& audit, const QFileInfo& credential) {
    Q_UNUSED(credential);
    return audit.isFile() && !audit.isSymLink() && audit.size() <= 64;
}
}  // namespace
#else
#include <unistd.h>
namespace {
const auto forbidden = QFile::ReadGroup | QFile::WriteGroup | QFile::ExeGroup |
                       QFile::ReadOther | QFile::WriteOther | QFile::ExeOther;
bool privateEntry(const QFileInfo& info, bool directory) {
    return (directory ? info.isDir() : info.isFile()) && !info.isSymLink() &&
           info.ownerId() == getuid() && !(info.permissions() & forbidden) &&
           (directory || ((info.permissions() & QFile::ReadOwner) &&
                          (info.permissions() & QFile::WriteOwner)));
}
bool privateAuditKey(const QFileInfo& audit, const QFileInfo& credential) {
    return audit.isFile() && !audit.isSymLink() &&
           audit.ownerId() == credential.ownerId() &&
           !(audit.permissions() & forbidden) &&
           (audit.permissions() & QFile::ReadOwner) &&
           (audit.permissions() & QFile::WriteOwner) &&
           !(audit.permissions() & QFile::ExeOwner);
}
}  // namespace
#endif

// Standalone host deliberately has neither a fake cloud engine nor a fake audit.
// Embed Server with real ICloudEngine/IAuditLog adapters to enable business effects.
int main(int argc,char** argv) {
    QCoreApplication app(argc,argv);
    QTextStream err(stderr);
    const QString state=qEnvironmentVariable("NIMBUS_STATE_DIR");
    const QString config=qEnvironmentVariable("NIMBUS_KEY_FILE");
    const QString auditConfig=qEnvironmentVariable("NIMBUS_AUDIT_KEY_FILE");
    if(state.isEmpty() || config.isEmpty() || auditConfig.isEmpty()) {
        err<<"Required: NIMBUS_STATE_DIR (private existing directory), NIMBUS_KEY_FILE (0600 JSON: keyId, actor, secretHex). "
              "Also required: NIMBUS_AUDIT_KEY_FILE (0600, independent externally provisioned 32-byte raw or 64 hex key).\n";
        return 2;
    }
    const QFileInfo dir(state), info(config);
    if(!privateEntry(dir,true) || !privateEntry(info,false)) {
        err<<"State directory and credential file require private owner-only permissions.\n"; return 2;
    }
    QFile file(config);
    if(!file.open(QIODevice::ReadOnly) || file.size()>4096) { err<<"Credential configuration unavailable.\n"; return 2; }
    nimbus::api::Json json;
    if(!nimbus::api::parse(file.readAll(),json) || !json.object()) { err<<"Invalid credential configuration.\n"; return 2; }
    const auto& obj=*json.object();
    auto field=[&](const char* key) {
        const auto it=obj.find(key);
        return it!=obj.end() && it->second.string()?*it->second.string():QByteArray();
    };
    const auto secretHex=field("secretHex"), key=field("keyId");
    const auto secret=QByteArray::fromHex(secretHex);
    if(obj.size()!=3 || key.isEmpty() || key.size()>128 || secret.size()!=32 || secret.toHex()!=secretHex) {
        err<<"Invalid credential configuration.\n"; return 2;
    }
    const QFileInfo auditInfo(auditConfig);
    if(!privateAuditKey(auditInfo,info)) {
        err<<"Audit key requires an independent private 0600 regular file.\n"; return 2;
    }
    QFile auditFile(auditConfig);
    if(!auditFile.open(QIODevice::ReadOnly) || auditFile.size()>64) {
        err<<"Audit key unavailable.\n"; return 2;
    }
    auto auditKey=auditFile.readAll();
    if(auditKey.size()==64) {
        const auto decoded=QByteArray::fromHex(auditKey);
        if(decoded.size()!=32 || decoded.toHex()!=auditKey.toLower()) {
            err<<"Invalid audit key.\n"; return 2;
        }
        auditKey=decoded;
    }
    if(auditKey.size()!=32 || auditKey==secret ||
       auditInfo.canonicalFilePath()==info.canonicalFilePath()) {
        err<<"Invalid or reused audit key.\n"; return 2;
    }
    nimbus::contracts::ManualSimClock clock(QDateTime::currentMSecsSinceEpoch());
    try {
        nimbus::core::iam::IamService iam(QDir(state).filePath("iam.sqlite"),clock);
        auto actor=nimbus::contracts::UserId::fromString(field("actor").toStdString());
        // Explicit local setup, never an API route, prints only a public user ID.
        if(qEnvironmentVariable("NIMBUS_BOOTSTRAP")=="1") {
            const auto tenant=iam.bootstrapTenant("local");
            if(!tenant) { err<<"Local bootstrap refused.\n"; return 2; }
            const auto user=iam.bootstrapUser(tenant.value(),"operator","externally-provisioned");
            if(!user) { err<<"Local bootstrap refused.\n"; return 2; }
            // Explicit local provisioning only: the preview operator may read
            // its tenant's audit, not create cloud resources or grant policies.
            using Json=nimbus::api::Json;
            const auto userText=QByteArray::fromStdString(user.value().toString());
            const auto tenantText=QByteArray::fromStdString(tenant.value().toString());
            const Json policy=Json::Object{
                {"version","2026-10-01"},{"name","local-audit-reader"},
                {"attachedUsers",Json::Array{userText}},{"attachedRoles",Json::Array{}},
                {"statements",Json::Array{Json::Object{
                    {"sid","tenant-audit-only"},{"effect","Allow"},
                    {"actions",Json::Array{"nimbus:audit:read"}},
                    {"resources",Json::Array{QByteArray("nimbus:tenant/")+tenantText+"/*"}},
                    {"conditions",Json::Array{}}}}}};
            if(!iam.bootstrapPolicy(tenant.value(),nimbus::api::canonical(policy))) {
                err<<"Local audit permission provisioning refused.\n"; return 2;
            }
            err<<"Public actor ID (place in credential file, unset NIMBUS_BOOTSTRAP): "
               <<QString::fromStdString(user.value().toString())<<"\n";
            return 0;
        }
        if(!actor.isValid() || !iam.store().userById(actor)) { err<<"Unknown configured actor; local provisioning required.\n"; return 2; }
        iam.sealBootstrap();
        QTimer timer;
        QObject::connect(&timer,&QTimer::timeout,&app,[&] {
            const auto now=QDateTime::currentMSecsSinceEpoch();
            if(now>=clock.now()) clock.set(now); // no simulated rewind introduced by wall correction
        });
        timer.start(10);
        nimbus::core::audit::AuditLog audit(QDir(state).filePath("audit.sqlite"),auditKey,clock);
        const auto verified=audit.verifyChain();
        if(!audit.ready() || !verified || verified.value()!=0) {
            err<<"Audit journal verification failed.\n"; return 2;
        }
        nimbus::api::Server server(iam,clock,nullptr,&audit,QDir(state).filePath("api.sqlite"),
                                  {{key,{actor,secret}}});
        bool ok=false;
        const auto configuredPort=qEnvironmentVariable("NIMBUS_PORT","4545").toUShort(&ok);
        if(!ok || !server.listen(configuredPort)) { err<<"API startup refused.\n"; return 2; }
        err<<"Loopback API listening on "<<server.port()
           <<"; real audit enabled, cloud engine unavailable.\n";
        err.flush();
        return app.exec();
    } catch(...) { err<<"API initialization unavailable.\n"; return 2; }
}
