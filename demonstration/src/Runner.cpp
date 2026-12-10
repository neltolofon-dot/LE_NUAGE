#include "nimbus/demo/Runner.hpp"
#include "nimbus/demo/CryptoThreadScope.hpp"
#include <QThread>
#include <QTemporaryDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QUuid>
#include <future>
#include <stdexcept>
#include <algorithm>
#include <mutex>
#include <set>
#include "nimbus/api/Server.hpp"
#include "nimbus/api/RealCloudEngine.hpp"
#include "nimbus/core/iam/SecureToken.hpp"
#include "nimbus/core/audit/AuditLog.hpp"
#include "nimbus/core/billing/Metering.hpp"
#include "nimbus/core/secretvault/SecretVault.hpp"
#include "nimbus/core/privileges/PrivilegeAnalyzer.hpp"
#ifdef NIMBUS_DEMO_CHACAL
#include "nimbus/chacal/Scenarios.hpp"
#endif

namespace nimbus::demo {
namespace {
using namespace contracts;
using namespace api;
using namespace core;
using namespace core::iam;
QByteArray bytes(const std::string& s) { return QByteArray::fromStdString(s); }
void require(bool ok, const char* reason) { if (!ok) throw std::runtime_error(reason); }
Json decode(const ApiResponse& response) {
    Json json;
    require(bool(parseResponse(bytes(response.body), json)), "Invalid response JSON");
    return json;
}
QByteArray field(const ApiResponse& response, const char* key) {
    const auto j = decode(response);
    require(j.object() && j.object()->count(key) && j.object()->at(key).string(), "Missing response field");
    return *j.object()->at(key).string();
}
std::int64_t number(const ApiResponse& response, const char* key) {
    const auto j = decode(response);
    require(j.object() && j.object()->count(key) && j.object()->at(key).integer(), "Missing response integer");
    return *j.object()->at(key).integer();
}
struct Local final : QObject {
    QTemporaryDir dir;
    ManualSimClock clock{100000}, authClock{100000};
    SeededIdGenerator ids;
    IamService iam;
    QByteArray auditKey = QByteArray::fromHex(randomNonce());
    audit::AuditLog audit;
    billing::Meter meter;
    billing::BillingEngine billing;
    secrets::SecretStore secrets;
    privileges::PrivilegeAnalyzer privileges;
    QByteArray secret = QByteArray::fromHex(randomNonce());
    QByteArray betaSecret = QByteArray::fromHex(randomNonce());
    TenantId tenant, foreign;
    UserId user, other;
    RoleId admin;
    std::unique_ptr<RealCloudEngine> engine;
    std::unique_ptr<Server> server;
    explicit Local(std::uint64_t seed)
        : ids(seed), iam(dir.filePath("iam.sqlite"), authClock),
          audit(dir.filePath("audit.sqlite"), auditKey, authClock),
          meter(dir.filePath("meter.sqlite"), clock),
          billing(dir.filePath("billing.sqlite"), meter),
          secrets(dir.filePath("secrets.sqlite"), QByteArray::fromHex(randomNonce()), clock, iam),
          privileges(iam.store()) {
        require(dir.isValid(), "Private temporary directory unavailable");
        tenant = iam.bootstrapTenant("alpha").value();
        foreign = iam.bootstrapTenant("beta").value();
        user = iam.bootstrapUser(tenant, "operator", randomNonce().toStdString()).value();
        other = iam.bootstrapUser(foreign, "chacal", randomNonce().toStdString()).value();
        PermissionBound bound;
        bound.maxActions = {"nimbus:iam:*", "nimbus:resource:*"};
        admin = iam.bootstrapRole(tenant, "administrator", bound).value();
        require(bool(iam.bootstrapRole(tenant, "super-administrator", bound)), "Role bootstrap failed");
        for (const auto& pair : {std::make_pair(tenant, user), std::make_pair(foreign, other)}) {
            QJsonObject statement{{"effect", "Allow"}, {"actions", QJsonArray{
                "nimbus:resource:*", "nimbus:audit:*", "nimbus:billing:*", "nimbus:iam:*", "nimbus:simulation:inject"}},
                {"resources", QJsonArray{QString::fromStdString("nimbus:tenant/" + pair.first.toString() + "/*")}}};
            QJsonObject policy{{"version", "2026-10-01"}, {"name", "local-demonstration"},
                {"statements", QJsonArray{statement}},
                {"attachedUsers", QJsonArray{QString::fromStdString(pair.second.toString())}}};
            require(bool(iam.bootstrapPolicy(pair.first, QJsonDocument(policy).toJson(QJsonDocument::Compact))), "Policy bootstrap failed");
            Quota quota;
            quota.maxVms = 100; quota.maxNetworks = 100;
            quota.maxCpuMilli = 1000000000; quota.maxRamMiB = 1000000000; quota.maxStorageMiB = 1000000000;
            quota.softSpendLimit = 1000000000000LL; quota.hardSpendLimit = 1000000000000LL;
            billing.setQuota(pair.first, quota);
        }
        iam.sealBootstrap();
        engine = std::make_unique<RealCloudEngine>(dir.filePath("engine.sqlite"), clock, ids, &billing, &meter, &audit, seed);
        require(bool(engine->seedDemoTenant(tenant, "alpha")), "Engine bootstrap failed");
        require(bool(engine->seedDemoTenant(foreign, "beta")), "Second tenant engine bootstrap failed");
        server = std::make_unique<Server>(iam, authClock, engine.get(), &audit, dir.filePath("api.sqlite"),
            std::map<QByteArray, Credential>{{"alpha", {user, secret}}, {"beta", {other, betaSecret}}});
        require(server->setApplicationServices({&secrets, &privileges, &billing, user}) && server->listen(), "TCP listen failed");
    }
};
struct Worker final : QThread {
    std::uint64_t seed;
    std::promise<Local*> ready;
    explicit Worker(std::uint64_t value) : seed(value) {}
    void run() override {
        CryptoThreadScope cryptoThread;
        try { Local local(seed); ready.set_value(&local); exec(); }
        catch (...) { ready.set_exception(std::current_exception()); }
    }
    ~Worker() override { quit(); wait(); }
};
struct Fixture {
    Worker worker;
    Local* local = nullptr;
    quint16 port = 0;
    QByteArray secret, betaSecret, token, beta;
    unsigned key = 100;
    std::string flavor;
    std::string faultHost;
    SceneReport* report;
    Callback callback;
    std::mutex evidenceMutex;
    Fixture(const Options& options, SceneReport& r, Callback cb)
        : worker(options.seed), flavor(options.flavor), faultHost(options.faultHost),
          report(&r), callback(std::move(cb)) {
        auto ready = worker.ready.get_future();
        worker.start(); local = ready.get();
        control([&] {
            port = local->server->port();
            secret = local->secret;
            betaSecret = local->betaSecret;
        });
        token = field(call("POST", "/sessions"), "sessionToken");
        beta = field(call("POST", "/sessions", {}, "beta"), "sessionToken");
        evidence("fixture", "Default API limits retained",
                 "Independent account keys; authentication clock advances 100 ms per request; simulation clock remains separate");
        // Reference seed VMs consume all disk in zone A. Retire only these
        // disposable fixture VMs through authenticated, audited commands.
        for (const auto* account : {"alpha", "beta"}) {
            const auto initial = decode(get("/resources", account));
            for (const auto& row : std::get<Json::Array>(initial.value))
                if (*row.object()->at("kind").string() == "vm")
                    require(command("/resources/" + *row.object()->at("id").string() + "/desired",
                                    {{"desired", 1}}, account).status == 200, "Fixture VM retirement failed");
        }
    }
    template<class F> void control(F f) {
        // Qt's blocking queued connection is not instrumented by TSan. Use an
        // explicit promise/future so the happens-before edge is visible to the
        // sanitizer while the SQLite owners stay in their worker thread.
        std::promise<void> done;
        auto ready = done.get_future();
        std::exception_ptr error;
        const bool posted = QMetaObject::invokeMethod(local, [&] {
            try { f(); } catch (...) { error = std::current_exception(); }
            done.set_value();
        }, Qt::QueuedConnection);
        if (!posted) throw std::runtime_error("worker event loop unavailable");
        ready.get();
        if (error) std::rethrow_exception(error);
    }
    void evidence(std::string category, std::string label, std::string detail, bool ok = true) {
        const std::lock_guard<std::mutex> lock(evidenceMutex);
        Evidence item{std::move(category), std::move(label), std::move(detail), ok};
        report->evidence.push_back(item);
        if (callback) callback(item);
        require(ok, "A scene assertion failed; see evidence");
    }
    ApiResponse call(const char* method, const QByteArray& path, Json::Object params = {},
                     const char* account = "alpha", unsigned idem = 0) {
        ApiRequest request;
        request.method = method; request.path = path.toStdString();
        request.body = canonical(params).toStdString(); request.keyId = account;
        request.nonce = randomNonce().toStdString(); request.idempotencyKey = idem;
        control([&] {
            local->authClock.advance(100);
            request.timestamp = local->authClock.now();
        });
        const auto& accountSecret = std::string(account) == "alpha" ? secret : betaSecret;
        // A bounded demonstration deadline also accommodates sanitizer overhead;
        // no retry or synthetic response is introduced.
        std::unique_ptr<IApiClient> client = std::make_unique<TcpApiClient>(port, accountSecret, 30000);
        const auto response = client->call(request);
        require(bool(response), "Real TCP transport failed");
        // Show controlled fixture inputs, never authentication material or
        // session response bodies. This is a projection, not the signed bytes.
        auto publicInput = params;
        for (const auto* field : {"sessionToken", "plaintext", "secretHex", "password"})
            publicInput.erase(field);
        evidence("request/decision", std::string(method) + " " + path.toStdString(),
                 "input=" + canonical(publicInput).toStdString() +
                 " status=" + std::to_string(response.value().status) + " code=" +
                 toString(response.value().code) + " requestId=" + response.value().requestId);
        return response.value();
    }
    ApiResponse command(const QByteArray& path, Json::Object params = {}, const char* account = "alpha") {
        const auto k = key++;
        params["sessionToken"] = std::string(account) == "alpha" ? token : beta;
        params["idempotencyKey"] = std::int64_t(k);
        return call("POST", path, params, account, k);
    }
    ApiResponse get(const QByteArray& path, const char* account = "alpha") {
        return call("GET", path, {{"sessionToken", std::string(account) == "alpha" ? token : beta}}, account);
    }
    Json::Object creation(const char* kind = "VirtualMachine") {
        const std::string templateName = flavor.empty() ? std::string("standard-1") : flavor;
        return {{"kind", kind}, {"name", "jury-demo"}, {"image", "v1"},
            {"flavor", QByteArray::fromStdString(templateName)},
            {"zone", "harmattan-a"}, {"cpuMilli", 100}, {"ramMiB", 128}, {"storageMiB", 1000}};
    }
    void advance(int ms) { require(command("/simulation/advance", {{"milliseconds", ms}}).status == 200, "Simulation advance failed"); }
    void finish() {
        const auto state = get("/snapshot");
        evidence("state", "Tenant snapshot", state.body, state.status == 200);
        const auto journal = get("/audit");
        evidence("audit", "Real tenant audit", journal.body, journal.status == 200);
        control([&] {
            const auto valid = local->audit.verifyChain();
            evidence("audit", "Original chain verification", valid ? std::to_string(valid.value()) : "storage failure",
                     valid && valid.value() == 0);
        });
    }
};
void opening(Fixture& f) {
    for (const auto* account : {"alpha", "beta"}) {
        auto network = f.creation("Network");
        network["cpuMilli"] = 0; network["ramMiB"] = 0; network["storageMiB"] = 0;
        network["tags"] = Json::Object{{"nimbus/cidr", std::string(account) == "alpha" ? "10.99.0.0/29" : "10.98.0.0/29"}};
        const auto created = f.command("/resources", network, account);
        require(created.status == 201, "Network creation failed");
        const auto id = field(created, "id");
        require(f.command("/networks/" + id + "/configure",
            {{"cidr", std::string(account) == "alpha" ? "10.99.0.0/29" : "10.98.0.0/29"}}, account).status == 200,
            "CIDR configure failed");
        QByteArray previous;
        for (int i = 0; i < 2; ++i) {
            const auto vm = f.command("/resources", f.creation(), account);
            require(vm.status == 201, "Machine creation failed");
            const auto allocated = f.command("/networks/" + id + "/allocate", {{"ownerId", field(vm, "id")}}, account);
            const auto address = field(allocated, "address");
            f.evidence("state", "Collision-free IP allocation", address.toStdString(), allocated.status == 200 && address != previous);
            previous = address;
        }
        const auto state = f.get("/snapshot", account);
        f.evidence("state", std::string(account) + " isolated topology", state.body, state.status == 200);
        auto group = f.creation("SecurityGroup");
        group["cpuMilli"] = 0; group["ramMiB"] = 0; group["storageMiB"] = 0;
        const auto createdGroup = f.command("/resources", group, account);
        require(createdGroup.status == 201, "Security group creation failed");
        const auto groupId = field(createdGroup, "id");
        const auto cidr = std::string(account) == "alpha" ? "10.99.0.0/29" : "10.98.0.0/29";
        const Json::Array rules{Json::Object{{"ingress", true}, {"protocol", "tcp"}, {"portFrom", 443},
            {"portTo", 443}, {"cidr", cidr}, {"stateful", true}}};
        require(f.command("/security-groups/" + groupId + "/configure", {{"rules", rules}}, account).status == 200,
                "Security rules configure failed");
        auto specification = f.creation();
        specification["zone"] = "";
        specification["tags"] = Json::Object{{"nimbus/securityGroup", groupId}};
        const auto protectedVm = f.command("/resources", specification, account);
        require(protectedVm.status == 201, "Protected machine creation failed");
        const auto vmId = field(protectedVm, "id");
        require(f.command("/networks/" + id + "/allocate", {{"ownerId", vmId}}, account).status == 200,
                "Protected machine address allocation failed");
        const auto evaluate = [&](bool ingress, int port) {
            return f.command("/resources/" + vmId + "/traffic", {{"ingress", ingress}, {"protocol", "tcp"},
                {"port", port}, {"remote", std::string(account) == "alpha" ? "10.99.0.2" : "10.98.0.2"}}, account);
        };
        const auto permitted = [](const ApiResponse& response) {
            const auto value = decode(response);
            require(response.status == 200 && value.object(), "Traffic evaluation failed");
            return std::get<bool>(value.object()->at("allowed").value);
        };
        const auto denied = evaluate(true, 22), allowed = evaluate(true, 443), returned = evaluate(false, 443);
        f.evidence("decision", std::string(account) + " attached VM default deny", denied.body, !permitted(denied));
        f.evidence("decision", std::string(account) + " attached VM ingress allowed", allowed.body, permitted(allowed));
        f.evidence("decision", std::string(account) + " attached VM stateful reply", returned.body, permitted(returned));
    }
}
void clients(Fixture& f) {
    f.evidence("decision", "Jury-selected flavor",
        "template=" + (f.flavor.empty() ? std::string("standard-1") : f.flavor), !f.flavor.empty());
    QByteArray firstId;
    std::vector<std::future<ApiResponse>> arrivals;
    for (const auto* account : {"alpha", "beta"}) {
        const auto key = f.key++;
        auto parameters = f.creation();
        parameters["sessionToken"] = std::string(account) == "alpha" ? f.token : f.beta;
        parameters["idempotencyKey"] = std::int64_t(key);
        arrivals.push_back(std::async(std::launch::async, [&, account, key, parameters] {
            CryptoThreadScope cryptoThread;
            return f.call("POST", "/resources", parameters, account, key);
        }));
    }
    unsigned arrival = 0;
    for (const auto* account : {"alpha", "beta"}) {
        const auto response = arrivals[arrival++].get();
        require(response.status == 201, "Multi-tenant placement failed");
        f.evidence("state", "Placed machine", f.get("/resources/" + field(response, "id"), account).body);
        if (std::string(account) == "alpha") firstId = field(response, "id");
    }
    auto jury = f.creation();
    jury["antiAffinity"] = Json::Array{firstId};
    jury["priority"] = 100;
    const auto preview = f.command("/resources/preview", jury);
    f.evidence("decision", "Jury placement explanation", preview.body, preview.status == 200);
    const auto juryVm = f.command("/resources", jury);
    require(juryVm.status == 201, "Jury anti-affinity create failed");
    const auto placed = f.get("/resources/" + field(juryVm, "id"));
    const auto reference = f.get("/resources/" + firstId);
    f.evidence("state", "Jury anti-affinity enforced", placed.body, field(placed, "host") != field(reference, "host"));
    const auto before = f.get("/resources");
    auto impossible = f.creation(); impossible["cpuMilli"] = 900000000;
    const auto refused = f.command("/resources", impossible);
    f.evidence("decision", "Capacity refusal without effect", refused.body,
        refused.status >= 400 && f.get("/resources").body == before.body);
    f.control([&] {
        Quota quota; quota.maxVms = 1; quota.maxNetworks = 100;
        f.local->billing.setQuota(f.local->tenant, quota);
    });
    const auto quotaRefusal = f.command("/resources", f.creation());
    f.evidence("decision", "Hard quota", quotaRefusal.body, quotaRefusal.code == ErrorCode::QuotaExceeded);
    f.evidence("concurrency", "Two tenant clients submitted concurrently",
               "Independent TCP clients; server serializes admitted effects in its owning thread");
    f.control([&] {
        Quota quota; quota.maxVms = 100; quota.maxNetworks = 100;
        quota.maxCpuMilli = 1000000000; quota.maxRamMiB = 1000000000; quota.maxStorageMiB = 1000000000;
        quota.softSpendLimit = 1000000000000LL; quota.hardSpendLimit = 1000000000000LL;
        f.local->billing.setQuota(f.local->tenant, quota);
    });
}
void failure(Fixture& f) {
    auto specification = f.creation();
    specification["zone"] = "";
    specification["priority"] = 100;
    const auto created = f.command("/resources", specification);
    require(created.status == 201, "Machine creation failed");
    const auto id = field(created, "id");
    require(f.command("/resources/" + id + "/desired", {{"desired", 3}}).status == 200, "Desired state failed");
    const auto original = f.get("/resources/" + id);
    auto host = field(original, "host");
    require(!host.isEmpty(), "No initial placement");
    if (!f.faultHost.empty()) {
        const auto requested = QByteArray::fromStdString(f.faultHost);
        f.evidence("decision", "Jury-selected fault host",
            "requested=" + f.faultHost + " target=" + host.toStdString(),
            requested == host);
        if (requested != host)
            f.evidence("state", "Selected host does not host the target VM",
                "automatic target retained: " + host.toStdString(), true);
        else
            host = requested;
    }
    require(f.command("/simulation/inject", {{"type", "host.failed"}, {"subject", host}, {"detail", "{}"}}).status == 200,
            "Host failure injection failed");
    f.evidence("state", "After host fault, before repair", f.get("/resources/" + id).body);
    f.advance(1000);
    const auto repaired = f.get("/resources/" + id);
    f.evidence("state", "Host repaired, desired preserved", repaired.body,
        field(repaired, "host") != host && number(repaired, "desired") == number(original, "desired") &&
        number(repaired, "observed") == std::int64_t(ObservedState::Running));
    require(f.command("/simulation/inject", {{"type", "host.recovered"}, {"subject", host}, {"detail", "{}"}}).status == 200,
            "Host recovery failed");
    require(f.command("/simulation/inject", {{"type", "zone.failed"}, {"subject", "harmattan-a"}, {"detail", "{}"}}).status == 200,
            "Zone failure injection failed");
    f.evidence("state", "Zone degraded", f.get("/snapshot").body);
    f.advance(1000);
    const auto afterZone = f.get("/resources/" + id);
    const auto topology = decode(f.get("/snapshot"));
    bool healthyZone = false;
    for (const auto& node : std::get<Json::Array>(topology.object()->at("nodes").value))
        if (*node.object()->at("id").string() == field(afterZone, "host"))
            healthyZone = *node.object()->at("zone").string() != "harmattan-a";
    f.evidence("state", "Zone repair", afterZone.body,
        healthyZone && number(afterZone, "desired") == number(original, "desired") &&
        number(afterZone, "observed") == int(ObservedState::Running));
    require(f.command("/simulation/inject", {{"type", "zone.recovered"}, {"subject", "harmattan-a"}, {"detail", "{}"}}).status == 200,
            "Zone recovery failed");
    require(f.command("/simulation/inject", {{"type", "host.recovered"}, {"subject", host}, {"detail", "{}"}}).status == 200,
            "Host recovery failed");
}
void load(Fixture& f) {
    auto params = f.creation("Deployment");
    params["tags"] = Json::Object{{"instances", "1"}, {"min", "1"}, {"max", "3"},
        {"upThreshold", "70"}, {"downThreshold", "30"}, {"cooldownMs", "1000"},
        {"creationDelayMs", "100"}, {"healthTimeoutMs", "500"}, {"batchSize", "1"}};
    const auto created = f.command("/resources", params);
    require(created.status == 201, "Deployment creation failed");
    const auto path = "/deployments/" + field(created, "id");
    for (int i = 0; i < 4; ++i) f.advance(1000);
    const auto initial = f.get(path);
    require(f.command(path + "/load", {{"percent", 95}}).status == 200, "Load injection failed");
    for (int i = 0; i < 4; ++i) f.advance(1000);
    const auto high = f.get(path);
    f.evidence("state", "Autoscale up", high.body, number(high, "desiredInstances") > number(initial, "desiredInstances"));
    require(f.command(path + "/load", {{"percent", 10}}).status == 200, "Low load failed");
    for (int i = 0; i < 4; ++i) f.advance(1000);
    const auto low = f.get(path);
    f.evidence("state", "Autoscale down", low.body, number(low, "desiredInstances") < number(high, "desiredInstances"));
    f.advance(1000);
    f.evidence("state", "Stable minimum", f.get(path).body, number(f.get(path), "desiredInstances") == number(low, "desiredInstances"));
    require(f.command(path + "/revision", {{"revision", "broken-v2"}}).status == 200, "Rollout request failed");
    f.advance(1);
    const auto view = decode(f.get(path));
    QByteArray replica;
    for (const auto& row : std::get<Json::Array>(view.object()->at("replicas").value))
        if (*row.object()->at("revision").string() == "broken-v2") { replica = *row.object()->at("id").string(); break; }
    require(!replica.isEmpty(), "No rollout replica observed");
    require(f.command(path + "/health", {{"replicaId", replica}, {"healthy", false}}).status == 200, "Health failure injection failed");
    for (int i = 0; i < 12; ++i) f.advance(100);
    const auto rolled = f.get(path);
    f.evidence("state", "Automatic rollback", rolled.body, number(rolled, "rollbacks") > 0 && field(rolled, "currentRevision") == "v1");
}
void hostile(Fixture& f) {
    // Existing Chacal uses wall-clock timestamps, whereas this fixture uses an
    // injected clock. Exercise the same IApiClient boundary with fixture time.
    ApiRequest request;
    request.method = "POST"; request.path = "/sessions"; request.body = "{}"; request.keyId = "beta";
    request.nonce = randomNonce().toStdString();
    f.control([&] { request.timestamp = f.local->authClock.now(); });
    TcpApiClient client(f.port, f.betaSecret, 5000);
    const auto signedOnce = client.call(request);
    require(signedOnce && signedOnce.value().status == 201, "Initial signed request failed");
    const auto replayed = client.call(request);
    f.evidence("decision", "Replay rejected", replayed ? replayed.value().body : "transport failure",
        replayed && replayed.value().status >= 400);
    request.nonce = randomNonce().toStdString();
    TcpApiClient forgedClient(f.port, QByteArray::fromHex(randomNonce()), 5000);
    const auto forged = forgedClient.call(request);
    f.evidence("decision", "Forged signature rejected", forged ? forged.value().body : "transport failure",
        forged && forged.value().status >= 400);
    const auto resources = decode(f.get("/resources"));
    const auto& rows = std::get<Json::Array>(resources.value);
    require(!rows.empty(), "No foreign resource fixture");
    const auto id = *rows.front().object()->at("id").string();
    const auto before = f.get("/resources");
    const auto foreign = f.get("/resources/" + id, "beta");
    const auto absent = f.get("/resources/00000000000000000000000000000001", "beta");
    f.evidence("decision", "Foreign and missing indistinguishable", foreign.body,
        foreign.status == absent.status && foreign.code == absent.code && foreign.body == absent.body);
    for (int i = 2; i < 15; ++i) {
        const auto enumerated = f.get("/resources/" + QByteArray::number(i, 16).rightJustified(32, '0'), "beta");
        require(enumerated.status == absent.status && enumerated.body == absent.body, "Enumeration response differs");
    }
    const auto shortSession = f.call("POST", "/sessions", {{"durationMs", 1000}}, "beta");
    require(shortSession.status == 201, "Short session creation failed");
    const auto shortToken = field(shortSession, "sessionToken");
    f.advance(1001);
    f.control([&] { f.local->authClock.advance(1001); });
    const auto expired = f.call("GET", "/resources", {{"sessionToken", shortToken}}, "beta");
    f.evidence("decision", "Expired token rejected", expired.body, expired.status >= 400);
    f.evidence("state", "Victim resources unchanged", "exact resource-list comparison", f.get("/resources").body == before.body);
    const auto alerts = f.get("/audit/anomalies", "beta");
    bool enumerationAlert = false;
    const auto decodedAlerts = decode(alerts);
    if (const auto* rows = std::get_if<Json::Array>(&decodedAlerts.value))
        for (const auto& row : *rows)
            if (*row.object()->at("kind").integer() == int(AnomalyKind::Enumeration) &&
                *row.object()->at("host").string() == "127.0.0.1") enumerationAlert = true;
    f.evidence("audit", "Correlated hostile origin enumeration alert", alerts.body,
               alerts.status == 200 && enumerationAlert);
}
void escalation(Fixture& f) {
    const auto before = f.get("/privileges");
    f.evidence("analysis", "Faulty fixture paths", before.body, before.status == 200);
    const auto paths = decode(before);
    const auto& reported = std::get<Json::Array>(paths.object()->at("paths").value);
    std::set<std::int64_t> families;
    for (const auto& path : reported)
        families.insert(*path.object()->at("kind").integer());
    require(families.size() >= 3, "Fewer than three distinct privilege-path families");
    const auto simulated = f.call("POST", "/privileges/simulate",
        {{"sessionToken", f.token}, {"question", "Who can become administrator?"}});
    f.evidence("simulation", "Administrator reachability before correction", simulated.body, simulated.status == 200);
    require(field(simulated, "answer") == "les utilisateurs suivants", "No hypothetical administrator candidate");
    // Traverse the analyzer's actual data, not an operational exploitation
    // workflow. The authorized fixture administrator performs the correction.
    f.evidence("simulation", "Hypothetical path: actions, policy and minimal correction",
        canonical(reported.front()).toStdString());
    const auto all = f.get("/policies");
    const auto policies = decode(all);
    for (const auto& policy : std::get<Json::Array>(policies.object()->at("policies").value)) {
        auto corrected = *policy.object();
        corrected["statements"] = Json::Array{Json::Object{{"effect", "Allow"},
            {"actions", Json::Array{"nimbus:resource:read", "nimbus:audit:read", "nimbus:billing:*", "nimbus:simulation:inject", "nimbus:iam:analyze", "nimbus:iam:policy:read"}},
            {"resources", Json::Array{"nimbus:tenant/" + bytes(f.local->tenant.toString()) + "/*"}}}};
        require(f.command("/policies", {{"document", corrected}}).status == 201, "Final correction failed");
    }
    const auto after = f.get("/privileges");
    const auto afterJson = decode(after);
    f.evidence("analysis", "Paths removed after correction", after.body,
        after.status == 200 && std::get<Json::Array>(afterJson.object()->at("paths").value).empty());
    const auto simulatedAfter = f.call("POST", "/privileges/simulate",
        {{"sessionToken", f.token}, {"question", "Who can become administrator?"}});
    f.evidence("simulation", "Administrator reachability after correction", simulatedAfter.body,
        simulatedAfter.status == 200 && field(simulatedAfter, "answer") == "personne");
}
void invoice(Fixture& f) {
    // Individual execution must generate its own real usage, not rely on scene 1.
    const auto resources = decode(f.get("/resources"));
    bool billable = false;
    for (const auto& row : std::get<Json::Array>(resources.value))
        if (*row.object()->at("kind").string() == "vm" &&
            *row.object()->at("desired").integer() != int(DesiredState::Absent)) billable = true;
    if (!billable) {
        auto specification = f.creation();
        specification["zone"] = "";
        require(f.command("/resources", specification).status == 201, "Billable machine creation failed");
    }
    for (int minute = 0; minute < 60; ++minute) f.advance(60000);
    const Json::Object period{{"sessionToken", f.token}, {"from", 0}, {"to", 4000000}};
    const auto bill = f.call("GET", "/billing/invoice", period);
    const auto independent = f.call("GET", "/billing/recompute", period);
    f.evidence("billing", "Invoice lines and integer tariffs", bill.body, bill.status == 200);
    f.evidence("billing", "Independent integer recomputation", independent.body,
        independent.status == 200 && number(bill, "total") == number(independent, "total") && number(bill, "total") > 0);
    f.control([&] {
        // Rebuild a disposable copy from real event values; never mutate the
        // source journal or its SQLite/WAL files while they are open.
        const auto events = f.local->audit.query({});
        require(bool(events) && events.value().size() >= 2, "Insufficient audit evidence");
        const auto copy = f.local->dir.filePath("jury-copy.sqlite");
        audit::AuditLog disposable(copy, f.local->auditKey, f.local->authClock);
        for (const auto& event : events.value()) require(bool(disposable.append(event)), "Audit copy failed");
        const auto pristine = disposable.verifyChain();
        require(pristine && pristine.value() == 0, "Audit copy invalid before alteration");
        const auto connection = QUuid::createUuid().toString();
        bool changed = false;
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", connection);
            db.setDatabaseName(copy);
            if (db.open()) {
                QSqlQuery query(db);
                changed = query.exec("UPDATE audit_events SET path='/jury-altered' WHERE sequence=2") &&
                          query.numRowsAffected() == 1;
            }
            db.close();
        }
        QSqlDatabase::removeDatabase(connection);
        require(changed, "Disposable audit alteration failed");
        const auto broken = disposable.verifyChain();
        f.evidence("audit", "Jury alteration localized in disposable copy",
            broken ? std::to_string(broken.value()) : toString(broken.code()),
            broken && broken.value() == 2);
        const auto original = f.local->audit.verifyChain();
        f.evidence("audit", "Original journal intact after disposable alteration",
            original ? std::to_string(original.value()) : toString(original.code()),
            original && original.value() == 0);
    });
}
}

SceneReport runScene(int scene, const Options& options, Callback callback) {
    static const char* titles[] = {"", "L’ouverture de la région", "Les premiers clients", "La panne",
        "Le pic de charge", "Le Chacal tâtonne", "L’escalade", "La facture et la preuve"};
    SceneReport report;
    report.scene = scene;
    if (scene < 1 || scene > 7) { report.limitations.push_back("Scene must be in 1..7"); return report; }
    report.title = titles[scene];
    try {
        Fixture fixture(options, report, callback);
        switch (scene) {
        case 1: opening(fixture); break;
        case 2: clients(fixture); break;
        case 3: failure(fixture); break;
        case 4: load(fixture); break;
        case 5: hostile(fixture); break;
        case 6: escalation(fixture); break;
        case 7: invoice(fixture); break;
        }
        fixture.finish();
        report.passed = report.limitations.empty();
    } catch (const std::exception& error) {
        report.evidence.push_back({"failure", "Scene interrupted", error.what(), false});
        if (callback) callback(report.evidence.back());
    }
    for (const auto& limitation : report.limitations) {
        Evidence e{"limitation", report.title, limitation, false};
        report.evidence.push_back(e);
        if (callback) callback(e);
    }
    return report;
}
Report runAll(const Options& options, Callback callback) {
    Report report; report.seed = options.seed; report.passed = true;
    report.scenes.resize(7);
    try {
        Fixture fixture(options, report.scenes.front(), callback);
        for (int scene = 1; scene <= 7; ++scene) {
            auto& current = report.scenes[std::size_t(scene - 1)];
            current.scene = scene;
            current.title = "Harmattan — scene " + std::to_string(scene);
            fixture.report = &current;
            try {
                switch (scene) {
                case 1: opening(fixture); break;
                case 2: clients(fixture); break;
                case 3: failure(fixture); break;
                case 4: load(fixture); break;
                case 5: hostile(fixture); break;
                case 6: escalation(fixture); break;
                case 7: invoice(fixture); break;
                }
                fixture.finish();
                current.passed = current.limitations.empty();
            } catch (const std::exception& error) {
                current.evidence.push_back({"failure", "Scene interrupted", error.what(), false});
                if (callback) callback(current.evidence.back());
            }
            for (const auto& limitation : current.limitations) {
                current.evidence.push_back({"limitation", current.title, limitation, false});
                if (callback) callback(current.evidence.back());
            }
            report.passed = report.passed && current.passed;
        }
    } catch (const std::exception& error) {
        report.passed = false;
        report.scenes.front().evidence.push_back({"failure", "Fixture initialization", error.what(), false});
        if (callback) callback(report.scenes.front().evidence.back());
    }
    return report;
}
} // namespace nimbus::demo
