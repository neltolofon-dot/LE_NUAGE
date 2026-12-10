#include "nimbus/api/Server.hpp"
#include "nimbus/core/audit/AuditLog.hpp"
#include "nimbus/api/RealCloudEngine.hpp"
#include "nimbus/core/billing/Metering.hpp"
#include "nimbus/core/privileges/PrivilegeAnalyzer.hpp"
#include "nimbus/core/secretvault/SecretVault.hpp"
#include <QGuiApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTextStream>
#include <QTimer>
#ifndef Q_OS_WIN
#include <unistd.h>
#else
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <algorithm>

#ifdef Q_OS_WIN
namespace {
bool privateWindowsEntry(const QFileInfo& info, bool directory) {
    const auto attrs = GetFileAttributesW(reinterpret_cast<LPCWSTR>(info.absoluteFilePath().utf16()));
    return attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_REPARSE_POINT) &&
           (directory ? info.isDir() : info.isFile());
}
}
#endif

// All services are real, local, thread-confined implementations.
int main(int argc,char** argv) {
#ifndef Q_OS_WIN
    if(qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM") &&
       qEnvironmentVariableIsEmpty("DISPLAY") && qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY"))
        qputenv("QT_QPA_PLATFORM","offscreen");
#endif
    QGuiApplication app(argc,argv);
    QTextStream err(stderr);
    const QString state=qEnvironmentVariable("NIMBUS_STATE_DIR");
    const QString config=qEnvironmentVariable("NIMBUS_KEY_FILE");
    const QString auditConfig=qEnvironmentVariable("NIMBUS_AUDIT_KEY_FILE");
    const QString vaultConfig=qEnvironmentVariable("NIMBUS_VAULT_KEY_FILE");
    if(state.isEmpty() || config.isEmpty() || auditConfig.isEmpty() || vaultConfig.isEmpty()) {
        err<<"Required: NIMBUS_STATE_DIR (private existing directory), NIMBUS_KEY_FILE (0600 JSON: keyId, actor, secretHex). "
              "Also required: NIMBUS_AUDIT_KEY_FILE and NIMBUS_VAULT_KEY_FILE "
              "(0600, independent externally provisioned 32-byte raw or 64 hex keys).\n";
        return 2;
    }
    const QFileInfo dir(state), info(config);
#ifdef Q_OS_WIN
    // NTFS ACL validation is not implemented: only explicitly confirmed local synthetic demos.
    if(qEnvironmentVariable("NIMBUS_WINDOWS_PRIVATE_PROFILE_CONFIRMED")!="1" ||
       qEnvironmentVariable("NIMBUS_DEMO")!="1" || !privateWindowsEntry(dir,true) ||
       !privateWindowsEntry(info,false)) {
        err<<"Windows demo requires a private NTFS profile confirmed by the operator.\n"; return 2;
    }
#else
    const auto forbidden=QFile::ReadGroup|QFile::WriteGroup|QFile::ExeGroup|
                         QFile::ReadOther|QFile::WriteOther|QFile::ExeOther;
    if(dir.ownerId()!=getuid() || info.ownerId()!=getuid() ||
       !dir.isDir() || dir.isSymLink() || (dir.permissions()&forbidden) ||
       !info.isFile() || info.isSymLink() || (info.permissions()&forbidden) ||
       !(info.permissions()&QFile::ReadOwner) || !(info.permissions()&QFile::WriteOwner)) {
        err<<"State directory and credential file require private owner-only permissions.\n"; return 2;
    }
#endif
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
#ifdef Q_OS_WIN
    if(!privateWindowsEntry(auditInfo,false)) {
        err<<"Audit key must be a regular, non-reparse file.\n"; return 2;
    }
#else
    if(!auditInfo.isFile() || auditInfo.isSymLink() ||
       auditInfo.ownerId()!=info.ownerId() || (auditInfo.permissions()&forbidden) ||
       !(auditInfo.permissions()&QFile::ReadOwner) ||
       !(auditInfo.permissions()&QFile::WriteOwner) ||
       (auditInfo.permissions()&QFile::ExeOwner)) {
        err<<"Audit key requires an independent private 0600 regular file.\n"; return 2;
    }
#endif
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
    const QFileInfo vaultInfo(vaultConfig);
#ifdef Q_OS_WIN
    if(!privateWindowsEntry(vaultInfo,false)) {
        err<<"Vault key must be a regular, non-reparse file.\n"; return 2;
    }
#else
    if(!vaultInfo.isFile() || vaultInfo.isSymLink() || vaultInfo.ownerId()!=getuid() ||
       (vaultInfo.permissions()&forbidden) || !(vaultInfo.permissions()&QFile::ReadOwner) ||
       !(vaultInfo.permissions()&QFile::WriteOwner) || (vaultInfo.permissions()&QFile::ExeOwner)) {
        err<<"Vault key requires an independent private 0600 regular file.\n"; return 2;
    }
#endif
    QFile vaultFile(vaultConfig);
    if(!vaultFile.open(QIODevice::ReadOnly) || vaultFile.size()>64) {
        err<<"Vault key unavailable.\n"; return 2;
    }
    auto vaultKey=vaultFile.readAll();
    if(vaultKey.size()==64) {
        const auto decoded=QByteArray::fromHex(vaultKey);
        if(decoded.size()!=32 || decoded.toHex()!=vaultKey.toLower()) {
            err<<"Invalid vault key.\n"; return 2;
        }
        vaultKey=decoded;
    }
    if(vaultKey.size()!=32 || vaultKey==auditKey || vaultKey==secret ||
       vaultInfo.canonicalFilePath()==info.canonicalFilePath() ||
       vaultInfo.canonicalFilePath()==auditInfo.canonicalFilePath()) {
        err<<"Invalid or reused vault key.\n"; return 2;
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
        const auto configuredUser=iam.store().userById(actor);
        if(!configuredUser) { err<<"Configured actor unavailable.\n"; return 2; }
        const auto tenant=configuredUser.value().tenant;
        // Explicit trusted local opt-in, never a network grant or tenant parameter.
        if(qEnvironmentVariable("NIMBUS_DEMO")=="1") {
            const auto policies=iam.store().policies();
            if(!policies) { err<<"Demo policy lookup failed.\n"; return 2; }
            bool provisioned=false;
            for(const auto& p:policies.value())
                if(p.tenant==tenant && p.name=="local-f12-demo-v1" &&
                   std::find(p.attachedUsers.begin(),p.attachedUsers.end(),actor)!=p.attachedUsers.end())
                    provisioned=true;
            if(!provisioned) {
                using Json=nimbus::api::Json;
                const auto userText=QByteArray::fromStdString(actor.toString());
                const auto tenantText=QByteArray::fromStdString(tenant.toString());
                const Json policy=Json::Object{
                    {"version","2026-10-01"},{"name","local-f12-demo-v1"},
                    {"attachedUsers",Json::Array{userText}},{"attachedRoles",Json::Array{}},
                    {"statements",Json::Array{Json::Object{
                        {"sid","local-demo-operations"},{"effect","Allow"},
                        {"actions",Json::Array{"nimbus:resource:read","nimbus:resource:create",
                            "nimbus:resource:update","nimbus:audit:read","nimbus:iam:analyze",
                            "nimbus:iam:policy:write",
                            "nimbus:iam:policy:read","nimbus:iam:identity:read",
                            "nimbus:iam:identity:write","nimbus:platform:read",
                            "nimbus:billing:read","nimbus:billing:manage",
                            "nimbus:secret:write","nimbus:secret:read",
                            "nimbus:simulation:inject"}},
                        {"resources",Json::Array{QByteArray("nimbus:tenant/")+tenantText+"/*"}},
                        {"conditions",Json::Array{}}}}}};
                if(!iam.bootstrapPolicy(tenant,nimbus::api::canonical(policy))) {
                    err<<"Local demo permissions refused.\n"; return 2;
                }
            }
        }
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
        nimbus::core::billing::Meter meter(QDir(state).filePath("billing.sqlite"),clock);
        nimbus::core::billing::BillingEngine billing(QDir(state).filePath("billing.sqlite"),meter);
        nimbus::contracts::RandomIdGenerator ids;
        nimbus::contracts::ManualSimClock simulationClock(0);
        nimbus::api::RealCloudEngine engine(QDir(state).filePath("engine.sqlite"),
                                           simulationClock,ids,&billing,&meter,&audit);
        nimbus::core::privileges::PrivilegeAnalyzer privileges(iam.store());
        nimbus::core::secrets::SecretStore secrets(QDir(state).filePath("secrets.sqlite"),
                                                 vaultKey,clock,iam);
        secrets.setAuditSink(&audit);
        if(qEnvironmentVariable("NIMBUS_DEMO")=="1") {
            const auto seeded=engine.seedDemoTenant(tenant,"local");
            if(!seeded) { err<<"Persistent demo provisioning failed.\n"; return 2; }
        }
        nimbus::api::Server server(iam,clock,&engine,&audit,QDir(state).filePath("api.sqlite"),
                                  {{key,{actor,secret}}});
        nimbus::api::ApplicationServices services{&secrets,&privileges,&billing,{}};
        if(qEnvironmentVariable("NIMBUS_DEMO")=="1") services.simulationOperator=actor;
        if(!server.setApplicationServices(services)) {
            err<<"Application services configuration failed.\n"; return 2;
        }
        bool ok=false;
        const auto configuredPort=qEnvironmentVariable("NIMBUS_PORT","4545").toUShort(&ok);
        if(!ok || !server.listen(configuredPort)) { err<<"API startup refused.\n"; return 2; }
        err<<"Loopback API listening on "<<server.port()
           <<"; real engine, IAM, audit, vault and billing enabled.\n";
        err.flush();
        return app.exec();
    } catch(...) { err<<"API initialization unavailable.\n"; return 2; }
}
