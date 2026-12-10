#include "nimbus/api/RealCloudEngine.hpp"

#include <QByteArray>
#include <QString>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "nimbus/contracts/Clock.hpp"
#include "nimbus/contracts/Errors.hpp"
#include "nimbus/contracts/Placement.hpp"
#include "nimbus/contracts/Resources.hpp"
#include "nimbus/contracts/Types.hpp"
#include "nimbus/f1/EngineDatabase.hpp"
#include "nimbus/f1/ResourceStore.hpp"
#include "nimbus/f2/Cidr.hpp"
#include "nimbus/f2/SecurityGroup.hpp"
#include "nimbus/f3/Scheduler.hpp"
#include "nimbus/f3/WeightedScoreStrategy.hpp"
#include "nimbus/f4/DeploymentController.hpp"
#include "nimbus/f4/Reconciler.hpp"
#include "nimbus/f11/ChaosGenerator.hpp"
#include "nimbus/hotes/Simulation.hpp"
#include "nimbus/core/billing/Metering.hpp"

namespace nimbus::api {
namespace {
using namespace contracts;
using hotes::SimulatedPlacement;
using hotes::SimulatedHost;
using hotes::SimulatedLink;
struct ResourceLess {
    bool operator()(const ResourceId& a, const ResourceId& b) const noexcept {
        return a.raw() < b.raw();
    }
};

// F4 owns no persistent state. Replay must use a private clock and an exact
// identifier tape, never the live adapter clock or its allocation stream.
class ControllerIds final : public IIdGenerator {
public:
    explicit ControllerIds(IIdGenerator& source) : source_(source) {}

    StrongId<OpaqueTag> next128() override {
        if (replaying_) {
            if (position_ >= tape_.size())
                throw StorageException("controller identifier tape exhausted");
            return tape_[position_++];
        }
        auto id = source_.next128();
        tape_.push_back(id);
        return id;
    }

    void record() {
        replaying_ = false;
        position_ = 0;
        tape_.clear();
    }

    void replay(std::vector<StrongId<OpaqueTag>> tape) {
        tape_ = std::move(tape);
        position_ = 0;
        replaying_ = true;
    }

    [[nodiscard]] bool consumed() const noexcept {
        return !replaying_ || position_ == tape_.size();
    }

    [[nodiscard]] std::size_t consumedCount() const noexcept { return position_; }

    [[nodiscard]] const std::vector<StrongId<OpaqueTag>>& tape() const noexcept {
        return tape_;
    }

private:
    IIdGenerator& source_;
    std::vector<StrongId<OpaqueTag>> tape_;
    std::size_t position_ = 0;
    bool replaying_ = false;
};

const char* const kDemoImage = "nimbus/debian:12";
const char* const kDemoFlavor = "standard-1";
const char* const kDemoZoneA = "harmattan-a";
const char* const kDemoZoneB = "harmattan-b";

f1::EngineDatabase openDatabase(const QString& path) {
    auto opened = f1::EngineDatabase::open(path);
    if (!opened) throw StorageException("engine database");
    return std::move(opened.value());
}

std::string jsonEscaped(const std::string& text) {
    std::string out;
    out.reserve(text.size() + 8);
    for (const char c : text) {
        if (c == '"' || c == '\\') out.push_back('\\');
        out.push_back(c);
    }
    return out;
}

std::string serializeControllerConfig(const f4::DeploymentConfig& config) {
    QJsonObject object;
    object.insert(QStringLiteral("tenant"), QString::fromStdString(config.tenant.toString()));
    object.insert(QStringLiteral("name"), QString::fromStdString(config.name));
    object.insert(QStringLiteral("template"), QString::fromStdString(config.templateName));
    object.insert(QStringLiteral("zone"), QString::fromStdString(config.zone));
    object.insert(QStringLiteral("revision"), QString::fromStdString(config.revision));
    object.insert(QStringLiteral("instances"), QJsonValue(qlonglong(config.desiredInstances)));
    object.insert(QStringLiteral("min"), QJsonValue(qlonglong(config.minInstances)));
    object.insert(QStringLiteral("max"), QJsonValue(qlonglong(config.maxInstances)));
    object.insert(QStringLiteral("up"), config.upThresholdPercent);
    object.insert(QStringLiteral("down"), config.downThresholdPercent);
    object.insert(QStringLiteral("cooldown"), QJsonValue(qlonglong(config.cooldownMs)));
    object.insert(QStringLiteral("delay"), QJsonValue(qlonglong(config.creationDelayMs)));
    object.insert(QStringLiteral("health"), QJsonValue(qlonglong(config.healthTimeoutMs)));
    object.insert(QStringLiteral("batch"), QJsonValue(qlonglong(config.rolloutBatchSize)));
    object.insert(QStringLiteral("cpu"), QJsonValue(qlonglong(config.capacityPerReplica.cpuMilli)));
    object.insert(QStringLiteral("ram"), QJsonValue(qlonglong(config.capacityPerReplica.ramMiB)));
    object.insert(QStringLiteral("storage"), QJsonValue(qlonglong(config.capacityPerReplica.storageMiB)));
    return QJsonDocument(object).toJson(QJsonDocument::Compact).toStdString();
}

bool deserializeControllerConfig(const std::string& payload, f4::DeploymentConfig& config) {
    if (payload.empty()) return true;  // legacy journal, use the derived config
    if (payload.size() > 65536) return false;
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(
        QByteArray::fromStdString(payload), &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) return false;
    const auto object = document.object();
    const auto integer = [&object](const char* key, qlonglong& out) {
        const auto value = object.value(QString::fromLatin1(key));
        if (!value.isDouble() && !value.isString()) return false;
        bool ok = false;
        out = value.isString() ? value.toString().toLongLong(&ok)
                               : qlonglong(value.toDouble());
        if (value.isDouble() && (out < 0 || out > 100000000)) return true;
        return value.isString() ? ok : true;
    };
    const auto text = [&object](const char* key, std::string& out) {
        const auto value = object.value(QString::fromLatin1(key));
        if (!value.isString()) return false;
        out = value.toString().toStdString();
        return out.size() <= 128;
    };
    if (!text("name", config.name) || !text("template", config.templateName) ||
        !text("zone", config.zone) || !text("revision", config.revision)) return false;
    std::string tenant;
    if (!text("tenant", tenant) || TenantId::fromString(tenant) != config.tenant) return false;
    qlonglong instances = 0, min = 0, max = 0, up = 0, down = 0, cooldown = 0,
              delay = 0, health = 0, batch = 0, cpu = 0, ram = 0, storage = 0;
    if (!integer("instances", instances) || !integer("min", min) || !integer("max", max) ||
        !integer("up", up) || !integer("down", down) || !integer("cooldown", cooldown) ||
        !integer("delay", delay) || !integer("health", health) || !integer("batch", batch) ||
        !integer("cpu", cpu) || !integer("ram", ram) || !integer("storage", storage))
        return false;
    if (instances < 0 || instances > 100 || min < 0 || min > 100 || max < 1 || max > 100 ||
        up < 1 || up > 100 || down < 0 || down > 99 || cooldown < 0 || cooldown > 86400000 ||
        delay < 0 || delay > 60000 || health < 1 || health > 60000 || batch < 1 || batch > 100 ||
        cpu < 0 || cpu > 1000000000 || ram < 0 || ram > 1000000000 ||
        storage < 0 || storage > 1000000000)
        return false;
    config.desiredInstances = std::size_t(instances);
    config.minInstances = std::size_t(min);
    config.maxInstances = std::size_t(max);
    config.upThresholdPercent = int(up);
    config.downThresholdPercent = int(down);
    config.cooldownMs = cooldown;
    config.creationDelayMs = delay;
    config.healthTimeoutMs = health;
    config.rolloutBatchSize = std::size_t(batch);
    config.capacityPerReplica = Capacity{cpu, ram, storage};
    return true;
}

/// Tenant belongs in every published detail: the transcript is filtered by it
/// before disclosure, so a foreign tenant never learns another tenant's events.
std::string detailFor(const TenantId& tenant, const std::string& fields) {
    auto object = QJsonDocument::fromJson(QByteArray::fromStdString(fields)).object();
    object.insert(QStringLiteral("tenant"), QString::fromStdString(tenant.toString()));
    return QJsonDocument(object).toJson(QJsonDocument::Compact).toStdString();
}

ResourceSnapshot toSnapshot(const IResource& resource,
                            const std::optional<HostId>& host) {
    ResourceSnapshot out;
    out.id = resource.id();
    out.tenant = resource.tenantId();
    out.project = resource.projectId();
    out.host = host;
    out.kind = resource.kind();
    out.desired = resource.spec().desired;
    out.observed = resource.status().observed;
    out.name = resource.spec().name;
    out.zone = resource.spec().availabilityZone;
    out.image = resource.spec().image;
    out.capacity = resource.spec().requested;
    out.tags = resource.tags();
    out.updatedAt = resource.status().since;
    return out;
}

bool authenticated(const AuthContext& ctx) {
    // Authentication, expiration, revocation and policies are authoritative at
    // the API boundary; the adapter additionally refuses anonymous contexts.
    return ctx.isAuthenticated();
}

}  // namespace

struct RealCloudEngine::Impl {
    ISimClock& clock;
    IIdGenerator& ids;
    const IBillingEngine* billing;
    IMeter* meter;
    IAuditLog* audit;
    std::uint64_t seed;
    f1::EngineDatabase database;
    f1::ResourceStore store;
    hotes::SimulatedFleet fleet;
    f3::WeightedScoreStrategy strategy;
    f3::Scheduler scheduler;
    std::uint64_t sequence = 0;
    struct Deployment {
        TenantId tenant;
        ResourceSpec spec;
        std::unique_ptr<ManualSimClock> clock;
        std::unique_ptr<ControllerIds> ids;
        std::unique_ptr<f4::DeploymentController> controller;
        std::map<ResourceId, ResourceId, ResourceLess> materialized;
        bool uncertain = false;
        bool pending = false;
        std::string failure;
    };
    std::map<ResourceId, Deployment, ResourceLess> deployments;
    struct TrafficTracker {
        ResourceId group;
        std::string fingerprint;
        f2::SecurityGroup engine;
    };
    std::map<ResourceId, TrafficTracker, ResourceLess> securityGroups;

    Result<f2::SecurityGroup> loadSecurityGroup(const TenantId& tenant, const ResourceId& id) {
        auto row = store.get(tenant, id);
        if (!row) return row.error();
        if (row.value()->kind() != ResourceKind::SecurityGroup ||
            row.value()->spec().desired == DesiredState::Absent)
            return Error{ErrorCode::InvalidArgument, "inactive security group or wrong kind"};
        QSqlQuery query(database.db());
        auto prepared = database.prepare(query, QStringLiteral(
            "SELECT r.ingress,substr(r.protocol,1,5),r.port_from,r.port_to,substr(r.cidr,1,33),r.stateful,"
            "typeof(r.ingress),typeof(r.protocol),typeof(r.port_from),typeof(r.port_to),"
            "typeof(r.cidr),typeof(r.stateful),length(CAST(r.protocol AS BLOB)),"
            "length(CAST(r.cidr AS BLOB)) FROM security_group_rules r "
            "JOIN security_groups g ON g.resource_id=r.group_id "
            "WHERE g.tenant_id=? AND g.resource_id=? ORDER BY r.id LIMIT 65"));
        if (!prepared) return prepared.error();
        query.addBindValue(f1::idVariant(tenant));
        query.addBindValue(f1::idVariant(id));
        if (!query.exec()) return Error{ErrorCode::StorageFailure, "read security group rules"};
        f2::SecurityGroup group;
        while (query.next()) {
            if (group.ruleCount() >= 64)
                return Error{ErrorCode::StorageFailure, "stored security group rule bound"};
            for (int col = 0; col < 6; ++col) {
                const auto expected = (col == 1 || col == 4) ? "text" : "integer";
                if (query.value(col + 6).toString() != QLatin1String(expected))
                    return Error{ErrorCode::StorageFailure, "stored rule type"};
            }
            const auto ingress = query.value(0).toLongLong();
            const auto from = query.value(2).toLongLong();
            const auto to = query.value(3).toLongLong();
            const auto stateful = query.value(5).toLongLong();
            if ((ingress != 0 && ingress != 1) || (stateful != 0 && stateful != 1) ||
                from < 0 || from > 65535 || to < 0 || to > 65535 ||
                query.value(12).toLongLong() > 4 || query.value(13).toLongLong() > 32)
                return Error{ErrorCode::StorageFailure, "stored rule range"};
            SecurityGroupRule rule;
            rule.ingress = ingress == 1; rule.stateful = stateful == 1;
            rule.protocol = query.value(1).toString().toStdString();
            rule.cidr = query.value(4).toString().toStdString();
            rule.portFrom = std::uint16_t(from); rule.portTo = std::uint16_t(to);
            if (rule.protocol.size() > 4 || rule.cidr.size() > 32 || !group.addRule(rule))
                return Error{ErrorCode::StorageFailure, "stored rule validation"};
        }
        return group;
    }

    Result<bool> traffic(const AuthContext& context, const ResourceId& groupId,
                         const ResourceId& subject, bool ingress,
                         const std::string& protocol, int port, const std::string& remote) {
        if (port < 0 || port > 65535 ||
            (protocol != "tcp" && protocol != "udp" && protocol != "icmp") ||
            (protocol == "icmp" && port != 0) || remote.size() > 15 ||
            clock.now() < 0 || clock.now() > std::numeric_limits<Tick>::max() - 120000)
            return Error{ErrorCode::InvalidArgument, "flow bounds"};
        auto address = f2::IPv4Address::parse(remote);
        if (!address) return address.error();
        auto loaded = loadSecurityGroup(context.tenant, groupId);
        if (!loaded) {
            securityGroups.erase(subject);
            return loaded.error();
        }
        std::string fingerprint;
        for (const auto& rule : loaded.value().rules()) {
            fingerprint += std::to_string(rule.ingress) + ":" + rule.protocol + ":" +
                std::to_string(rule.portFrom) + ":" + std::to_string(rule.portTo) + ":" +
                rule.cidr + ":" + std::to_string(rule.stateful) + ";";
        }
        auto found = securityGroups.find(subject);
        if (found == securityGroups.end()) {
            if (securityGroups.size() >= 1000)
                return Error{ErrorCode::Unavailable, "traffic tracker bound"};
            found = securityGroups.emplace(subject, TrafficTracker{
                groupId, fingerprint, std::move(loaded.value())}).first;
        } else if (found->second.group != groupId || found->second.fingerprint != fingerprint) {
            found->second = TrafficTracker{groupId, fingerprint, std::move(loaded.value())};
        }
        auto& group = found->second.engine;
        group.expireConnections(clock.now());
        if (ingress && group.activeConnections(clock.now()) >= 4096)
            return Error{ErrorCode::Unavailable, "connection bound"};
        return group.isAllowed(ingress, protocol, std::uint16_t(port), address.value(), clock.now());
    }

    Result<void> validatePlacement(const AuthContext& context,
                                  const std::vector<ResourceId>& affinity,
                                  const std::vector<ResourceId>& antiAffinity, int priority) const {
        if (affinity.size() > 32 || antiAffinity.size() > 32 ||
            priority < -1000 || priority > 1000)
            return Error{ErrorCode::InvalidArgument, "placement bounds"};
        std::set<ResourceId, ResourceLess> seen;
        for (const auto* list : {&affinity, &antiAffinity}) {
            for (const auto& id : *list) {
                if (!id.isValid() || !seen.insert(id).second)
                    return Error{ErrorCode::InvalidArgument, "duplicate or conflicting placement reference"};
                auto row = store.get(context.tenant, id);
                if (!row) return row.error();
            }
        }
        return {};
    }

    Impl(const QString& path, ISimClock& c, IIdGenerator& i,
         const IBillingEngine* b, IMeter* m, IAuditLog* a, std::uint64_t s)
        : clock(c), ids(i), billing(b), meter(m), audit(a), seed(s),
          database(openDatabase(path)), store(database, ids, clock),
          fleet(), strategy(&fleet), scheduler(strategy, fleet, billing) {
        for (const auto* sql : {
             "CREATE TABLE IF NOT EXISTS adapter_meter_cursor (tenant BLOB NOT NULL, resource BLOB NOT NULL, at INTEGER NOT NULL, PRIMARY KEY(tenant,resource))",
             "CREATE TABLE IF NOT EXISTS adapter_meter_remainder (tenant BLOB NOT NULL, resource BLOB NOT NULL, cpu INTEGER NOT NULL, PRIMARY KEY(tenant,resource))",
             "CREATE TABLE IF NOT EXISTS adapter_meta (id INTEGER PRIMARY KEY CHECK(id=1), last_tick INTEGER NOT NULL)",
             "CREATE TABLE IF NOT EXISTS adapter_controller_input (tenant BLOB NOT NULL CHECK(length(tenant)=16), resource BLOB NOT NULL CHECK(length(resource)=16), ordinal INTEGER NOT NULL CHECK(ordinal>=0), at INTEGER NOT NULL CHECK(at>=0), kind TEXT NOT NULL, payload TEXT NOT NULL, PRIMARY KEY(tenant,resource,ordinal))",
             "CREATE TABLE IF NOT EXISTS adapter_controller_id (tenant BLOB NOT NULL CHECK(length(tenant)=16), resource BLOB NOT NULL CHECK(length(resource)=16), ordinal INTEGER NOT NULL CHECK(ordinal>=0), position INTEGER NOT NULL CHECK(position>=0), generated BLOB NOT NULL CHECK(length(generated)=16), PRIMARY KEY(tenant,resource,ordinal,position), FOREIGN KEY(tenant,resource,ordinal) REFERENCES adapter_controller_input(tenant,resource,ordinal))",
             "CREATE TABLE IF NOT EXISTS adapter_controller_mapping (tenant BLOB NOT NULL CHECK(length(tenant)=16), deployment BLOB NOT NULL CHECK(length(deployment)=16), replica BLOB NOT NULL CHECK(length(replica)=16), resource BLOB NOT NULL CHECK(length(resource)=16), PRIMARY KEY(tenant,deployment,replica), UNIQUE(tenant,resource))",
             "CREATE TABLE IF NOT EXISTS adapter_controller_projection (tenant BLOB NOT NULL, resource BLOB NOT NULL, pending INTEGER NOT NULL, PRIMARY KEY(tenant,resource))",
             "CREATE TABLE IF NOT EXISTS adapter_deployment_state (tenant BLOB NOT NULL, resource BLOB NOT NULL, uncertain INTEGER NOT NULL, PRIMARY KEY(tenant,resource))"}) {
            auto result = database.execute(QString::fromUtf8(sql));
            if (!result) throw StorageException("adapter schema");
        }
        QSqlQuery time(database.db());
        if (!time.exec(QStringLiteral("SELECT MAX(t) FROM (SELECT last_tick AS t FROM adapter_meta UNION ALL SELECT at AS t FROM adapter_meter_cursor UNION ALL SELECT at AS t FROM chaos_events)")))
            throw StorageException("restore simulation clock");
        if (time.next()) clock.set(std::max<Tick>(clock.now(), time.value(0).toLongLong()));
        restoreFleet();
        const auto persisted = store.events();
        if (!persisted) throw StorageException("restore events");
        for (const auto& event : persisted.value()) sequence = std::max(sequence, event.sequence);
        restoreControllers();
    }

    /// Rebuild the in-memory physical world from durable engine state. A restart
    /// must not lose placements or silently free capacity already allocated.
    void restoreFleet() {
        auto hosts = store.hosts();
        if (!hosts) throw StorageException("restore hosts");
        for (const auto& host : hosts.value()) {
            const HostId id(host->id().raw());
            (void)fleet.addHost(id, host->spec().name, host->zone(), host->totalCapacity());
            if (host->status().observed == ObservedState::Failed) {
                fleet.failHost(id, "panne persistée");
            }
        }
        auto placements = store.placements();
        if (!placements) throw StorageException("restore placements");
        for (const auto& record : placements.value()) {
            auto resource = store.get(record.tenant, record.resource);
            if (!resource) throw StorageException("restore resource");
            // Reserve before replaying failures: failed hosts still consume their
            // durable reservations, until reconciliation moves the instances.
            const bool down = fleet.isHostDown(record.host);
            if (down) fleet.recoverHost(record.host);
            auto placed = fleet.place(SimulatedPlacement{record.resource, record.tenant, record.host,
                                                  resource.value()->spec().requested,
                                                  record.priority, record.explanation});
            if (down) fleet.failHost(record.host, "panne persistée");
            if (!placed) throw StorageException("restore placement");
        }
    }

    void publish(const TenantId& tenant, std::string type, std::string subject,
                 std::string fields) {
        SimulationEvent event;
        event.at = clock.now();
        event.type = std::move(type);
        event.subject = std::move(subject);
        event.detail = detailFor(tenant, std::move(fields));
        event.sequence = ++sequence;
        auto saved = store.appendEvent(event, seed);
        if (!saved) throw StorageException("persist simulation event");
    }

    [[nodiscard]] Result<QuotaDecision> quotaFor(const TenantId& tenant,
                                                 const Capacity& additional) const {
        if (!billing) return QuotaDecision{QuotaDecisionKind::Within, "aucun quota configuré"};
        return billing->checkQuota(tenant, additional);
    }

    [[nodiscard]] Result<Capacity> usedCapacity(const TenantId& tenant) const {
        ResourceFilter filter;
        filter.limit = 1000;
        auto list = store.list(tenant, filter);
        Capacity used{};
        if (!list) return list.error();
        if (list.value().size() >= 1000)
            return Error{ErrorCode::Unavailable, "tenant scan bound reached"};
        for (const auto& resource : list.value()) {
            if (resource->spec().desired == DesiredState::Absent) continue;
            const ResourceKind kind = resource->kind();
            if (kind == ResourceKind::VirtualMachine || kind == ResourceKind::Container ||
                kind == ResourceKind::Volume) {
                const auto amount = resource->spec().requested;
                const auto max = std::numeric_limits<std::int64_t>::max();
                if (amount.isNegative() || used.cpuMilli > max - amount.cpuMilli ||
                    used.ramMiB > max - amount.ramMiB ||
                    used.storageMiB > max - amount.storageMiB)
                    return Error{ErrorCode::QuotaExceeded, "capacity overflow"};
                used = used + amount;
            }
        }
        return used;
    }

    Result<QuotaDecision> projectedQuota(const TenantId& tenant, const ResourceSpec& spec,
                                          bool additional = true) const {
        auto used = usedCapacity(tenant);
        if (!used) return used.error();
        const auto max = std::numeric_limits<std::int64_t>::max();
        const Capacity increment = additional ? spec.requested : Capacity{};
        if (used.value().cpuMilli > max - increment.cpuMilli ||
            used.value().ramMiB > max - increment.ramMiB ||
            used.value().storageMiB > max - increment.storageMiB)
            return Error{ErrorCode::QuotaExceeded, "capacity overflow"};
        const auto capacity = used.value() + increment;
        const auto* concrete = dynamic_cast<const core::billing::BillingEngine*>(billing);
        if (!concrete) return quotaFor(tenant, capacity);
        QuotaUsage usage;
        usage.cpuMilli = capacity.cpuMilli;
        usage.ramMiB = capacity.ramMiB;
        usage.storageMiB = capacity.storageMiB;
        ResourceFilter filter;
        filter.limit = 1000;
        auto rows = store.list(tenant, filter);
        if (!rows) return rows.error();
        if (rows.value().size() >= 1000)
            return Error{ErrorCode::Unavailable, "tenant scan bound reached"};
        for (const auto& row : rows.value()) {
            if (row->spec().desired == DesiredState::Absent) continue;
            if (row->kind() == ResourceKind::VirtualMachine) ++usage.vms;
            if (row->kind() == ResourceKind::Network) ++usage.networks;
        }
        if (additional && spec.kind == ResourceKind::VirtualMachine) ++usage.vms;
        if (additional && spec.kind == ResourceKind::Network) ++usage.networks;
        constexpr Tick year = 366LL * 24 * 3600 * 1000;
        auto invoice = billing->invoice(tenant, std::max<Tick>(0, clock.now() - year), clock.now());
        if (!invoice) return invoice.error();
        usage.spent = invoice.value().total;
        return concrete->checkUsageQuota(tenant, usage);
    }

    Result<std::optional<ResourceId>> retry(const TenantId& tenant, const ResourceSpec& spec,
                                           const std::string& key) {
        QSqlQuery query(database.db());
        auto prepared = database.prepare(query, QStringLiteral(
            "SELECT fingerprint,resource_id FROM idempotency_keys WHERE tenant_id=? AND key=?"));
        if (!prepared) return prepared.error();
        query.addBindValue(f1::idVariant(tenant));
        query.addBindValue(QString::fromStdString(key));
        if (!query.exec()) return f1::EngineDatabase::storageError(query.lastError(), "retry");
        if (!query.next()) return std::optional<ResourceId>{};
        if (query.value(0).toString().toStdString() != f1::ResourceStore::fingerprint(spec))
            return Error{ErrorCode::Conflict, "idempotency conflict"};
        return std::optional<ResourceId>(
            f1::idFromBytes<ResourceTag>(query.value(1).toByteArray()));
    }

    // Usage is quantized to whole simulated seconds. A state transition closes
    // the interval and discards its subsecond tail rather than billing that tail
    // later under the new observed state.
    Result<void> meterTenant(const TenantId& tenant, bool closeInterval = false) {
        auto time = persistTime();
        if (!time) return time.error();
        if (!meter) return {};
        ResourceFilter filter;
        filter.limit = 1000;
        auto rows = store.list(tenant, filter);
        if (!rows) return rows.error();
        if (rows.value().size() >= 1000)
            return Error{ErrorCode::Unavailable, "tenant scan bound reached"};
        for (const auto& row : rows.value()) {
            if (row->kind() != ResourceKind::VirtualMachine &&
                row->kind() != ResourceKind::Container && row->kind() != ResourceKind::Volume)
                continue;
            QSqlQuery read(database.db());
            auto prepared = database.prepare(read, QStringLiteral(
                "SELECT c.at,COALESCE(r.cpu,0) FROM adapter_meter_cursor c LEFT JOIN adapter_meter_remainder r ON c.tenant=r.tenant AND c.resource=r.resource WHERE c.tenant=? AND c.resource=?"));
            if (!prepared) return prepared.error();
            read.addBindValue(f1::idVariant(tenant));
            read.addBindValue(f1::idVariant(row->id()));
            if (!read.exec()) return f1::EngineDatabase::storageError(read.lastError(), "meter cursor");
            Tick start = row->status().since;
            std::int64_t remainder = 0;
            if (read.next()) {
                start = read.value(0).toLongLong();
                remainder = read.value(1).toLongLong();
            }
            read.finish();
            const Tick now = clock.now();
            if (start < 0 || now < start) return Error{ErrorCode::PreconditionFailed, "clock rewind"};
            const Tick seconds = (now - start) / 1000;
            if (!seconds && (!closeInterval || now == start)) continue;
            if (seconds > 86400) return Error{ErrorCode::InvalidArgument, "meter interval exceeds one day"};
            const auto capacity = row->spec().requested;
            if (capacity.isNegative() ||
                (seconds && (capacity.cpuMilli > (std::numeric_limits<std::int64_t>::max() - remainder) / seconds ||
                capacity.storageMiB > std::numeric_limits<std::int64_t>::max() / seconds)))
                return Error{ErrorCode::InvalidArgument, "usage overflow"};
            UsageEvent event;
            event.tenant = tenant;
            event.resource = row->id();
            event.periodStart = start;
            event.periodEnd = closeInterval ? now : start + seconds * 1000;
            event.templateName = row->spec().templateName.empty() ? "default" : row->spec().templateName;
            if (row->status().observed == ObservedState::Running) {
                const auto milliSeconds = capacity.cpuMilli * seconds + remainder;
                event.cpuSeconds = milliSeconds / 1000;
                remainder = milliSeconds % 1000;
            }
            if (row->status().observed != ObservedState::Absent)
                event.storageMiBSeconds = capacity.storageMiB * seconds;
            // IMeter errors propagate as storage exceptions; no invented traffic.
            if (auto* concrete = dynamic_cast<core::billing::Meter*>(meter)) {
                // A changed end after a crash conflicts rather than charging an
                // overlapping interval. Such conflicts require manual reconciliation.
                const auto key = tenant.toString() + ":" + row->id().toString() + ":" +
                                 std::to_string(start);
                auto recorded = concrete->recordOnce(key, event);
                if (!recorded) return recorded.error();
            } else {
                meter->record(event);
            }
            f1::Transaction transaction(database);
            QSqlQuery save(database.db());
            prepared = database.prepare(save, QStringLiteral(
                "INSERT OR REPLACE INTO adapter_meter_cursor(tenant,resource,at) VALUES(?,?,?)"));
            if (!prepared) return prepared.error();
            save.addBindValue(f1::idVariant(tenant));
            save.addBindValue(f1::idVariant(row->id()));
            save.addBindValue(QVariant::fromValue<qlonglong>(event.periodEnd));
            if (!save.exec()) return f1::EngineDatabase::storageError(save.lastError(), "save meter cursor");
            QSqlQuery rest(database.db());
            prepared = database.prepare(rest, QStringLiteral(
                "INSERT OR REPLACE INTO adapter_meter_remainder(tenant,resource,cpu) VALUES(?,?,?)"));
            if (!prepared) return prepared.error();
            rest.addBindValue(f1::idVariant(tenant));
            rest.addBindValue(f1::idVariant(row->id()));
            rest.addBindValue(QVariant::fromValue<qlonglong>(remainder));
            if (!rest.exec()) return f1::EngineDatabase::storageError(rest.lastError(), "save meter remainder");
            auto committed = transaction.commit();
            if (!committed) return committed.error();
        }
        return {};
    }

    Result<void> persistTime() {
        if (clock.now() < 0) return Error{ErrorCode::InvalidArgument, "negative clock"};
        QSqlQuery query(database.db());
        auto prepared = database.prepare(query, QStringLiteral(
            "INSERT INTO adapter_meta(id,last_tick) VALUES(1,?) ON CONFLICT(id) DO UPDATE SET last_tick=excluded.last_tick WHERE excluded.last_tick>=adapter_meta.last_tick"));
        if (!prepared) return prepared.error();
        query.addBindValue(QVariant::fromValue<qlonglong>(clock.now()));
        if (!query.exec()) return f1::EngineDatabase::storageError(query.lastError(), "persist clock");
        if (query.numRowsAffected() == 0) return Error{ErrorCode::PreconditionFailed, "clock rewind"};
        return {};
    }

    Result<void> installDeployment(const TenantId& tenant, const ResourceId& id,
                                   const ResourceSpec& spec, bool validateOnly = false,
                                   bool restoring = false) {
        f4::DeploymentConfig config;
        config.tenant = tenant;
        config.name = spec.name;
        config.templateName = spec.templateName;
        config.zone = spec.availabilityZone;
        config.revision = spec.image.empty() ? "v1" : spec.image;
        config.capacityPerReplica = spec.requested;
        const auto number = [&spec](const char* key, std::int64_t fallback,
                                    std::int64_t min, std::int64_t max) -> Result<std::int64_t> {
            const auto it = spec.tags.find(key);
            if (it == spec.tags.end()) return fallback;
            std::int64_t value{};
            const auto& text = it->second;
            const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
            if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() ||
                value < min || value > max)
                return Error{ErrorCode::InvalidArgument, "deployment numeric tag"};
            return value;
        };
        auto instances = number("instances", 1, 0, 100);
        auto min = number("min", 1, 0, 100);
        auto max = number("max", 4, 1, 100);
        auto up = number("upThreshold", 70, 1, 100);
        auto down = number("downThreshold", 30, 0, 99);
        auto cooldown = number("cooldownMs", 60000, 0, 86400000);
        auto delay = number("creationDelayMs", 1000, 0, 60000);
        auto timeout = number("healthTimeoutMs", 5000, 1, 60000);
        auto batch = number("batchSize", 1, 1, 100);
        if (!instances || !min || !max || !up || !down || !cooldown || !delay ||
            !timeout || !batch || min.value() > max.value() ||
            instances.value() < min.value() || instances.value() > max.value() ||
            down.value() >= up.value())
            return Error{ErrorCode::InvalidArgument, "deployment bounds"};
        config.desiredInstances = static_cast<std::size_t>(instances.value());
        config.minInstances = static_cast<std::size_t>(min.value());
        config.maxInstances = static_cast<std::size_t>(max.value());
        config.upThresholdPercent = static_cast<int>(up.value());
        config.downThresholdPercent = static_cast<int>(down.value());
        config.cooldownMs = cooldown.value();
        config.creationDelayMs = delay.value();
        config.healthTimeoutMs = timeout.value();
        config.rolloutBatchSize = static_cast<std::size_t>(batch.value());
        if (validateOnly) return {};
        Deployment item;
        item.tenant = tenant;
        item.spec = spec;
        item.clock = std::make_unique<ManualSimClock>(clock.now());
        item.ids = std::make_unique<ControllerIds>(ids);
        auto inserted = deployments.emplace(id, std::move(item));
        auto& installed = inserted.first->second;
        if (restoring) return replayController(id, config);
        auto saved = checkpoint(tenant, id, true);
        if (!saved) return saved.error();
        installed.uncertain = true;
        installed.controller = std::make_unique<f4::DeploymentController>(
            *installed.ids, *installed.clock, nullptr, config);
        saved = appendControllerInput(tenant, id, clock.now(), "construct",
                                      serializeControllerConfig(config), installed.ids->tape());
        if (!saved) return saved.error();
        saved = checkpoint(tenant, id, false);
        if (!saved) return saved.error();
        installed.uncertain = false;
        auto desired = controllerInput(id, "desired", std::to_string(static_cast<int>(spec.desired)));
        if (!desired) return desired.error();
        return {};
    }

    void restoreControllers() {
        QSqlQuery rows(database.db());
        if (!rows.prepare(QStringLiteral("SELECT tenant_id,id FROM resources WHERE kind=? LIMIT 1001")))
            throw StorageException("controller registry");
        rows.addBindValue(static_cast<int>(ResourceKind::Deployment));
        if (!rows.exec()) throw StorageException("controller registry");
        std::vector<std::pair<TenantId, ResourceId>> registry;
        while (rows.next()) {
            if (registry.size() >= 1000) throw StorageException("controller registry bound");
            registry.emplace_back(f1::idFromBytes<TenantTag>(rows.value(0).toByteArray()),
                                  f1::idFromBytes<ResourceTag>(rows.value(1).toByteArray()));
        }
        rows.finish();
        for (const auto& [tenant, id] : registry) {
            auto row = store.get(tenant, id);
            if (!row) throw StorageException("controller resource");
            auto restored = installDeployment(tenant, id, row.value()->spec(), false, true);
            if (!restored) {
                auto found = deployments.find(id);
                if (found == deployments.end()) {
                    Deployment failed;
                    failed.tenant = tenant;
                    failed.spec = row.value()->spec();
                    failed.uncertain = true;
                    deployments.emplace(id, std::move(failed));
                } else {
                    found->second.uncertain = true;
                    found->second.failure = restored.error().detail;
                }
            }
        }
    }

    Result<void> replayController(const ResourceId& id, const f4::DeploymentConfig& config) {
        auto& item = deployments.at(id);
        QSqlQuery state(database.db());
        auto prepared = database.prepare(state, QStringLiteral(
            "SELECT uncertain FROM adapter_deployment_state WHERE tenant=? AND resource=?"));
        if (!prepared) return prepared.error();
        state.addBindValue(f1::idVariant(item.tenant));
        state.addBindValue(f1::idVariant(id));
        if (!state.exec()) return Error{ErrorCode::StorageFailure, "controller state"};
        if (!state.next() || state.value(0).toInt() != 0)
            return Error{ErrorCode::PreconditionFailed, "legacy or uncertain controller requires migration"};
        state.finish();
        QSqlQuery inputs(database.db());
        prepared = database.prepare(inputs, QStringLiteral(
            "SELECT ordinal,at,kind,payload FROM adapter_controller_input WHERE tenant=? AND resource=? ORDER BY ordinal LIMIT 1000001"));
        if (!prepared) return prepared.error();
        inputs.addBindValue(f1::idVariant(item.tenant));
        inputs.addBindValue(f1::idVariant(id));
        if (!inputs.exec()) return Error{ErrorCode::StorageFailure, "controller journal"};
        qlonglong expected = 0;
        Tick previous = 0;
        while (inputs.next()) {
            const auto ordinal = inputs.value(0).toLongLong();
            const Tick at = inputs.value(1).toLongLong();
            const auto kind = inputs.value(2).toString().toStdString();
            const auto payload = inputs.value(3).toString().toStdString();
            if (ordinal != expected || expected >= 1000000 || at < previous ||
                payload.size() > 65536)
                return Error{ErrorCode::StorageFailure, "controller journal invariant"};
            QSqlQuery tape(database.db());
            prepared = database.prepare(tape, QStringLiteral(
                "SELECT position,generated FROM adapter_controller_id WHERE tenant=? AND resource=? AND ordinal=? ORDER BY position"));
            if (!prepared) return prepared.error();
            tape.addBindValue(f1::idVariant(item.tenant));
            tape.addBindValue(f1::idVariant(id));
            tape.addBindValue(ordinal);
            if (!tape.exec()) return Error{ErrorCode::StorageFailure, "controller tape"};
            std::vector<StrongId<OpaqueTag>> generated;
            while (tape.next()) {
                const auto bytes = tape.value(1).toByteArray();
                if (generated.size() >= 200 || tape.value(0).toULongLong() != generated.size() ||
                    bytes.size() != 16)
                    return Error{ErrorCode::StorageFailure, "controller tape invariant"};
                generated.push_back(f1::idFromBytes<OpaqueTag>(bytes));
            }
            item.clock->set(at);
            item.ids->replay(std::move(generated));
            try {
                if (ordinal == 0) {
                    if (kind != "construct")
                        return Error{ErrorCode::StorageFailure, "controller journal constructor"};
                    f4::DeploymentConfig restoredConfig = config;
                    if (!deserializeControllerConfig(payload, restoredConfig))
                        return Error{ErrorCode::StorageFailure, "controller journal config"};
                    item.controller = std::make_unique<f4::DeploymentController>(
                        *item.ids, *item.clock, nullptr, restoredConfig);
                } else {
                    auto applied = dispatch(item, kind, payload);
                    if (!applied) return applied.error();
                }
            } catch (const StorageException&) {
                return Error{ErrorCode::StorageFailure, "controller replay tape"};
            }
            if (!item.ids->consumed())
                return Error{ErrorCode::StorageFailure,
                             "controller surplus identifiers at ordinal " +
                                 std::to_string(ordinal) + " (" + kind + ") used " +
                                 std::to_string(item.ids->consumedCount()) + " of " +
                                 std::to_string(item.ids->tape().size())};
            previous = at;
            ++expected;
        }
        if (!expected) return Error{ErrorCode::PreconditionFailed, "legacy controller has no replay journal"};
        clock.set(std::max(clock.now(), previous));
        QSqlQuery mappings(database.db());
        prepared = database.prepare(mappings, QStringLiteral(
            "SELECT replica,resource FROM adapter_controller_mapping WHERE tenant=? AND deployment=?"));
        if (!prepared) return prepared.error();
        mappings.addBindValue(f1::idVariant(item.tenant));
        mappings.addBindValue(f1::idVariant(id));
        if (!mappings.exec()) return Error{ErrorCode::StorageFailure, "controller mappings"};
        while (mappings.next()) {
            if (item.materialized.size() >= 1000)
                return Error{ErrorCode::Unavailable, "controller mapping bound"};
            const auto replica = f1::idFromBytes<ResourceTag>(mappings.value(0).toByteArray());
            const auto resource = f1::idFromBytes<ResourceTag>(mappings.value(1).toByteArray());
            auto row = store.get(item.tenant, resource);
            if (!row || row.value()->kind() != ResourceKind::VirtualMachine ||
                row.value()->tags().find("nimbus/deployment") == row.value()->tags().end() ||
                row.value()->tags().at("nimbus/deployment") != id.toString())
                return Error{ErrorCode::StorageFailure, "controller mapping tenant or parent"};
            item.materialized.emplace(replica, resource);
        }
        QSqlQuery pending(database.db());
        prepared = database.prepare(pending, QStringLiteral(
            "SELECT pending FROM adapter_controller_projection WHERE tenant=? AND resource=?"));
        if (!prepared) return prepared.error();
        pending.addBindValue(f1::idVariant(item.tenant));
        pending.addBindValue(f1::idVariant(id));
        if (!pending.exec() || !pending.next())
            return Error{ErrorCode::StorageFailure, "controller projection missing"};
        item.pending = pending.value(0).toInt() != 0;
        return {};
    }

    Result<void> projectionState(const ResourceId& id, bool pending) {
        auto& item = deployments.at(id);
        QSqlQuery query(database.db());
        auto prepared = database.prepare(query, QStringLiteral(
            "INSERT OR REPLACE INTO adapter_controller_projection(tenant,resource,pending) VALUES(?,?,?)"));
        if (!prepared) return prepared.error();
        query.addBindValue(f1::idVariant(item.tenant));
        query.addBindValue(f1::idVariant(id));
        query.addBindValue(pending ? 1 : 0);
        if (!query.exec())
            return f1::EngineDatabase::storageError(query.lastError(), "controller projection");
        item.pending = pending;
        return {};
    }

    Result<void> dispatch(Deployment& item, const std::string& kind,
                          const std::string& payload) {
        if (kind == "revision") return item.controller->requestRevision(payload);
        if (kind == "tick") {
            if (!payload.empty()) return Error{ErrorCode::StorageFailure, "tick payload"};
            item.controller->reconcile();
            return {};
        }
        if (kind == "healthy" || kind == "unhealthy") {
            const auto replica = ResourceId::fromString(payload);
            if (!replica.isValid()) return Error{ErrorCode::StorageFailure, "health identifier"};
            if (kind == "healthy") item.controller->markReplicaHealthy(replica);
            else item.controller->markReplicaUnhealthy(replica);
            return {};
        }
        int value = 0;
        const auto parsed = std::from_chars(payload.data(), payload.data() + payload.size(), value);
        if (parsed.ec != std::errc{} || parsed.ptr != payload.data() + payload.size())
            return Error{ErrorCode::StorageFailure, "controller numeric input"};
        if (kind == "load" && value >= 0 && value <= 100) {
            item.controller->observeLoad(value);
            return {};
        }
        if (kind == "desired" &&
            (value == static_cast<int>(DesiredState::Running) ||
             value == static_cast<int>(DesiredState::Present) ||
             value == static_cast<int>(DesiredState::Stopped) ||
             value == static_cast<int>(DesiredState::Absent)))
            return item.controller->setDesiredState(static_cast<DesiredState>(value));
        return Error{ErrorCode::StorageFailure, "unknown controller input"};
    }

    Result<void> controllerInput(const ResourceId& id, const std::string& kind,
                                 const std::string& payload) {
        auto& item = deployments.at(id);
        if (item.uncertain)
            return Error{ErrorCode::PreconditionFailed, "controller journal uncertain"};
        if (clock.now() < item.clock->now())
            return Error{ErrorCode::PreconditionFailed, "controller clock rewind"};
        QSqlQuery bounds(database.db());
        auto prepared = database.prepare(bounds, QStringLiteral(
            "SELECT COUNT(*),COALESCE(SUM(CASE WHEN tenant=? AND resource=? THEN 1 ELSE 0 END),0) FROM adapter_controller_input"));
        if (!prepared) return prepared.error();
        bounds.addBindValue(f1::idVariant(item.tenant));
        bounds.addBindValue(f1::idVariant(id));
        if (!bounds.exec() || !bounds.next())
            return Error{ErrorCode::StorageFailure, "controller journal bounds"};
        if (bounds.value(0).toLongLong() >= 2000000 || bounds.value(1).toLongLong() >= 1000000)
            return Error{ErrorCode::Unavailable, "controller journal bound"};
        bounds.finish();
        auto saved = checkpoint(item.tenant, id, true);
        if (!saved) return saved.error();
        item.uncertain = true;
        item.clock->set(clock.now());
        item.ids->record();
        auto applied = dispatch(item, kind, payload);
        // Refused F4 commands are side-effect free. Keep the clean prefix.
        if (!applied) {
            saved = checkpoint(item.tenant, id, false);
            if (!saved) return saved.error();
            item.uncertain = false;
            return applied.error();
        }
        // Persist the input, tape, projection marker and clean-prefix marker
        // atomically, before any resource side effect.
        saved = appendControllerInput(item.tenant, id, clock.now(), kind, payload,
                                      item.ids->tape());
        if (!saved) return saved.error();
        item.uncertain = false;
        item.pending = true;
        return {};
    }

    Result<void> checkpoint(const TenantId& tenant, const ResourceId& id, bool uncertain) {
        QSqlQuery query(database.db());
        auto prepared = database.prepare(query, QStringLiteral(
            "INSERT OR REPLACE INTO adapter_deployment_state(tenant,resource,uncertain) VALUES(?,?,?)"));
        if (!prepared) return prepared.error();
        query.addBindValue(f1::idVariant(tenant));
        query.addBindValue(f1::idVariant(id));
        query.addBindValue(uncertain ? 1 : 0);
        if (!query.exec()) return f1::EngineDatabase::storageError(query.lastError(), "controller checkpoint");
        return {};
    }

    // Called only after uncertain=1 has been committed independently. This
    // transaction contains the pure F4 input and its generated IDs, not F1
    // materialization (ResourceStore owns its own transactions).
    Result<void> appendControllerInput(
        const TenantId& tenant, const ResourceId& deployment, Tick at,
        const std::string& kind, const std::string& payload,
        const std::vector<StrongId<OpaqueTag>>& generated) {
        if (!tenant.isValid() || !deployment.isValid() || at < 0 ||
            kind.empty() || kind.size() > 32 || payload.size() > 65536 ||
            generated.size() > 200)
            return Error{ErrorCode::InvalidArgument, "controller journal bounds"};
        f1::Transaction transaction(database);
        QSqlQuery sequenceQuery(database.db());
        auto prepared = database.prepare(sequenceQuery, QStringLiteral(
            "SELECT COALESCE(MAX(ordinal)+1,0) FROM adapter_controller_input WHERE tenant=? AND resource=?"));
        if (!prepared) return prepared.error();
        sequenceQuery.addBindValue(f1::idVariant(tenant));
        sequenceQuery.addBindValue(f1::idVariant(deployment));
        if (!sequenceQuery.exec() || !sequenceQuery.next())
            return Error{ErrorCode::StorageFailure, "controller journal sequence"};
        const auto ordinal = sequenceQuery.value(0).toLongLong();
        if (ordinal < 0 || ordinal >= 1000000)
            return Error{ErrorCode::Unavailable, "controller journal bound"};
        sequenceQuery.finish();
        QSqlQuery input(database.db());
        prepared = database.prepare(input, QStringLiteral(
            "INSERT INTO adapter_controller_input(tenant,resource,ordinal,at,kind,payload) VALUES(?,?,?,?,?,?)"));
        if (!prepared) return prepared.error();
        input.addBindValue(f1::idVariant(tenant));
        input.addBindValue(f1::idVariant(deployment));
        input.addBindValue(ordinal);
        input.addBindValue(QVariant::fromValue<qlonglong>(at));
        input.addBindValue(QString::fromStdString(kind));
        input.addBindValue(QString::fromStdString(payload));
        if (!input.exec())
            return f1::EngineDatabase::storageError(input.lastError(), "controller journal input");
        for (std::size_t index = 0; index < generated.size(); ++index) {
            if (!generated[index].isValid())
                return Error{ErrorCode::StorageFailure, "controller generated identifier"};
            QSqlQuery identifier(database.db());
            prepared = database.prepare(identifier, QStringLiteral(
                "INSERT INTO adapter_controller_id(tenant,resource,ordinal,position,generated) VALUES(?,?,?,?,?)"));
            if (!prepared) return prepared.error();
            identifier.addBindValue(f1::idVariant(tenant));
            identifier.addBindValue(f1::idVariant(deployment));
            identifier.addBindValue(ordinal);
            identifier.addBindValue(QVariant::fromValue<qlonglong>(
                static_cast<qlonglong>(index)));
            identifier.addBindValue(f1::idVariant(generated[index]));
            if (!identifier.exec())
                return f1::EngineDatabase::storageError(identifier.lastError(), "controller journal identifier");
        }
        auto saved = checkpoint(tenant, deployment, false);
        if (!saved) return saved.error();
        QSqlQuery projection(database.db());
        prepared = database.prepare(projection, QStringLiteral(
            "INSERT OR REPLACE INTO adapter_controller_projection(tenant,resource,pending) VALUES(?,?,1)"));
        if (!prepared) return prepared.error();
        projection.addBindValue(f1::idVariant(tenant));
        projection.addBindValue(f1::idVariant(deployment));
        if (!projection.exec())
            return f1::EngineDatabase::storageError(projection.lastError(), "controller projection journal");
        return transaction.commit();
    }

    [[nodiscard]] PlacementRequest requestFor(const TenantId& tenant, const ResourceId& id,
                                              const ResourceSpec& spec, int priority) const {
        PlacementRequest request;
        request.tenant = tenant;
        for (const auto& [key, value] : spec.tags) {
            if (key == "nimbus/project") request.project = ProjectId::fromString(value);
        }
        request.resource = id;
        request.required = spec.requested;
        request.preferredZone = spec.availabilityZone;
        request.affinity = spec.affinity;
        request.antiAffinity = spec.antiAffinity;
        request.priority = priority;
        request.at = clock.now();
        return request;
    }

    [[nodiscard]] Result<PlacementDecision> place(const PlacementRequest& request) const {
        // The scheduler itself applies the real F10 quota gate through the
        // injected IBillingEngine and explains every refusal.
        return scheduler.place(request, fleet.hosts());
    }
};

RealCloudEngine::RealCloudEngine(const QString& path, ISimClock& clock,
                                 IIdGenerator& ids, const IBillingEngine* billing,
                                 IMeter* meter, IAuditLog* audit, std::uint64_t seed)
    : d_(std::make_unique<Impl>(path, clock, ids, billing, meter, audit, seed)) {}

// ---------------------------------------------------------------------------
// ICloudEngine
// ---------------------------------------------------------------------------

Result<std::vector<ResourceSnapshot>> RealCloudEngine::listResources(
    const AuthContext& context, const ResourceFilter& filter) const {
    if (!authenticated(context)) return Error{ErrorCode::Unauthenticated, ""};
    auto rows = d_->store.list(context.tenant, filter);
    if (!rows) return rows.error();
    std::vector<ResourceSnapshot> out;
    out.reserve(rows.value().size());
    for (const auto& resource : rows.value()) {
        if (resource->tenantId() != context.tenant) continue;
        out.push_back(toSnapshot(*resource, d_->fleet.hostOf(resource->id())));
    }
    return out;
}

Result<ResourceSnapshot> RealCloudEngine::getResource(const AuthContext& context,
                                                      const ResourceId& id) const {
    if (!authenticated(context)) return Error{ErrorCode::Unauthenticated, ""};
    auto row = d_->store.get(context.tenant, id);
    if (!row) return Error{row.code() == ErrorCode::NotFound ? ErrorCode::NotFound
                                                             : row.code(), ""};
    if (row.value()->tenantId() != context.tenant) return Error{ErrorCode::NotFound, ""};
    return toSnapshot(*row.value(), d_->fleet.hostOf(id));
}

Result<ResourceId> RealCloudEngine::createResource(const AuthContext& context,
                                                   const ResourceSpec& spec,
                                                   const std::string& idempotencyKey) {
    return createResourceImpl(context, spec, idempotencyKey, nullptr, nullptr);
}

Result<ResourceId> RealCloudEngine::createResourceImpl(
    const AuthContext& context, const ResourceSpec& spec, const std::string& idempotencyKey,
    const ResourceId* deployment, const ResourceId* replica) {
    if (!authenticated(context)) return Error{ErrorCode::Unauthenticated, ""};
    if (!context.tenant.isValid() || spec.name.empty() || spec.requested.isNegative() ||
        idempotencyKey.empty() || idempotencyKey.size() > 256) {
        return Error{ErrorCode::InvalidArgument, ""};
    }
    auto constraints = d_->validatePlacement(context, spec.affinity, spec.antiAffinity, spec.priority);
    if (!constraints) return constraints.error();
    if (spec.kind != ResourceKind::VirtualMachine && spec.kind != ResourceKind::Container &&
        (!spec.affinity.empty() || !spec.antiAffinity.empty() || spec.priority != 0))
        return Error{ErrorCode::InvalidArgument, "placement fields require a machine"};
    const auto groupTag = spec.tags.find("nimbus/securityGroup");
    if (groupTag != spec.tags.end()) {
        const auto groupId = ResourceId::fromString(groupTag->second);
        if (spec.kind != ResourceKind::VirtualMachine || !groupId.isValid() ||
            groupTag->second != groupId.toString())
            return Error{ErrorCode::InvalidArgument, "security group attachment"};
        auto group = d_->loadSecurityGroup(context.tenant, groupId);
        if (!group) return group.error();
    }
    auto retry = d_->retry(context.tenant, spec, idempotencyKey);
    if (!retry) return retry.error();
    if (retry.value() && !deployment) return *retry.value();
    if (retry.value() && deployment) {
        auto existing = d_->store.get(context.tenant, *retry.value());
        if (!existing || existing.value()->kind() != ResourceKind::VirtualMachine ||
            f1::ResourceStore::fingerprint(existing.value()->spec()) != f1::ResourceStore::fingerprint(spec))
            return Error{ErrorCode::StorageFailure, "controller resource invariant"};
    }
    auto metered = d_->meterTenant(context.tenant);
    if (!metered) return metered.error();
    // F10 quota gate, using cumulative tenant consumption, before any effect.
    auto consumption = d_->usedCapacity(context.tenant);
    if (!consumption) return consumption.error();
    const Capacity used = consumption.value();
    if (used.cpuMilli > std::numeric_limits<std::int64_t>::max() - spec.requested.cpuMilli ||
        used.ramMiB > std::numeric_limits<std::int64_t>::max() - spec.requested.ramMiB ||
        used.storageMiB > std::numeric_limits<std::int64_t>::max() - spec.requested.storageMiB) {
        return Error{ErrorCode::QuotaExceeded, "débordement de quota"};
    }
    auto quota = d_->projectedQuota(context.tenant, spec, !retry.value().has_value());
    if (!quota) return quota.error();
    if (quota.value().kind == QuotaDecisionKind::HardLimit) {
        d_->publish(context.tenant, "quota.refused", spec.name,
                    "{\"reason\":\"" + jsonEscaped(quota.value().explanation) + "\"}");
        return Error{ErrorCode::QuotaExceeded, quota.value().explanation};
    }
    if (spec.kind == ResourceKind::VirtualMachine || spec.kind == ResourceKind::Container) {
        auto admission = d_->place(d_->requestFor(context.tenant, ResourceId{}, spec, spec.priority));
        if (!admission) return admission.error();
        if (!admission.value().placed || !admission.value().host)
            return Error{ErrorCode::QuotaExceeded, admission.value().explanation};
    }
    if (spec.kind == ResourceKind::Network) {
        const auto tag = spec.tags.find("nimbus/cidr");
        if (tag == spec.tags.end()) return Error{ErrorCode::InvalidArgument, "missing CIDR"};
        auto cidr = f2::Cidr::parse(tag->second);
        if (!cidr) return cidr.error();
        QSqlQuery query(d_->database.db());
        auto prepared = d_->database.prepare(query, QStringLiteral(
            "SELECT cidr FROM networks WHERE tenant_id=?"));
        if (!prepared) return prepared.error();
        query.addBindValue(f1::idVariant(context.tenant));
        if (!query.exec()) return f1::EngineDatabase::storageError(query.lastError(), "network admission");
        while (query.next()) {
            auto existing = f2::Cidr::parse(query.value(0).toString().toStdString());
            if (!existing) return Error{ErrorCode::StorageFailure, "stored CIDR"};
            if (existing.value().overlaps(cidr.value()))
                return Error{ErrorCode::Conflict, "CIDR overlaps"};
        }
    }

    if (spec.kind == ResourceKind::Deployment) {
        auto validated = d_->installDeployment(context.tenant, ResourceId{}, spec, true);
        if (!validated) return validated.error();
    }
    auto created = retry.value() ? Result<ResourceId>(*retry.value()) :
                                  d_->store.create(context.tenant, spec, idempotencyKey);
    if (!created) return created.error();
    const ResourceId id = created.value();
    if (deployment && replica) {
        QSqlQuery mapping(d_->database.db());
        auto prepared = d_->database.prepare(mapping, QStringLiteral(
            "INSERT INTO adapter_controller_mapping(tenant,deployment,replica,resource) VALUES(?,?,?,?) ON CONFLICT(tenant,deployment,replica) DO NOTHING"));
        if (!prepared) return prepared.error();
        mapping.addBindValue(f1::idVariant(context.tenant));
        mapping.addBindValue(f1::idVariant(*deployment));
        mapping.addBindValue(f1::idVariant(*replica));
        mapping.addBindValue(f1::idVariant(id));
        if (!mapping.exec())
            return f1::EngineDatabase::storageError(mapping.lastError(), "controller materialization");
        auto& materialized = d_->deployments.at(*deployment).materialized;
        const auto inserted = materialized.emplace(*replica, id);
        if (!inserted.second && inserted.first->second != id)
            return Error{ErrorCode::StorageFailure, "controller mapping conflict"};
    }
    if (spec.kind == ResourceKind::Deployment) {
        auto installed = d_->installDeployment(context.tenant, id, spec);
        if (!installed) return installed.error();
        return id;
    }
    if (spec.kind == ResourceKind::Network) {
        const auto cidr = spec.tags.find("nimbus/cidr");
        if (cidr == spec.tags.end()) return Error{ErrorCode::InvalidArgument, "missing CIDR"};
        auto configured = configureNetwork(context, id, cidr->second);
        if (!configured) return configured.error();
        return id;
    }
    if (spec.kind != ResourceKind::VirtualMachine && spec.kind != ResourceKind::Container)
        return id;
    // The store is idempotent by key. A retry after an interrupted audit must
    // never place twice or meter twice: an existing placement ends the call.
    const auto placements = d_->store.placements();
    if (!placements) return placements.error();
    {
        const bool already = std::any_of(placements.value().begin(), placements.value().end(),
                                         [&id](const f1::PlacementRecord& p) {
                                             return p.resource == id;
                                         });
        if (already) return id;
    }

    const auto request = d_->requestFor(context.tenant, id, spec, spec.priority);
    auto decision = d_->place(request);
    if (!decision) {
        (void)d_->store.updateStatus(context.tenant, id,
                                     ResourceStatus{ObservedState::Failed, d_->clock.now(),
                                                    "placement impossible", std::nullopt, {}});
        d_->publish(context.tenant, "placement.refused", spec.name,
                    "{\"reason\":\"" + jsonEscaped(decision.error().detail) + "\"}");
        return decision.error();
    }
    if (!decision.value().placed || !decision.value().host.has_value()) {
        (void)d_->store.updateStatus(context.tenant, id,
                                     ResourceStatus{ObservedState::Pending, d_->clock.now(),
                                                    decision.value().explanation, std::nullopt, {}});
        d_->publish(context.tenant, "placement.refused", spec.name,
                    "{\"reason\":\"" + jsonEscaped(decision.value().explanation) + "\"}");
        return Error{ErrorCode::QuotaExceeded, decision.value().explanation};
    }
    const HostId host = *decision.value().host;
    auto reserved = d_->fleet.place(
        SimulatedPlacement{id, context.tenant, host, spec.requested, spec.priority, spec.name});
    if (!reserved) return reserved.error();
    auto placed = d_->store.place(f1::PlacementRecord{id, context.tenant, host,
                                                       decision.value().strategy,
                                                       decision.value().explanation,
                                                       spec.priority, d_->clock.now()});
    if (!placed) return placed.error();
    auto status = d_->store.updateStatus(
        context.tenant, id,
        ResourceStatus{ObservedState::Running, d_->clock.now(), "placée sur " + host.toString(),
                       host, {}});
    if (!status) return status.error();

    if (quota.value().kind == QuotaDecisionKind::SoftLimit) {
        d_->publish(context.tenant, "quota.soft", spec.name,
                    "{\"reason\":\"" + jsonEscaped(quota.value().explanation) + "\"}");
    }
    d_->publish(context.tenant, "placement.decided", id.toString(),
                "{\"host\":\"" + jsonEscaped(host.toString()) + "\",\"template\":\"" +
                    jsonEscaped(spec.templateName) + "\",\"strategy\":\"" +
                    jsonEscaped(decision.value().strategy) + "\"}");
    return id;
}

Result<void> RealCloudEngine::setDesiredState(const AuthContext& context, const ResourceId& id,
                                              DesiredState desired) {
    if (!authenticated(context)) return Error{ErrorCode::Unauthenticated, ""};
    if (desired == DesiredState::Unspecified) return Error{ErrorCode::InvalidArgument, ""};
    auto metered = d_->meterTenant(context.tenant, true);
    if (!metered) return metered.error();
    auto row = d_->store.get(context.tenant, id);
    if (!row) return Error{row.code(), ""};
    if (row.value()->tenantId() != context.tenant) return Error{ErrorCode::NotFound, ""};
    const ResourceSpec spec = row.value()->spec();
    if (spec.kind == ResourceKind::Deployment) {
        auto view = deploymentSnapshot(context, id);
        if (!view) return view.error();
        if (d_->deployments.at(id).pending) {
            auto projected = projectDeployment(context, id);
            if (!projected) return projected.error();
        }
        auto changed = d_->controllerInput(id, "desired", std::to_string(static_cast<int>(desired)));
        if (!changed) return changed.error();
        auto saved = d_->store.setDesired(context.tenant, id, desired);
        if (!saved) return saved.error();
        return tick(context);
    }
    const bool activating = desired == DesiredState::Running || desired == DesiredState::Present;
    const bool compute = spec.kind == ResourceKind::VirtualMachine ||
                         spec.kind == ResourceKind::Container;
    std::optional<PlacementDecision> admission;
    if (activating) {
        auto quota = d_->projectedQuota(context.tenant, spec,
                                       spec.desired == DesiredState::Absent);
        if (!quota) return quota.error();
        if (quota.value().kind == QuotaDecisionKind::HardLimit)
            return Error{ErrorCode::QuotaExceeded, quota.value().explanation};
        if (compute && !d_->fleet.hostOf(id)) {
            auto decision = d_->place(d_->requestFor(context.tenant, id, spec, spec.priority));
            if (!decision) return decision.error();
            if (!decision.value().placed || !decision.value().host)
                return Error{ErrorCode::QuotaExceeded, decision.value().explanation};
            admission = decision.value();
        }
    }
    auto changed = d_->store.setDesired(context.tenant, id, desired);
    if (!changed) return changed.error();

    if (desired == DesiredState::Absent || desired == DesiredState::Stopped) {
        d_->fleet.unplace(id);
        auto unplaced = d_->store.unplace(context.tenant, id);
        if (!unplaced) return unplaced.error();
        const ObservedState observed =
            desired == DesiredState::Absent ? ObservedState::Absent : ObservedState::Stopped;
        auto status = d_->store.updateStatus(
            context.tenant, id, ResourceStatus{observed, d_->clock.now(), "état désiré appliqué",
                                               std::nullopt, {}});
        if (!status) return status.error();
    } else if (!compute) {
        auto status = d_->store.updateStatus(context.tenant, id,
            ResourceStatus{ObservedState::Running, d_->clock.now(), "état désiré appliqué",
                           std::nullopt, {}});
        if (!status) return status.error();
    } else if (admission) {
        const HostId host = *admission->host;
        auto reserved = d_->fleet.place(SimulatedPlacement{id, context.tenant, host,
                                                            spec.requested, spec.priority,
                                                            spec.name});
        if (!reserved) return reserved.error();
        auto placed = d_->store.place(f1::PlacementRecord{id, context.tenant, host,
                                                           admission->strategy,
                                                           admission->explanation,
                                                           spec.priority, d_->clock.now()});
        if (!placed) return placed.error();
        auto status = d_->store.updateStatus(
            context.tenant, id, ResourceStatus{ObservedState::Running, d_->clock.now(),
                                               "redémarrée sur " + host.toString(), host, {}});
        if (!status) return status.error();
    }
    d_->publish(context.tenant, "desired.changed", id.toString(),
                "{\"desired\":" + std::to_string(int(desired)) + "}");
    return {};
}

Result<PlacementDecision> RealCloudEngine::previewPlacement(const AuthContext& context,
                                                            const PlacementRequest& request) const {
    if (!authenticated(context)) return Error{ErrorCode::Unauthenticated, ""};
    if (request.tenant != context.tenant || !request.tenant.isValid() ||
        request.required.isNegative()) {
        return Error{ErrorCode::Forbidden, ""};
    }
    auto constraints = d_->validatePlacement(context, request.affinity, request.antiAffinity, request.priority);
    if (!constraints) return constraints.error();
    return d_->scheduler.place(request, d_->fleet.hosts());
}

Result<void> RealCloudEngine::configureSecurityGroup(
    const AuthContext& context, const ResourceId& id, const std::vector<SecurityGroupRule>& rules) {
    auto row = getResource(context, id);
    if (!row) return row.error();
    if (row.value().kind != ResourceKind::SecurityGroup ||
        row.value().desired == DesiredState::Absent || rules.size() > 64)
        return Error{ErrorCode::InvalidArgument, "security group bounds or kind"};
    f2::SecurityGroup group;
    for (const auto& rule : rules) {
        if (rule.cidr.size() > 32 || rule.protocol.size() > 4)
            return Error{ErrorCode::InvalidArgument, "rule bounds"};
        auto added = group.addRule(rule);
        if (!added) return added.error();
    }
    f1::Transaction transaction(d_->database);
    QSqlQuery remove(d_->database.db());
    auto prepared = d_->database.prepare(remove, QStringLiteral(
        "DELETE FROM security_group_rules WHERE group_id=? AND EXISTS "
        "(SELECT 1 FROM security_groups g WHERE g.resource_id=security_group_rules.group_id AND g.tenant_id=?)"));
    if (!prepared) return prepared.error();
    remove.addBindValue(f1::idVariant(id));
    remove.addBindValue(f1::idVariant(context.tenant));
    if (!remove.exec()) return Error{ErrorCode::StorageFailure, "replace security group rules"};
    for (const auto& rule : rules) {
        QSqlQuery insert(d_->database.db());
        prepared = d_->database.prepare(insert, QStringLiteral(
            "INSERT INTO security_group_rules(group_id,ingress,protocol,port_from,port_to,cidr,stateful) "
            "SELECT resource_id,?,?,?,?,?,? FROM security_groups WHERE tenant_id=? AND resource_id=?"));
        if (!prepared) return prepared.error();
        insert.addBindValue(int(rule.ingress));
        insert.addBindValue(QString::fromStdString(rule.protocol));
        insert.addBindValue(int(rule.portFrom)); insert.addBindValue(int(rule.portTo));
        insert.addBindValue(QString::fromStdString(rule.cidr));
        insert.addBindValue(int(rule.stateful));
        insert.addBindValue(f1::idVariant(context.tenant));
        insert.addBindValue(f1::idVariant(id));
        if (!insert.exec() || insert.numRowsAffected() != 1)
            return Error{ErrorCode::StorageFailure, "save security group rule"};
    }
    auto committed = transaction.commit();
    if (!committed) return committed.error();
    for (auto it = d_->securityGroups.begin(); it != d_->securityGroups.end();) {
        if (it->second.group == id) it = d_->securityGroups.erase(it);
        else ++it;
    }
    return {};
}

Result<bool> RealCloudEngine::evaluateSecurityGroup(
    const AuthContext& context, const ResourceId& id, bool ingress,
    const std::string& protocol, int port, const std::string& remote) {
    auto row = getResource(context, id);
    if (!row) return row.error();
    return d_->traffic(context,id,id,ingress,protocol,port,remote);
}

Result<bool> RealCloudEngine::evaluateResourceTraffic(
    const AuthContext& context, const ResourceId& id, bool ingress,
    const std::string& protocol, int port, const std::string& remote) {
    auto row = getResource(context,id);
    if (!row) return row.error();
    if (row.value().kind != ResourceKind::VirtualMachine ||
        row.value().desired == DesiredState::Absent)
        return Error{ErrorCode::InvalidArgument, "traffic requires an active VM"};
    const auto tag = row.value().tags.find("nimbus/securityGroup");
    if (tag == row.value().tags.end())
        return Error{ErrorCode::PreconditionFailed, "VM has no security group"};
    const auto groupId = ResourceId::fromString(tag->second);
    if (!groupId.isValid() || tag->second != groupId.toString())
        return Error{ErrorCode::StorageFailure, "invalid stored security group attachment"};
    return d_->traffic(context,groupId,id,ingress,protocol,port,remote);
}

Result<ConsoleSnapshot> RealCloudEngine::snapshot(const AuthContext& context) const {
    if (!authenticated(context)) return Error{ErrorCode::Unauthenticated, ""};
    ConsoleSnapshot out;
    out.at = d_->clock.now();
    out.focusedTenant = context.tenant;
    ResourceFilter all;
    all.limit = 1000;
    auto rows = d_->store.list(context.tenant, all);
    if (!rows) return rows.error();
    if (rows.value().size() >= 1000) return Error{ErrorCode::Unavailable, "tenant scan bound"};
    for (const auto& resource : rows.value()) {
        if (resource->tenantId() == context.tenant) {
            out.resources.push_back(toSnapshot(*resource, d_->fleet.hostOf(resource->id())));
        }
    }
    double column = 0.0;
    std::set<std::string> zones;
    // Network and security-group attachments are real store objects; publish
    // them as topology nodes so the console never has to invent links.
    for (const auto& resource : out.resources) {
        if (resource.kind != ResourceKind::Network &&
            resource.kind != ResourceKind::SecurityGroup) continue;
        TopologyNodeSnapshot node;
        node.id = resource.id.toString();
        node.label = resource.name;
        node.zone = resource.zone;
        node.kind = resource.kind;
        node.state = resource.observed;
        node.repairAnimation = resource.observed == ObservedState::Degraded;
        out.nodes.push_back(std::move(node));
    }
    for (const auto& resource : out.resources) {
        if (resource.host) {
            TopologyLinkSnapshot link;
            link.from = resource.id.toString();
            link.to = resource.host->toString();
            link.label = "placement";
            out.links.push_back(std::move(link));
        }
        const auto group = resource.tags.find("nimbus/securityGroup");
        if (group != resource.tags.end() && ResourceId::fromString(group->second).isValid()) {
            TopologyLinkSnapshot link;
            link.from = resource.id.toString();
            link.to = group->second;
            link.label = "security-group";
            out.links.push_back(std::move(link));
        }
        if (resource.kind != ResourceKind::Network) continue;
        const auto addresses = d_->store.addresses(context.tenant, resource.id);
        if (!addresses) continue;
        for (const auto& record : addresses.value()) {
            if (!record.owner || addresses.value().size() > 1024) continue;
            TopologyLinkSnapshot link;
            link.from = resource.id.toString();
            link.to = record.owner->toString();
            link.label = record.address;
            out.links.push_back(std::move(link));
        }
    }
    for (contracts::IHost* host : d_->fleet.hosts()) {
        if (host == nullptr) continue;
        const HostId hostId(host->id().raw());
        const bool owned = std::any_of(out.resources.begin(), out.resources.end(),
            [&hostId](const ResourceSnapshot& r) { return r.host && *r.host == hostId; });
        if (!owned) continue;
        zones.insert(host->zone());
        TopologyNodeSnapshot node;
        node.id = host->id().toString();
        node.label = host->spec().name.empty() ? host->zone() : host->spec().name;
        node.zone = host->zone();
        node.kind = ResourceKind::Host;
        node.state = host->status().observed;
        node.x = column * 180.0 + 60.0;
        node.y = host->zone() == kDemoZoneB ? 260.0 : 80.0;
        node.repairAnimation = host->status().observed == ObservedState::Degraded;
        out.nodes.push_back(std::move(node));
        column += 1.0;
    }
    std::vector<std::string> zoneList(zones.begin(), zones.end());
    for (std::size_t i = 1; i < zoneList.size(); ++i) {
        TopologyLinkSnapshot link;
        link.from = zoneList[0];
        link.to = zoneList[i];
        link.label = "inter-zone";
        const auto observed = d_->fleet.link(link.from + "->" + link.to);
        link.degraded = observed.has_value() && observed->lossPercent > 0;
        out.links.push_back(std::move(link));
    }
    if (d_->audit) {
        auto alerts = d_->audit->anomalies(context.tenant);
        if (alerts) {
            for (const auto& alert : alerts.value()) {
                if (out.alerts.size() >= 50) break;
                if (alert.tenant && *alert.tenant == context.tenant) out.alerts.push_back(alert);
            }
        }
    }
    auto usage = utilization(context);
    if (!usage) return usage.error();
    out.metrics.utilization = usage.value();
    out.metrics.fillRatio = out.metrics.utilization.fillRatio;
    out.metrics.fragmentation = out.metrics.utilization.fragmentation;
    out.metrics.activeAlerts = static_cast<std::uint32_t>(out.alerts.size());
    if (d_->billing) {
        const Tick from = std::max<Tick>(0, out.at - 24LL * 3600 * 1000);
        auto invoice = d_->billing->invoice(context.tenant, from, out.at);
        if (invoice) out.metrics.cost = invoice.value().total;
    }
    return out;
}

Result<PlatformUtilization> RealCloudEngine::utilization(const AuthContext& context) const {
    if (!authenticated(context)) return Error{ErrorCode::Unauthenticated, ""};
    auto used = d_->usedCapacity(context.tenant);
    if (!used) return used.error();
    PlatformUtilization result;
    // No global host capacity or another tenant's reservations are disclosed.
    result.allocated = used.value();
    return result;
}

void RealCloudEngine::inject(const SimulationEvent& event) {
    auto result = applySimulationEvent(event);
    if (!result) throw StorageException("simulation event rejected");
}

Result<void> RealCloudEngine::applySimulationEvent(const SimulationEvent& event) {
    auto time = d_->persistTime();
    if (!time) return time.error();
    const TenantId nobody;
    if (event.type == f11::kHostFailed || event.type == f11::kHostRecovered) {
        const HostId host = HostId::fromString(event.subject);
        if (!host.isValid()) return Error{ErrorCode::InvalidArgument, ""};
        std::map<std::string, TenantId> affected;
        for (const auto& placement : d_->fleet.placementsOn(host))
            affected.emplace(placement.tenant.toString(), placement.tenant);
        for (const auto& entry : affected) {
            auto metered = d_->meterTenant(entry.second, true);
            if (!metered) return metered.error();
        }
        const bool failed = event.type == f11::kHostFailed;
        if (failed) (void)d_->fleet.failHost(host, "panne simulée");
        else (void)d_->fleet.recoverHost(host);
        auto saved = d_->store.setHostState(host, failed ? ObservedState::Failed : ObservedState::Running,
                                      failed ? "panne simulée" : "rétablissement");
        if (!saved) return saved.error();
        for (const auto& placement : d_->fleet.placementsOn(host)) {
            saved = d_->store.updateStatus(
                placement.tenant, placement.resource,
                ResourceStatus{failed ? ObservedState::Degraded : ObservedState::Running,
                               d_->clock.now(), failed ? "hôte en panne" : "hôte rétabli",
                                placement.host, {}});
            if (!saved) return saved.error();
            d_->publish(placement.tenant, failed ? "host.failed" : "host.recovered",
                        event.subject, "{\"detail\":\"" + jsonEscaped(event.detail) + "\"}");
        }
        return {};
    }
    if (event.type == f11::kZoneFailed || event.type == f11::kZoneRecovered) {
        std::map<std::string, TenantId> affected;
        for (const auto& placement : d_->fleet.placements()) {
            const auto* host = d_->fleet.findHost(placement.host);
            if (host && host->zone() == event.subject)
                affected.emplace(placement.tenant.toString(), placement.tenant);
        }
        for (const auto& entry : affected) {
            auto metered = d_->meterTenant(entry.second, true);
            if (!metered) return metered.error();
        }
        const bool failed = event.type == f11::kZoneFailed;
        bool foundZone = false;
        for (const auto* host : d_->fleet.hosts()) {
            if (!host || host->zone() != event.subject) continue;
            foundZone = true;
            auto saved = d_->store.setHostState(HostId(host->id().raw()),
                failed ? ObservedState::Failed : ObservedState::Running,
                failed ? "zone en panne" : "zone rétablie");
            if (!saved) return saved.error();
            // Restart reconstructs persisted Failed as a host failure because
            // F1 has no separate durable zone-down flag.
            if (!failed) (void)d_->fleet.recoverHost(HostId(host->id().raw()));
        }
        if (!foundZone) return Error{ErrorCode::NotFound, ""};
        if (failed) (void)d_->fleet.failZone(event.subject, "zone en panne");
        else (void)d_->fleet.recoverZone(event.subject);
        for (const auto& placement : d_->fleet.placements()) {
            const SimulatedHost* host = d_->fleet.findHost(placement.host);
            if (host == nullptr || host->zone() != event.subject) continue;
            auto saved = d_->store.updateStatus(
                placement.tenant, placement.resource,
                ResourceStatus{failed ? ObservedState::Degraded : ObservedState::Running,
                               d_->clock.now(), failed ? "zone en panne" : "zone rétablie",
                                placement.host, {}});
            if (!saved) return saved.error();
            d_->publish(placement.tenant, failed ? "zone.failed" : "zone.recovered",
                        event.subject, "{\"detail\":\"" + jsonEscaped(event.detail) + "\"}");
        }
        return {};
    }
    if (event.type == f11::kLinkLatency || event.type == f11::kLinkLoss) {
        SimulatedLink link;
        link.name = event.subject;
        const auto from = hotes::jsonString(event.detail, "from");
        const auto to = hotes::jsonString(event.detail, "to");
        link.from = from.value_or(kDemoZoneA);
        link.to = to.value_or(kDemoZoneB);
        const auto latency = hotes::jsonInteger(event.detail, "latencyMs");
        const auto loss = hotes::jsonInteger(event.detail, "lossPercent");
        link.latencyMs = static_cast<std::int32_t>(std::clamp<std::int64_t>(
            latency.value_or(link.latencyMs), 0, 10000));
        link.lossPercent = static_cast<std::uint32_t>(std::clamp<std::int64_t>(
            loss.value_or(link.lossPercent), 0, 100));
        d_->fleet.setLink(std::move(link));
        d_->publish(nobody, event.type, event.subject,
                    "{\"detail\":\"" + jsonEscaped(event.detail) + "\"}");
        return {};
    }
    if (event.type == f11::kLoadSpike || event.type == f11::kLoadNormal) {
        const HostId host = HostId::fromString(event.subject);
        if (!host.isValid()) return Error{ErrorCode::InvalidArgument, ""};
        if (!d_->fleet.findHost(host)) return Error{ErrorCode::NotFound, ""};
        const auto percent = hotes::jsonInteger(event.detail, "percent");
        d_->fleet.setLoad(host, static_cast<int>(std::clamp<std::int64_t>(
                                    percent.value_or(event.type == f11::kLoadSpike ? 90 : 20), 0, 100)));
        d_->publish(nobody, event.type, event.subject,
                    "{\"detail\":\"" + jsonEscaped(event.detail) + "\"}");
        return {};
    }
    // Unknown events are still durably recorded, never executed blindly.
    d_->publish(nobody, "simulation.unknown", event.subject,
                 "{\"detail\":\"" + jsonEscaped(event.detail) + "\"}");
    return Error{ErrorCode::InvalidArgument, "unknown simulation event"};
}

ISimClock& RealCloudEngine::clock() noexcept { return d_->clock; }

Result<void> RealCloudEngine::configureNetwork(const AuthContext& ctx, const ResourceId& id,
                                               const std::string& cidr) {
    if (!authenticated(ctx)) return Error{ErrorCode::Unauthenticated, ""};
    auto row = d_->store.get(ctx.tenant, id);
    if (!row) return row.error();
    if (row.value()->kind() != ResourceKind::Network)
        return Error{ErrorCode::InvalidArgument, "not a network"};
    auto parsed = f2::Cidr::parse(cidr);
    if (!parsed) return parsed.error();
    auto addresses = d_->store.addresses(ctx.tenant, id);
    if (!addresses) return addresses.error();
    QSqlQuery networks(d_->database.db());
    auto prepared = d_->database.prepare(networks, QStringLiteral(
        "SELECT resource_id,cidr FROM networks WHERE tenant_id=?"));
    if (!prepared) return prepared.error();
    networks.addBindValue(f1::idVariant(ctx.tenant));
    if (!networks.exec()) return f1::EngineDatabase::storageError(networks.lastError(), "network CIDRs");
    while (networks.next()) {
        auto other = f2::Cidr::parse(networks.value(1).toString().toStdString());
        if (!other) return Error{ErrorCode::StorageFailure, "stored CIDR"};
        const auto otherId = f1::idFromBytes<ResourceTag>(networks.value(0).toByteArray());
        if (otherId == id) {
            if (!addresses.value().empty() && other.value() != parsed.value())
                return Error{ErrorCode::Conflict, "network has allocations"};
        } else if (other.value().overlaps(parsed.value())) {
            return Error{ErrorCode::Conflict, "CIDR overlaps"};
        }
    }
    return d_->store.setNetworkCidr(ctx.tenant, id, cidr);
}

Result<std::string> RealCloudEngine::allocateAddress(const AuthContext& ctx,
                                                     const ResourceId& network,
                                                     const ResourceId& owner) {
    if (!authenticated(ctx)) return Error{ErrorCode::Unauthenticated, ""};
    auto resource = d_->store.get(ctx.tenant, owner);
    if (!resource) return resource.error();
    auto addresses = d_->store.addresses(ctx.tenant, network);
    if (!addresses) return addresses.error();
    // addresses() alone does not distinguish an absent network from an empty one.
    auto net = d_->store.get(ctx.tenant, network);
    if (!net) return net.error();
    if (net.value()->kind() != ResourceKind::Network)
        return Error{ErrorCode::InvalidArgument, "not a network"};
    for (const auto& address : addresses.value())
        if (address.owner && *address.owner == owner) return address.address;
    return d_->store.allocateAddress(ctx.tenant, network, owner);
}

Result<ResourceId> RealCloudEngine::createDeployment(const AuthContext& ctx,
                                                     const f4::DeploymentConfig& config,
                                                     const std::string& key) {
    if (!authenticated(ctx)) return Error{ErrorCode::Unauthenticated, ""};
    if (config.tenant != ctx.tenant) return Error{ErrorCode::Forbidden, ""};
    ResourceSpec spec;
    spec.kind = ResourceKind::Deployment;
    spec.desired = DesiredState::Running;
    spec.name = config.name;
    spec.image = config.revision;
    spec.templateName = config.templateName;
    spec.availabilityZone = config.zone;
    spec.requested = config.capacityPerReplica;
    spec.tags = {{"instances", std::to_string(config.desiredInstances)},
                 {"min", std::to_string(config.minInstances)},
                 {"max", std::to_string(config.maxInstances)},
                 {"upThreshold", std::to_string(config.upThresholdPercent)},
                 {"downThreshold", std::to_string(config.downThresholdPercent)},
                 {"cooldownMs", std::to_string(config.cooldownMs)},
                 {"creationDelayMs", std::to_string(config.creationDelayMs)},
                 {"healthTimeoutMs", std::to_string(config.healthTimeoutMs)},
                 {"batchSize", std::to_string(config.rolloutBatchSize)}};
    return createResource(ctx, spec, key);
}

Result<f4::DeploymentSnapshot> RealCloudEngine::deploymentSnapshot(
    const AuthContext& ctx, const ResourceId& id) const {
    if (!authenticated(ctx)) return Error{ErrorCode::Unauthenticated, ""};
    auto row = d_->store.get(ctx.tenant, id);
    if (!row) return row.error();
    const auto it = d_->deployments.find(id);
    if (it == d_->deployments.end() || it->second.uncertain || !it->second.controller)
        return Error{ErrorCode::PreconditionFailed,
            it == d_->deployments.end() ? "controller missing" :
            "controller journal unavailable: " + it->second.failure};
    auto result = it->second.controller->snapshot();
    result.id = id;
    return result;
}

Result<void> RealCloudEngine::requestRevision(const AuthContext& ctx, const ResourceId& id,
                                              const std::string& revision) {
    auto view = deploymentSnapshot(ctx, id);
    if (!view) return view.error();
    if (revision.empty() || revision.size() > 4096)
        return Error{ErrorCode::InvalidArgument, "revision bounds"};
    return d_->controllerInput(id, "revision", revision);
}

Result<void> RealCloudEngine::observeLoad(const AuthContext& ctx, const ResourceId& id, int percent) {
    if (percent < 0 || percent > 100) return Error{ErrorCode::InvalidArgument, "load bounds"};
    auto view = deploymentSnapshot(ctx, id);
    if (!view) return view.error();
    return d_->controllerInput(id, "load", std::to_string(percent));
}

Result<void> RealCloudEngine::setReplicaHealth(const AuthContext& ctx, const ResourceId& id,
                                               const ResourceId& replica, bool healthy) {
    auto view = deploymentSnapshot(ctx, id);
    if (!view) return view.error();
    const auto& replicas = view.value().replicas;
    if (std::none_of(replicas.begin(), replicas.end(),
                     [&replica](const f4::Replica& r) { return r.id == replica; }))
        return Error{ErrorCode::NotFound, ""};
    return d_->controllerInput(id, healthy ? "healthy" : "unhealthy", replica.toString());
}

Result<void> RealCloudEngine::tick(const AuthContext& ctx) {
    if (!authenticated(ctx)) return Error{ErrorCode::Unauthenticated, ""};
    auto metered = d_->meterTenant(ctx.tenant);
    if (!metered) return metered.error();
    ResourceFilter filter;
    filter.kind = ResourceKind::Deployment;
    filter.limit = 1000;
    auto stored = d_->store.list(ctx.tenant, filter);
    if (!stored) return stored.error();
    if (stored.value().size() >= 1000) return Error{ErrorCode::Unavailable, "scan bound"};
    for (const auto& row : stored.value())
        if (!d_->deployments.count(row->id()))
            return Error{ErrorCode::PreconditionFailed, "controller restart requires explicit reconciliation"};
    for (auto& [id, deployment] : d_->deployments) {
        if (deployment.tenant != ctx.tenant) continue;
        if (deployment.uncertain || !deployment.controller) continue;
        if (deployment.pending) {
            auto projected = projectDeployment(ctx, id);
            if (!projected) return projected.error();
        }
        for (const auto& [replica, resource] : deployment.materialized) {
            auto row = d_->store.get(ctx.tenant, resource);
            if (!row) return row.error();
            if (row.value()->status().observed == ObservedState::Degraded ||
                row.value()->status().observed == ObservedState::Failed)
            {
                auto health = d_->controllerInput(id, "unhealthy", replica.toString());
                if (!health) return health.error();
            }
        }
        auto reconciled = d_->controllerInput(id, "tick", "");
        if (!reconciled) return reconciled.error();
        auto projected = projectDeployment(ctx, id);
        if (!projected) return projected.error();
    }
    return reconcile(ctx);
}

Result<void> RealCloudEngine::projectDeployment(const AuthContext& ctx, const ResourceId& id) {
        auto& deployment = d_->deployments.at(id);
        if (deployment.tenant != ctx.tenant || deployment.uncertain || !deployment.controller)
            return Error{ErrorCode::PreconditionFailed, "controller projection unavailable"};
        auto& controller = *deployment.controller;
        std::set<ResourceId, ResourceLess> retained;
        for (const auto& replica : controller.replicas()) retained.insert(replica.id);
        // Retire only replicas actually removed by F4, before admitting their
        // replacements. Old rollout replicas still in F4 keep their reservations.
        for (auto it = deployment.materialized.begin(); it != deployment.materialized.end();) {
            if (retained.count(it->first)) { ++it; continue; }
            auto removed = setDesiredState(ctx, it->second, DesiredState::Absent);
            if (!removed) return removed.error();
            QSqlQuery erase(d_->database.db());
            auto prepared = d_->database.prepare(erase, QStringLiteral(
                "DELETE FROM adapter_controller_mapping WHERE tenant=? AND deployment=? AND replica=?"));
            if (!prepared) return prepared.error();
            erase.addBindValue(f1::idVariant(ctx.tenant));
            erase.addBindValue(f1::idVariant(id));
            erase.addBindValue(f1::idVariant(it->first));
            if (!erase.exec())
                return f1::EngineDatabase::storageError(erase.lastError(), "retire controller mapping");
            it = deployment.materialized.erase(it);
        }
        for (const auto& replica : controller.replicas()) {
            retained.insert(replica.id);
            auto found = deployment.materialized.find(replica.id);
            if (found == deployment.materialized.end() || !d_->fleet.hostOf(found->second)) {
                ResourceSpec spec = deployment.spec;
                spec.kind = ResourceKind::VirtualMachine;
                spec.name += "-" + replica.id.toString();
                spec.image = replica.revision;
                spec.tags.clear();
                spec.tags["nimbus/deployment"] = id.toString();
                auto created = createResourceImpl(ctx, spec, "controller-" + replica.id.toString(),
                                                   &id, &replica.id);
                if (!created) {
                    return created.error();
                }
                found = deployment.materialized.emplace(replica.id, created.value()).first;
            }
            auto current = d_->store.get(ctx.tenant, found->second);
            if (!current) return current.error();
            if (current.value()->status().observed != replica.observed) {
                auto status = d_->store.updateStatus(ctx.tenant, found->second,
                    ResourceStatus{replica.observed, d_->clock.now(), "controller observed",
                                   d_->fleet.hostOf(found->second), {}});
                if (!status) return status.error();
            }
        }
        const auto view = controller.snapshot();
        f1::DeploymentRecord record;
        record.id = DeploymentId(id.raw());
        record.tenant = ctx.tenant;
        record.desiredInstances = static_cast<int>(view.desiredInstances);
        record.minInstances = static_cast<int>(controller.config().minInstances);
        record.maxInstances = static_cast<int>(controller.config().maxInstances);
        record.version = view.currentRevision;
        record.templateName = deployment.spec.templateName;
        auto saved = d_->store.saveDeployment(record);
        if (!saved) return saved.error();
        auto status = d_->store.updateStatus(ctx.tenant, id,
            ResourceStatus{view.observed, d_->clock.now(), f4::toString(view.phase), std::nullopt, {}});
        if (!status) return status.error();
        return d_->projectionState(id, false);
}

Result<void> RealCloudEngine::settleUsage(const AuthContext& ctx) {
    if (!authenticated(ctx)) return Error{ErrorCode::Unauthenticated, ""};
    return d_->meterTenant(ctx.tenant);
}

Result<QuotaUsage> RealCloudEngine::quotaUsage(const AuthContext& ctx) {
    if (!authenticated(ctx)) return Error{ErrorCode::Unauthenticated, ""};
    auto settled = d_->meterTenant(ctx.tenant);
    if (!settled) return settled.error();
    auto capacity = d_->usedCapacity(ctx.tenant);
    if (!capacity) return capacity.error();
    QuotaUsage usage;
    usage.cpuMilli = capacity.value().cpuMilli;
    usage.ramMiB = capacity.value().ramMiB;
    usage.storageMiB = capacity.value().storageMiB;
    ResourceFilter filter;
    filter.limit = 1000;
    auto rows = d_->store.list(ctx.tenant, filter);
    if (!rows) return rows.error();
    if (rows.value().size() >= 1000) return Error{ErrorCode::Unavailable, "tenant scan bound"};
    for (const auto& row : rows.value()) {
        if (row->spec().desired == DesiredState::Absent) continue;
        if (row->kind() == ResourceKind::VirtualMachine || row->kind() == ResourceKind::Container)
            ++usage.vms;
        if (row->kind() == ResourceKind::Network) ++usage.networks;
    }
    if (d_->billing) {
        constexpr Tick year = 366LL * 24 * 3600 * 1000;
        auto invoice = d_->billing->invoice(ctx.tenant, std::max<Tick>(0, d_->clock.now() - year),
                                            d_->clock.now());
        if (!invoice) return invoice.error();
        usage.spent = invoice.value().total;
    }
    return usage;
}

// ---------------------------------------------------------------------------
// Scenes / integration helpers
// ---------------------------------------------------------------------------

Result<void> RealCloudEngine::seedDemoTenant(const TenantId& tenant,
                                              const std::string& label) {
    if (!tenant.isValid()) return Error{ErrorCode::InvalidArgument, ""};
    auto time = d_->persistTime();
    if (!time) return time.error();
    auto registry = d_->store.upsertTenant(tenant, label);
    if (!registry) return registry.error();

    auto hosts = d_->store.hosts();
    if (!hosts) return hosts.error();
    if (hosts.value().empty()) {
        const Capacity capacity{4000, 8192, 20480};
        auto first = d_->store.createHost(f1::HostDefinition{"hote-a-1", kDemoZoneA, capacity});
        if (!first) return first.error();
        auto second = d_->store.createHost(f1::HostDefinition{"hote-a-2", kDemoZoneA, capacity});
        if (!second) return second.error();
        auto third = d_->store.createHost(f1::HostDefinition{"hote-b-1", kDemoZoneB, capacity});
        if (!third) return third.error();
        (void)d_->fleet.addHost(first.value(), "hote-a-1", kDemoZoneA, capacity);
        (void)d_->fleet.addHost(second.value(), "hote-a-2", kDemoZoneA, capacity);
        (void)d_->fleet.addHost(third.value(), "hote-b-1", kDemoZoneB, capacity);
    }

    // CIDR validation before persistence, as in scene 1: invalid or overlapping
    // ranges are refused; a foreign tenant's range can never be reused.
    auto cidr = f2::Cidr::parse("10.10.0.0/24");
    if (!cidr) return cidr.error();
    ResourceSpec network;
    network.kind = ResourceKind::Network;
    network.desired = DesiredState::Running;
    network.name = "reseau-" + label;
    network.availabilityZone = kDemoZoneA;
    network.tags["nimbus/cidr"] = "10.10.0.0/24";
    auto networkId = d_->store.create(tenant, network, "demo-reseau-" + tenant.toString());
    if (!networkId) return networkId.error();
    auto configured = d_->store.setNetworkCidr(tenant, networkId.value(), "10.10.0.0/24");
    if (!configured) return configured.error();

    for (int index = 1; index <= 2; ++index) {
        ResourceSpec vm;
        vm.kind = ResourceKind::VirtualMachine;
        vm.desired = DesiredState::Running;
        vm.name = "vm-demo-" + std::to_string(index) + "-" + label;
        vm.image = kDemoImage;
        vm.templateName = kDemoFlavor;
        vm.availabilityZone = kDemoZoneA;
        vm.requested = Capacity{1000, 1024, 10240};
        auto created = d_->store.create(tenant, vm,
                                        "demo-vm-" + tenant.toString() + "-" +
                                            std::to_string(index));
        if (!created) return created.error();
        AuthContext local;
        local.tenant = tenant;
        local.actor = UserId(tenant.raw());
        local.level = AuthenticationLevel::Signed;
        auto address = allocateAddress(local, networkId.value(), created.value());
        if (!address) return address.error();
        auto row = d_->store.get(tenant, created.value());
        if (!row) return row.error();
        if (d_->fleet.hostOf(created.value())) continue;
        auto request = d_->requestFor(tenant, created.value(), row.value()->spec(), 0);
        auto decision = d_->scheduler.place(request, d_->fleet.hosts());
        if (!decision || !decision.value().placed || !decision.value().host.has_value()) {
            d_->publish(tenant, "placement.refused", created.value().toString(),
                        "{\"reason\":\"capacité de démonstration insuffisante\"}");
            continue;
        }
        const HostId host = *decision.value().host;
        auto reserved = d_->fleet.place(SimulatedPlacement{created.value(), tenant, host,
                                                            vm.requested, 0, vm.name});
        if (!reserved) return reserved.error();
        auto placed = d_->store.place(f1::PlacementRecord{created.value(), tenant, host,
                                                           decision.value().strategy,
                                                           decision.value().explanation, 0,
                                                           d_->clock.now()});
        if (!placed) return placed.error();
        auto status = d_->store.updateStatus(
            tenant, created.value(), ResourceStatus{ObservedState::Running, d_->clock.now(),
                                                     "machine de démonstration", host, {}});
        if (!status) return status.error();
        d_->publish(tenant, "resource.created", created.value().toString(),
                    "{\"name\":\"" + jsonEscaped(vm.name) + "\",\"address\":\"" +
                        jsonEscaped(address.value()) + "\"}");
    }
    return {};
}

Result<std::vector<SimulationEvent>> RealCloudEngine::events(const TenantId& tenant) const {
    if (!tenant.isValid()) return Error{ErrorCode::InvalidArgument, ""};
    auto stored = d_->store.events();
    if (!stored) return stored.error();
    std::vector<SimulationEvent> out;
    const std::string marker = tenant.toString();
    for (const auto& event : stored.value()) {
        if (hotes::jsonString(event.detail, "tenant") == std::optional<std::string>(marker))
            out.push_back(event);
    }
    return out;
}

Result<void> RealCloudEngine::reconcile(const AuthContext& context) {
    if (!authenticated(context)) return Error{ErrorCode::Unauthenticated, ""};
    auto down = d_->fleet.placementsOnDownHosts();
    if (down.empty()) return {};
    auto metered = d_->meterTenant(context.tenant, true);
    if (!metered) return metered.error();
    std::vector<PlacementRequest> pending;
    for (const auto& placement : down) {
        if (placement.tenant != context.tenant) continue;
        auto row = d_->store.get(context.tenant, placement.resource);
        if (!row) return row.error();
        pending.push_back(d_->requestFor(context.tenant, placement.resource, row.value()->spec(),
                                         placement.priority));
    }
    if (pending.empty()) return {};
    const auto outcomes = d_->scheduler.replan(pending, d_->fleet.hosts());
    for (const auto& outcome : outcomes) {
        auto row = d_->store.get(context.tenant, outcome.resource);
        if (!row) return row.error();
        // F4 controller: derive the repair plan from desired vs observed, never
        // from a single flag. A converged deployment is left untouched.
        f4::DesiredDeployment desired;
        desired.instances = 1;
        desired.state = row.value()->spec().desired;
        desired.revision = row.value()->spec().image;
        std::vector<f4::Replica> replicas;
        f4::Replica replica;
        replica.id = outcome.resource;
        replica.revision = row.value()->spec().image;
        replica.observed = row.value()->status().observed;
        replica.healthy = replica.observed != ObservedState::Failed &&
                          replica.observed != ObservedState::Degraded;
        replicas.push_back(replica);
        const auto drift = f4::compareDeployment(desired, replicas);
        if (drift.converged()) continue;
        if (!outcome.placed || !outcome.host.has_value()) {
            auto status = d_->store.updateStatus(
                context.tenant, outcome.resource,
                ResourceStatus{ObservedState::Degraded, d_->clock.now(), outcome.explanation,
                               std::nullopt, {}});
            if (!status) return status.error();
            d_->publish(context.tenant, "reconciliation.degraded", outcome.resource.toString(),
                        "{\"reason\":\"" + jsonEscaped(outcome.explanation) + "\"}");
            continue;
        }
        d_->fleet.unplace(outcome.resource);
        auto reserved = d_->fleet.place(
            SimulatedPlacement{outcome.resource, context.tenant, *outcome.host,
                               row.value()->spec().requested, outcome.priority, row.value()->spec().name});
        if (!reserved) return reserved.error();
        auto placed = d_->store.place(f1::PlacementRecord{
            outcome.resource, context.tenant, *outcome.host, "reconciler", outcome.explanation,
            outcome.priority, d_->clock.now()});
        if (!placed) return placed.error();
        auto status = d_->store.updateStatus(
            context.tenant, outcome.resource,
            ResourceStatus{ObservedState::Running, d_->clock.now(), "réparée sur " +
                                                                       outcome.host->toString(),
                           outcome.host, {}});
        if (!status) return status.error();
        d_->publish(context.tenant, "reconciliation.replaced", outcome.resource.toString(),
                    "{\"host\":\"" + jsonEscaped(outcome.host->toString()) + "\"}");
    }
    return {};
}

RealCloudEngine::~RealCloudEngine() = default;

}  // namespace nimbus::api
