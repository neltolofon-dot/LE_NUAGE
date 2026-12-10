#include "nimbus/console/ApiSession.hpp"

#include <QDateTime>
#include <QJsonDocument>
#include <QMetaObject>
#include <QRandomGenerator>
#include "nimbus/api/Server.hpp"

namespace nimbus::console {
namespace {
QString safeError(nimbus::contracts::ErrorCode code) {
    using nimbus::contracts::ErrorCode;
    switch (code) {
    case ErrorCode::Unauthenticated: return QStringLiteral("Session refusée ou expirée. Reconnectez-vous.");
    case ErrorCode::Forbidden: return QStringLiteral("Action refusée par les règles d’accès.");
    case ErrorCode::RateLimited: return QStringLiteral("Trop de requêtes. Patientez avant de réessayer.");
    case ErrorCode::Unavailable: return QStringLiteral("Service temporairement indisponible.");
    case ErrorCode::InvalidArgument: return QStringLiteral("Les données saisies ne sont pas acceptées.");
    default: return QStringLiteral("La requête n’a pas abouti. Vérifiez le service puis réessayez.");
    }
}
}
ApiSession::ApiSession(quint16 port, QByteArray keyId, QByteArray secret, QByteArray token, QObject* parent)
    : QObject(parent), port_(port), keyId_(std::move(keyId)), secret_(std::move(secret)),
      token_(std::move(token)) {}
ApiSession::~ApiSession() {
    if (thread_) {
        thread_->wait();
        delete thread_;
        thread_ = nullptr;
    }
    secret_.fill('\0');
    token_.fill('\0');
}
bool ApiSession::request(QString method, QString path, QJsonObject payload, quint64 requestId) {
    if (thread_) return false;
    const auto epoch = static_cast<quint64>(QDateTime::currentMSecsSinceEpoch());
    const auto port = port_;
    const auto secret = secret_;
    const auto key = keyId_;
    const auto token = token_;
    const auto target = path;
    thread_ = QThread::create([this, method = std::move(method), path = std::move(path),
        payload = std::move(payload), requestId, epoch, port, secret, key, token, target]() mutable {
        nimbus::api::TcpApiClient client(port, secret, 5000);
        nimbus::contracts::ApiRequest request;
        request.method = method.toStdString();
        request.path = path.toStdString();
        request.keyId = key.toStdString();
        request.timestamp = static_cast<nimbus::contracts::Tick>(epoch);
        if (method != QStringLiteral("GET")) {
            auto id = QRandomGenerator::global()->generate();
            if (id == 0) id = 1;
            request.idempotencyKey = id;
            // /policies/validate is a pure check: the server rejects any extra
            // body key, including an idempotency key.
            if (path != QStringLiteral("/policies/validate"))
                payload.insert(QStringLiteral("idempotencyKey"), static_cast<qint64>(id));
        }
        payload.insert(QStringLiteral("sessionToken"), QString::fromUtf8(token));
        request.body = QJsonDocument(payload).toJson(QJsonDocument::Compact).toStdString();
        const auto result = client.call(request);
        QByteArray body;
        QString error;
        if (!result) error = safeError(result.code());
        else if (result.value().status < 200 || result.value().status >= 300)
            error = safeError(result.value().code);
        else body = QByteArray::fromStdString(result.value().body);
        QMetaObject::invokeMethod(this, [this, requestId, target, body, error] {
            auto* finished = thread_;
            thread_ = nullptr;
            if (finished) {
                finished->wait();
                finished->deleteLater();
            }
            emit completed(requestId, target, body, error);
        }, Qt::QueuedConnection);
    });
    thread_->start();
    return true;
}
}
