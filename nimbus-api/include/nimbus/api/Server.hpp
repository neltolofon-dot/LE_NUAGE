#pragma once
#include <QTcpServer>
#include <QSqlDatabase>
#include <memory>
#include "nimbus/api/Protocol.hpp"
#include "nimbus/contracts/Audit.hpp"
#include "nimbus/contracts/Engine.hpp"
#include "nimbus/core/iam/IamService.hpp"
#include "nimbus/contracts/Secrets.hpp"
#include "nimbus/contracts/Policy.hpp"

namespace nimbus::core::billing { class BillingEngine; }

namespace nimbus::api {
struct ApplicationServices {
    contracts::ISecretStore* secrets=nullptr;
    contracts::IPrivilegeAnalyzer* privileges=nullptr;
    core::billing::BillingEngine* billing=nullptr;
    contracts::UserId simulationOperator;
};
struct Credential {
    contracts::UserId actor;
    QByteArray secret; // Externally provisioned CSPRNG bytes; never persisted by API.
};
struct Limits {
    unsigned maxConnections=32;
    unsigned requestsPerConnection=256;
    unsigned tenantBurst=100;
    unsigned tenantRefill=20;
    unsigned globalBurst=200;
    unsigned globalRefill=100;
    unsigned maxTenants=4096;
    unsigned maxNonces=100000;
    unsigned maxIdempotency=100000;
    int timeoutMs=5000;
};
// Construct/use/destroy with IAM, engine, audit and clock in one owning event-loop
// thread. The SQLite connection is created and removed exclusively in that thread.
class Server final : public QObject {
public:
    Server(core::iam::IamService& iam, contracts::ISimClock& clock,
           contracts::ICloudEngine* engine, contracts::IAuditLog* audit,
           QString databasePath, std::map<QByteArray,Credential> credentials,
           Limits limits={}, QObject* parent=nullptr);
    ~Server() override;
    bool listen(quint16 port=0);
    quint16 port() const;
    bool ready() const noexcept;
    // Borrowed services; configure in the owning thread before listen().
    bool setApplicationServices(ApplicationServices services);
private:
    struct Impl;
    std::unique_ptr<Impl> d;
};
// Synchronous, bounded; call off the GUI thread. Every call uses a fresh socket.
class TcpApiClient final : public contracts::IApiClient {
public:
    TcpApiClient(quint16 port, QByteArray secret, int timeoutMs=5000);
    contracts::Result<contracts::ApiResponse> call(const contracts::ApiRequest&) override;
    bool isConnected() const noexcept override { return connected_; }
private:
    quint16 port_;
    QByteArray secret_;
    int timeout_;
    bool connected_=false;
};
}
