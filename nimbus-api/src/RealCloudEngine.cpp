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
        std::unique_ptr<f4::DeploymentController> controller;
        std::map<ResourceId, ResourceId, ResourceLess> materialized;
    };
    std::map<ResourceId, Deployment, ResourceLess> deployments;

    Impl(const QString& path, ISimClock& c, IIdGenerator& i,
         const IBillingEngine* b, IMeter* m, IAuditLog* a, std::uint64_t s)
        : clock(c), ids(i), billing(b), meter(m), audit(a), seed(s),
          database(openDatabase(path)), store(database, ids, clock),
          fleet(), strategy(&fleet), scheduler(strategy, fleet, billing) {
        for (const auto* sql : {
             "CREATE TABLE IF NOT EXISTS adapter_meter_cursor (tenant BLOB NOT NULL, resource BLOB NOT NULL, at INTEGER NOT NULL, PRIMARY KEY(tenant,resource))",
             "CREATE TABLE IF NOT EXISTS adapter_meter_remainder (tenant BLOB NOT NULL, resource BLOB NOT NULL, cpu INTEGER NOT NULL, PRIMARY KEY(tenant,resource))",
             "CREATE TABLE IF NOT EXISTS adapter_meta (id INTEGER PRIMARY KEY CHECK(id=1), last_tick INTEGER NOT NULL)",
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
                                   const ResourceSpec& spec, bool validateOnly = false) {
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
        Deployment item{tenant, spec,
            std::make_unique<f4::DeploymentController>(ids, clock, nullptr, config), {}};
        auto desired = item.controller->setDesiredState(spec.desired);
        if (!desired) return desired.error();
        deployments.emplace(id, std::move(item));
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
    if (!authenticated(context)) return Error{ErrorCode::Unauthenticated, ""};
    if (!context.tenant.isValid() || spec.name.empty() || spec.requested.isNegative() ||
        idempotencyKey.empty() || idempotencyKey.size() > 256) {
        return Error{ErrorCode::InvalidArgument, ""};
    }
    auto retry = d_->retry(context.tenant, spec, idempotencyKey);
    if (!retry) return retry.error();
    if (retry.value()) return *retry.value();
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
    auto quota = d_->projectedQuota(context.tenant, spec);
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
    auto created = d_->store.create(context.tenant, spec, idempotencyKey);
    if (!created) return created.error();
    const ResourceId id = created.value();
    if (spec.kind == ResourceKind::Deployment) {
        auto installed = d_->installDeployment(context.tenant, id, spec);
        if (!installed) return installed.error();
        auto saved = d_->checkpoint(context.tenant, id, true);
        if (!saved) return saved.error();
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
        auto checkpoint = d_->checkpoint(context.tenant, id, true);
        if (!checkpoint) return checkpoint.error();
        auto changed = d_->deployments.at(id).controller->setDesiredState(desired);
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
    return d_->scheduler.place(request, d_->fleet.hosts());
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
    if (it == d_->deployments.end())
        return Error{ErrorCode::PreconditionFailed, "controller restart requires explicit reconciliation"};
    auto result = it->second.controller->snapshot();
    result.id = id;
    return result;
}

Result<void> RealCloudEngine::requestRevision(const AuthContext& ctx, const ResourceId& id,
                                              const std::string& revision) {
    auto view = deploymentSnapshot(ctx, id);
    if (!view) return view.error();
    auto saved = d_->checkpoint(ctx.tenant, id, true);
    if (!saved) return saved.error();
    return d_->deployments.at(id).controller->requestRevision(revision);
}

Result<void> RealCloudEngine::observeLoad(const AuthContext& ctx, const ResourceId& id, int percent) {
    if (percent < 0 || percent > 100) return Error{ErrorCode::InvalidArgument, "load bounds"};
    auto view = deploymentSnapshot(ctx, id);
    if (!view) return view.error();
    auto saved = d_->checkpoint(ctx.tenant, id, true);
    if (!saved) return saved.error();
    d_->deployments.at(id).controller->observeLoad(percent);
    return {};
}

Result<void> RealCloudEngine::setReplicaHealth(const AuthContext& ctx, const ResourceId& id,
                                               const ResourceId& replica, bool healthy) {
    auto view = deploymentSnapshot(ctx, id);
    if (!view) return view.error();
    const auto& replicas = view.value().replicas;
    if (std::none_of(replicas.begin(), replicas.end(),
                     [&replica](const f4::Replica& r) { return r.id == replica; }))
        return Error{ErrorCode::NotFound, ""};
    auto& controller = *d_->deployments.at(id).controller;
    if (healthy) controller.markReplicaHealthy(replica);
    else controller.markReplicaUnhealthy(replica);
    return {};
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
        auto& controller = *deployment.controller;
        for (const auto& [replica, resource] : deployment.materialized) {
            auto row = d_->store.get(ctx.tenant, resource);
            if (!row) return row.error();
            if (row.value()->status().observed == ObservedState::Degraded ||
                row.value()->status().observed == ObservedState::Failed)
                controller.markReplicaUnhealthy(replica);
        }
        auto checkpoint = d_->checkpoint(ctx.tenant, id, true);
        if (!checkpoint) return checkpoint.error();
        controller.reconcile();
        std::set<ResourceId, ResourceLess> retained;
        for (const auto& replica : controller.replicas()) retained.insert(replica.id);
        // Retire only replicas actually removed by F4, before admitting their
        // replacements. Old rollout replicas still in F4 keep their reservations.
        for (auto it = deployment.materialized.begin(); it != deployment.materialized.end();) {
            if (retained.count(it->first)) { ++it; continue; }
            auto removed = setDesiredState(ctx, it->second, DesiredState::Absent);
            if (!removed) return removed.error();
            it = deployment.materialized.erase(it);
        }
        for (const auto& replica : controller.replicas()) {
            retained.insert(replica.id);
            auto found = deployment.materialized.find(replica.id);
            if (found == deployment.materialized.end()) {
                ResourceSpec spec = deployment.spec;
                spec.kind = ResourceKind::VirtualMachine;
                spec.name += "-" + replica.id.toString();
                spec.image = replica.revision;
                spec.tags.clear();
                spec.tags["nimbus/deployment"] = id.toString();
                auto created = createResource(ctx, spec, "controller-" + replica.id.toString());
                if (!created) {
                    controller.markReplicaUnhealthy(replica.id);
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
        checkpoint = d_->checkpoint(ctx.tenant, id, view.phase != f4::DeploymentPhase::Converged);
        if (!checkpoint) return checkpoint.error();
    }
    return reconcile(ctx);
}

Result<void> RealCloudEngine::settleUsage(const AuthContext& ctx) {
    if (!authenticated(ctx)) return Error{ErrorCode::Unauthenticated, ""};
    return d_->meterTenant(ctx.tenant);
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
