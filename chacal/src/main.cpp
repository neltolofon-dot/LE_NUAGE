#include <QCoreApplication>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>

#include <algorithm>

#include "nimbus/chacal/Scenarios.hpp"

namespace {
bool readProfile(const QString& path, QByteArray& keyId, QByteArray& secretHex) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 4096) return false;
    const auto doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isObject()) return false;
    const auto object = doc.object();
    if (!object.contains(QStringLiteral("keyId")) ||
        !object.contains(QStringLiteral("secretHex"))) {
        return false;
    }
    keyId = object.value(QStringLiteral("keyId")).toString().toUtf8();
    secretHex = object.value(QStringLiteral("secretHex")).toString().toLatin1();
    return !keyId.isEmpty() && secretHex.size() == 64;
}
}  // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QTextStream out(stdout);
    QTextStream err(stderr);
    const auto args = app.arguments();
    if (args.size() == 2 && args.at(1) == QStringLiteral("--list")) {
        for (const auto& name : nimbus::chacal::availableScenarios()) {
            out << QString::fromStdString(name) << '\n';
        }
        return 0;
    }

    nimbus::chacal::Config config;
    QByteArray configuredKey;
    QByteArray configuredSecret;
    std::vector<std::string> scenarios{"all"};
    bool ok = true;
    for (int i = 1; i < args.size(); ++i) {
        const auto arg = args.at(i);
        if (arg == QStringLiteral("--port") && i + 1 < args.size()) {
            bool valid = false;
            const auto value = args.at(++i).toUShort(&valid);
            if (!valid || value == 0) ok = false;
            else config.port = value;
        } else if (arg == QStringLiteral("--profile") && i + 1 < args.size()) {
            if (!readProfile(args.at(++i), configuredKey, configuredSecret)) ok = false;
        } else if (arg == QStringLiteral("--key-id") && i + 1 < args.size()) {
            configuredKey = args.at(++i).toUtf8();
        } else if (arg == QStringLiteral("--seed") && i + 1 < args.size()) {
            bool valid = false;
            config.seed = args.at(++i).toULongLong(&valid);
            if (!valid) ok = false;
        } else if (arg == QStringLiteral("--scenario") && i + 1 < args.size()) {
            scenarios = {args.at(++i).toStdString()};
        } else {
            ok = false;
        }
    }
    if (configuredSecret.isEmpty()) {
        configuredSecret = qgetenv("NIMBUS_CHACAL_SECRET_HEX");
    }
    if (configuredKey.isEmpty()) configuredKey = qgetenv("NIMBUS_CHACAL_KEY_ID");
    config.keyId = configuredKey;
    config.secretHex = configuredSecret;
    configuredSecret.fill('\0');
    if (!ok || config.keyId.isEmpty() || config.secretHex.size() != 64) {
        err << "Usage: chacal [--profile /private/key.json] [--key-id ID] "
               "[--port 4545] [--seed N] [--scenario auth|isolation|rate|malformed|all]\n"
               "Le secret peut aussi venir de NIMBUS_CHACAL_SECRET_HEX (32 octets en hexadécimal).\n";
        return 2;
    }

    const auto attempts = nimbus::chacal::run(config, scenarios);
    out << QString::fromUtf8(nimbus::chacal::reportJson(attempts)) << '\n';
    int unexpected = 0;
    for (const auto& attempt : attempts) {
        if (!attempt.expected && (attempt.status >= 200 && attempt.status < 300)) ++unexpected;
    }
    if (unexpected > 0) {
        err << "Chacal: " << unexpected << " requête(s) hostile(s) acceptée(s).\n";
        return 1;
    }
    return 0;
}
