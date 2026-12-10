#include <QApplication>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <cstdio>
#ifndef Q_OS_WIN
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#else
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "nimbus/console/MainWindow.hpp"
#include "nimbus/console/Theme.hpp"

namespace {
bool readCredentials(const char* path, QByteArray& keyId, QByteArray& secretHex) {
    QByteArray content;
#ifdef Q_OS_WIN
    if (qEnvironmentVariable("NIMBUS_WINDOWS_PRIVATE_PROFILE_CONFIRMED") != "1" ||
        qEnvironmentVariable("NIMBUS_DEMO") != "1") return false;
    const QFileInfo info(QString::fromLocal8Bit(path));
    const auto attrs = GetFileAttributesW(reinterpret_cast<LPCWSTR>(info.absoluteFilePath().utf16()));
    if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_REPARSE_POINT) ||
        !info.isFile() || info.size() <= 0 || info.size() > 4096) return false;
    QFile file(info.absoluteFilePath());
    if (!file.open(QIODevice::ReadOnly)) return false;
    content = file.read(4097);
    if (content.size() != info.size() || content.size() > 4096) {
        content.fill('\0');
        return false;
    }
#else
    const int fd = ::open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return false;
    struct Descriptor {
        int value;
        ~Descriptor() { ::close(value); }
    } descriptor{fd};
    struct stat info {};
    if (::fstat(fd, &info) != 0 || !S_ISREG(info.st_mode) ||
        info.st_uid != ::geteuid() || (info.st_mode & 0777) != 0600 ||
        info.st_size <= 0 || info.st_size > 4096) return false;

    content.reserve(static_cast<qsizetype>(info.st_size));
    char buffer[512];
    for (;;) {
        const auto count = ::read(fd, buffer, sizeof(buffer));
        if (count < 0) return false;
        if (count == 0) break;
        if (content.size() + count > 4096) return false;
        content.append(buffer, static_cast<qsizetype>(count));
    }
    if (content.size() != info.st_size) {
        content.fill('\0');
        return false;
    }
#endif
    QJsonParseError parseError {};
    const auto document = QJsonDocument::fromJson(content, &parseError);
    content.fill('\0');
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) return false;
    const auto object = document.object();
    if (!object.value(QStringLiteral("keyId")).isString() ||
        !object.value(QStringLiteral("actor")).isString() ||
        !object.value(QStringLiteral("secretHex")).isString()) return false;
    keyId = object.value(QStringLiteral("keyId")).toString().toUtf8();
    secretHex = object.value(QStringLiteral("secretHex")).toString().toLatin1();
    static const QRegularExpression hex(QStringLiteral("^(?:[0-9a-fA-F]{2}){32,128}$"));
    if (keyId.isEmpty() || keyId.size() > 128 ||
        !hex.match(QString::fromLatin1(secretHex)).hasMatch()) {
        keyId.fill('\0');
        secretHex.fill('\0');
        keyId.clear();
        secretHex.clear();
        return false;
    }
    return true;
}
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("Nimbus Console"));
    app.setOrganizationName(QStringLiteral("Nimbus"));
    nimbus::console::theme::apply(app);
    QByteArray keyId;
    QByteArray secretHex;
    const auto args = app.arguments();
    if (args.size() == 2 && args.at(1) == QStringLiteral("--help")) {
        std::puts("Usage: nimbus-console [--credentials /private/path/key.json] [--port 4545]");
        return 0;
    }
    QString credentialsPath;
    quint16 port = 4545;
    bool portSpecified = false;
    for (int i = 1; i < args.size(); ++i) {
        if (args.at(i) == QStringLiteral("--credentials") && i + 1 < args.size() && credentialsPath.isEmpty()) {
            credentialsPath = args.at(++i);
        } else if (args.at(i) == QStringLiteral("--port") && i + 1 < args.size() && !portSpecified) {
            bool valid = false;
            const auto parsed = args.at(++i).toUInt(&valid);
            if (!valid || parsed == 0 || parsed > 65535) {
                std::fputs("--port doit être compris entre 1 et 65535.\n", stderr);
                return 2;
            }
            port = static_cast<quint16>(parsed);
            portSpecified = true;
        } else {
            std::fputs("Usage: nimbus-console [--credentials /private/path/key.json] [--port 4545]\n", stderr);
            return 2;
        }
    }
    if (!credentialsPath.isEmpty() &&
        !readCredentials(credentialsPath.toLocal8Bit().constData(), keyId, secretHex)) {
        std::fputs("Impossible de lire le profil privé (fichier attendu : régulier, détenu par vous, mode 0600, JSON valide).\n", stderr);
        return 2;
    }
    nimbus::console::MainWindow window(keyId, secretHex, nullptr, port);
    secretHex.fill('\0');
    window.show();
    return app.exec();
}
