#pragma once

#include <QObject>
#include <QByteArray>
#include <QJsonObject>
#include <QThread>

namespace nimbus::console {
class ApiSession final : public QObject {
    Q_OBJECT
public:
    explicit ApiSession(quint16 port, QByteArray keyId, QByteArray secret,
                        QByteArray token, QObject* parent = nullptr);
    ~ApiSession() override;
    bool request(QString method, QString path, QJsonObject payload, quint64 requestId);
    bool isBusy() const noexcept { return thread_ != nullptr; }
signals:
    void completed(quint64 requestId, QString path, QByteArray body, QString error);
private:
    quint16 port_;
    QByteArray keyId_, secret_, token_;
    QThread* thread_ = nullptr;
};
}
