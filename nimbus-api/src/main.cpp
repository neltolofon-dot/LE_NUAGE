#include "nimbus/api/Server.hpp"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTextStream>
#include <QTimer>

// Standalone host deliberately has neither a fake cloud engine nor a fake audit.
// Embed Server with real ICloudEngine/IAuditLog adapters to enable business effects.
int main(int argc,char** argv) {
    QCoreApplication app(argc,argv);
    QTextStream err(stderr);
    const QString state=qEnvironmentVariable("NIMBUS_STATE_DIR");
    const QString config=qEnvironmentVariable("NIMBUS_KEY_FILE");
    if(state.isEmpty() || config.isEmpty()) {
        err<<"Required: NIMBUS_STATE_DIR (private existing directory), NIMBUS_KEY_FILE (0600 JSON: keyId, actor, secretHex). "
              "Provision a 32-byte CSPRNG signing key externally. No production engine/audit adapter is bundled; mutations fail closed.\n";
        return 2;
    }
    const QFileInfo dir(state), info(config);
    const auto forbidden=QFile::ReadGroup|QFile::WriteGroup|QFile::ExeGroup|
                         QFile::ReadOther|QFile::WriteOther|QFile::ExeOther;
    if(!dir.isDir() || dir.isSymLink() || (dir.permissions()&forbidden) ||
       !info.isFile() || info.isSymLink() || (info.permissions()&forbidden) ||
       !(info.permissions()&QFile::ReadOwner) || !(info.permissions()&QFile::WriteOwner)) {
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
        nimbus::api::Server server(iam,clock,nullptr,nullptr,QDir(state).filePath("api.sqlite"),
                                  {{key,{actor,secret}}});
        bool ok=false;
        const auto configuredPort=qEnvironmentVariable("NIMBUS_PORT","4545").toUShort(&ok);
        if(!ok || !server.listen(configuredPort)) { err<<"API startup refused.\n"; return 2; }
        err<<"Loopback API listening on "<<server.port()
           <<"; real backend/audit not configured, mutations including login return unavailable.\n";
        err.flush();
        return app.exec();
    } catch(...) { err<<"API initialization unavailable.\n"; return 2; }
}
