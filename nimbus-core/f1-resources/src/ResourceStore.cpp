#include "nimbus/f1/ResourceStore.hpp"

#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>
#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>

#include "nimbus/f2/Cidr.hpp"
#include "nimbus/f2/Ipam.hpp"

namespace nimbus::f1 {
namespace {

using namespace nimbus::contracts;

Error invalid(std::string detail) { return Error(ErrorCode::InvalidArgument, std::move(detail)); }
Error storage(const QString& context, const QSqlError& error) {
    return Error(ErrorCode::StorageFailure, (context + ": " + error.text()).toStdString());
}
Error notFound() { return Error(ErrorCode::NotFound, "resource not found"); }

constexpr std::size_t kMaxNameLength = 128;
constexpr std::size_t kMaxTagEntries = 32;
constexpr std::size_t kMaxAffinityEntries = 16;
constexpr std::size_t kMaxIdempotencyKeyLength = 128;

bool validName(const std::string& name) {
    return !name.empty() && name.size() <= kMaxNameLength;
}

std::string tagValue(const Tags& tags, const std::string& key) {
    const auto it = tags.find(key);
    return it == tags.end() ? std::string{} : it->second;
}

std::string encodeIds(const std::vector<ResourceId>& ids) {
    std::string out = "[";
    for (std::size_t i = 0; i < ids.size(); ++i) {
        if (i != 0) out += ',';
        out += '"';
        out += ids[i].toString();
        out += '"';
    }
    out += ']';
    return out;
}

std::vector<ResourceId> decodeIds(const std::string& text) {
    std::vector<ResourceId> ids;
    std::size_t position = 0;
    while ((position = text.find('"', position)) != std::string::npos) {
        const std::size_t end = text.find('"', position + 1);
        if (end == std::string::npos) break;
        const ResourceId id = ResourceId::fromString(text.substr(position + 1, end - position - 1));
        if (id.isValid()) ids.push_back(id);
        position = end + 1;
    }
    return ids;
}

qint64 toI64(const QVariant& value) { return value.toLongLong(); }

}  // namespace

ResourceStore::ResourceStore(EngineDatabase& database, IIdGenerator& ids, ISimClock& clock)
    : database_(database), ids_(ids), clock_(clock) {}

// ---------------------------------------------------------------------------
// Reference registry
// ---------------------------------------------------------------------------

contracts::Result<void> ResourceStore::upsertTenant(const TenantId& tenant,
                                                    const std::string& label) {
    if (!tenant.isValid() || label.empty() || label.size() > kMaxNameLength) {
        return invalid("invalid tenant reference");
    }
    QSqlQuery query(database_.db());
    const auto prepared = database_.prepare(
        query, QStringLiteral("INSERT OR REPLACE INTO tenant_refs (id, label, created_at)"
                              " VALUES (?, ?, ?)"));
    if (!prepared) return prepared.error();
    query.addBindValue(idVariant(tenant));
    query.addBindValue(QString::fromStdString(label));
    query.addBindValue(static_cast<qlonglong>(clock_.now()));
    if (!query.exec()) return storage("upsert tenant reference", query.lastError());
    return {};
}

contracts::Result<void> ResourceStore::upsertProject(const ProjectId& project,
                                                     const TenantId& tenant,
                                                     const std::string& name) {
    if (!project.isValid() || !tenant.isValid() || !validName(name)) {
        return invalid("invalid project reference");
    }
    QSqlQuery query(database_.db());
    const auto prepared = database_.prepare(
        query,
        QStringLiteral("INSERT OR REPLACE INTO project_refs (id, tenant_id, name, created_at)"
                       " VALUES (?, ?, ?, ?)"));
    if (!prepared) return prepared.error();
    query.addBindValue(idVariant(project));
    query.addBindValue(idVariant(tenant));
    query.addBindValue(QString::fromStdString(name));
    query.addBindValue(static_cast<qlonglong>(clock_.now()));
    if (!query.exec()) return storage("upsert project reference", query.lastError());
    return {};
}

// ---------------------------------------------------------------------------
// Hosts
// ---------------------------------------------------------------------------

contracts::Result<HostId> ResourceStore::createHost(const HostDefinition& host) {
    if (host.zone.empty() || host.zone.size() > 64) return invalid("invalid host zone");
    if (host.total.cpuMilli <= 0 || host.total.ramMiB <= 0 || host.total.storageMiB < 0) {
        return invalid("host capacity must be strictly positive for cpu and memory");
    }
    const HostId id = makeId<HostId>(ids_);
    QSqlQuery query(database_.db());
    const auto prepared = database_.prepare(
        query,
        QStringLiteral("INSERT INTO hosts (id, zone, name, cpu_milli, ram_mib, storage_mib,"
                       " state, created_at) VALUES (?, ?, ?, ?, ?, ?, ?, ?)"));
    if (!prepared) return prepared.error();
    query.addBindValue(idVariant(id));
    query.addBindValue(QString::fromStdString(host.zone));
    query.addBindValue(QString::fromStdString(host.name));
    query.addBindValue(static_cast<qlonglong>(host.total.cpuMilli));
    query.addBindValue(static_cast<qlonglong>(host.total.ramMiB));
    query.addBindValue(static_cast<qlonglong>(host.total.storageMiB));
    query.addBindValue(static_cast<int>(ObservedState::Running));
    query.addBindValue(static_cast<qlonglong>(clock_.now()));
    if (!query.exec()) return storage("create host", query.lastError());
    return id;
}

namespace {

const char* const kHostSelect =
    "SELECT h.id, h.zone, h.name, h.cpu_milli, h.ram_mib, h.storage_mib, h.state,"
    " COALESCE(SUM(s.cpu_milli), 0), COALESCE(SUM(s.ram_mib), 0),"
    " COALESCE(SUM(s.storage_mib), 0)"
    " FROM hosts h"
    " LEFT JOIN placements p ON p.host_id = h.id"
    " LEFT JOIN resource_specs s ON s.resource_id = p.resource_id";

std::unique_ptr<IHost> buildHost(const QSqlQuery& query) {
    ResourceFields fields;
    fields.id = ResourceId(idFromBytes<HostTag>(query.value(0).toByteArray()).raw());
    fields.spec.kind = ResourceKind::Host;
    fields.spec.availabilityZone = query.value(1).toString().toStdString();
    fields.spec.name = query.value(2).toString().toStdString();
    fields.spec.requested.cpuMilli = query.value(3).toLongLong();
    fields.spec.requested.ramMiB = query.value(4).toLongLong();
    fields.spec.requested.storageMiB = query.value(5).toLongLong();
    fields.status.observed = static_cast<ObservedState>(query.value(6).toInt());
    fields.status.since = 0;
    fields.status.detail = "hôte simulé";
    const Capacity used{query.value(7).toLongLong(), query.value(8).toLongLong(),
                        query.value(9).toLongLong()};
    return std::make_unique<HostResource>(std::move(fields), used);
}

}  // namespace

contracts::Result<std::vector<std::unique_ptr<IHost>>> ResourceStore::hosts() const {
    QSqlQuery query(database_.db());
    if (!query.exec(QString::fromLatin1(kHostSelect) + QStringLiteral(" GROUP BY h.id"
                                                                     " ORDER BY h.zone, h.id"))) {
        return storage("list hosts", query.lastError());
    }
    std::vector<std::unique_ptr<IHost>> result;
    while (query.next()) result.push_back(buildHost(query));
    return result;
}

contracts::Result<std::unique_ptr<IHost>> ResourceStore::host(const HostId& id) const {
    QSqlQuery query(database_.db());
    const auto prepared =
        database_.prepare(query, QString::fromLatin1(kHostSelect) +
                                    QStringLiteral(" WHERE h.id = ? GROUP BY h.id"));
    if (!prepared) return prepared.error();
    query.addBindValue(idVariant(id));
    if (!query.exec()) return storage("get host", query.lastError());
    if (!query.next()) return Error(ErrorCode::NotFound, "host not found");
    return buildHost(query);
}

contracts::Result<void> ResourceStore::setHostState(const HostId& id, ObservedState state,
                                                    const std::string& detail) {
    (void)detail;
    QSqlQuery query(database_.db());
    const auto prepared = database_.prepare(
        query, QStringLiteral("UPDATE hosts SET state = ? WHERE id = ?"));
    if (!prepared) return prepared.error();
    query.addBindValue(static_cast<int>(state));
    query.addBindValue(idVariant(id));
    if (!query.exec()) return storage("update host state", query.lastError());
    if (query.numRowsAffected() == 0) return Error(ErrorCode::NotFound, "host not found");
    return {};
}

// ---------------------------------------------------------------------------
// Creation
// ---------------------------------------------------------------------------

std::string ResourceStore::fingerprint(const ResourceSpec& spec) {
    std::string canonical;
    canonical += std::to_string(static_cast<int>(spec.kind));
    canonical += '|';
    canonical += spec.name;
    canonical += '|';
    canonical += spec.image;
    canonical += '|';
    canonical += spec.templateName;
    canonical += '|';
    canonical += spec.availabilityZone;
    canonical += '|';
    canonical += std::to_string(spec.requested.cpuMilli);
    canonical += '|';
    canonical += std::to_string(spec.requested.ramMiB);
    canonical += '|';
    canonical += std::to_string(spec.requested.storageMiB);
    canonical += '|';
    canonical += std::to_string(spec.priority);
    canonical += '|';
    canonical += spec.pinnedHost.has_value() ? spec.pinnedHost->toString() : std::string{};
    canonical += '|';
    canonical += encodeIds(spec.affinity);
    canonical += '|';
    canonical += encodeIds(spec.antiAffinity);
    canonical += '|';
    canonical += std::to_string(static_cast<int>(spec.desired));
    for (const auto& [key, value] : spec.tags) {
        canonical += '|';
        canonical += key;
        canonical += '=';
        canonical += value;
    }
    return std::to_string(fnv1a64(canonical));
}

contracts::Result<void> ResourceStore::insertFamilyRow(const ResourceId& id,
                                                       const TenantId& tenant,
                                                       const ResourceSpec& spec) {
    QSqlQuery query(database_.db());
    switch (spec.kind) {
        case ResourceKind::Network: {
            const std::string cidr = tagValue(spec.tags, "nimbus/cidr");
            const auto parsed = f2::Cidr::parse(cidr);
            if (!parsed) return invalid("network requires a valid nimbus/cidr tag");
            const auto prepared = database_.prepare(
                query, QStringLiteral("INSERT INTO networks (resource_id, tenant_id, cidr)"
                                      " VALUES (?, ?, ?)"));
            if (!prepared) return prepared.error();
            query.addBindValue(idVariant(id));
            query.addBindValue(idVariant(tenant));
            query.addBindValue(QString::fromStdString(parsed.value().toString()));
            if (!query.exec()) return storage("insert network", query.lastError());

            const auto subnetId = makeId<StrongId<struct OpaqueTag>>(ids_);
            QSqlQuery subnet(database_.db());
            const auto preparedSubnet = database_.prepare(
                subnet, QStringLiteral("INSERT INTO subnets (id, tenant_id, network_id, cidr)"
                                       " VALUES (?, ?, ?, ?)"));
            if (!preparedSubnet) return preparedSubnet.error();
            subnet.addBindValue(idVariant(subnetId));
            subnet.addBindValue(idVariant(tenant));
            subnet.addBindValue(idVariant(id));
            subnet.addBindValue(QString::fromStdString(parsed.value().toString()));
            if (!subnet.exec()) return storage("insert subnet", subnet.lastError());
            return {};
        }
        case ResourceKind::PublicAddress: {
            const std::string address = tagValue(spec.tags, "nimbus/address");
            const auto parsed = f2::IPv4Address::parse(address);
            if (!parsed) return invalid("public address requires a valid nimbus/address tag");
            const auto prepared = database_.prepare(
                query, QStringLiteral("INSERT INTO public_addresses (resource_id, tenant_id,"
                                      " address) VALUES (?, ?, ?)"));
            if (!prepared) return prepared.error();
            query.addBindValue(idVariant(id));
            query.addBindValue(idVariant(tenant));
            query.addBindValue(QString::fromStdString(parsed.value().toString()));
            if (!query.exec()) return storage("insert public address", query.lastError());
            return {};
        }
        case ResourceKind::Volume: {
            const auto prepared = database_.prepare(
                query, QStringLiteral("INSERT INTO volumes (resource_id, tenant_id, size_mib,"
                                      " attached_to) VALUES (?, ?, ?, NULL)"));
            if (!prepared) return prepared.error();
            query.addBindValue(idVariant(id));
            query.addBindValue(idVariant(tenant));
            query.addBindValue(static_cast<qlonglong>(spec.requested.storageMiB));
            if (!query.exec()) return storage("insert volume", query.lastError());
            return {};
        }
        case ResourceKind::SecurityGroup: {
            const auto prepared = database_.prepare(
                query, QStringLiteral("INSERT INTO security_groups (resource_id, tenant_id,"
                                      " network_id) VALUES (?, ?, ?)"));
            if (!prepared) return prepared.error();
            query.addBindValue(idVariant(id));
            query.addBindValue(idVariant(tenant));
            query.addBindValue(QVariant());
            if (!query.exec()) return storage("insert security group", query.lastError());
            return {};
        }
        case ResourceKind::Deployment: {
            const auto prepared = database_.prepare(
                query,
                QStringLiteral("INSERT INTO deployments (resource_id, tenant_id, desired_instances,"
                               " min_instances, max_instances, up_threshold, down_threshold,"
                               " cooldown_ms, template_name, version, previous_version)"
                               " VALUES (?, ?, 1, 1, 4, 70, 30, 60000, ?, 'v1', '')"));
            if (!prepared) return prepared.error();
            query.addBindValue(idVariant(id));
            query.addBindValue(idVariant(tenant));
            query.addBindValue(QString::fromStdString(spec.templateName));
            if (!query.exec()) return storage("insert deployment", query.lastError());
            return {};
        }
        default:
            return {};
    }
}

contracts::Result<ResourceId> ResourceStore::create(const TenantId& tenant,
                                                    const ResourceSpec& spec,
                                                    const std::string& idempotencyKey) {
    if (!tenant.isValid()) return invalid("tenant is required");
    if (!validName(spec.name)) return invalid("resource name is required (max 128 chars)");
    if (spec.requested.isNegative()) return invalid("capacity must not be negative");
    if (spec.tags.size() > kMaxTagEntries) return invalid("too many tags");
    for (const auto& [key, value] : spec.tags) {
        if (key.empty() || key.size() > 64 || value.size() > 256) {
            return invalid("invalid tag key or value length");
        }
    }
    if (spec.affinity.size() > kMaxAffinityEntries ||
        spec.antiAffinity.size() > kMaxAffinityEntries) {
        return invalid("too many affinity constraints");
    }
    switch (spec.kind) {
        case ResourceKind::Tenant:
        case ResourceKind::Project:
        case ResourceKind::Host:
            return invalid("tenant, project and host have dedicated entry points");
        default:
            break;
    }
    if (idempotencyKey.size() > kMaxIdempotencyKeyLength) return invalid("idempotency key too long");

    const std::string print = fingerprint(spec);
    if (!idempotencyKey.empty()) {
        QSqlQuery lookup(database_.db());
        const auto prepared = database_.prepare(
            lookup, QStringLiteral("SELECT fingerprint, resource_id FROM idempotency_keys"
                                   " WHERE tenant_id = ? AND key = ?"));
        if (!prepared) return prepared.error();
        lookup.addBindValue(idVariant(tenant));
        lookup.addBindValue(QString::fromStdString(idempotencyKey));
        if (!lookup.exec()) return storage("read idempotency key", lookup.lastError());
        if (lookup.next()) {
            if (lookup.value(0).toString().toStdString() != print) {
                return Error(ErrorCode::Conflict,
                             "idempotency key reused with a different request");
            }
            return idFromBytes<ResourceTag>(lookup.value(1).toByteArray());
        }
    }

    const ResourceId id = makeId<ResourceId>(ids_);
    const Tick now = clock_.now();

    Transaction transaction(database_);
    {
        QSqlQuery query(database_.db());
        const auto prepared = database_.prepare(
            query,
            QStringLiteral("INSERT INTO resources (id, tenant_id, project_id, deployment_id, kind,"
                           " name, created_at, updated_at) VALUES (?, ?, ?, ?, ?, ?, ?, ?)"));
        if (!prepared) return prepared.error();
        std::optional<ProjectId> project;
        const auto projectTag = spec.tags.find("nimbus/project");
        if (projectTag != spec.tags.end() && !projectTag->second.empty()) {
            const ProjectId candidate = ProjectId::fromString(projectTag->second);
            if (candidate.isValid()) project = candidate;
        }
        std::optional<DeploymentId> deployment;
        const auto deploymentTag = spec.tags.find("nimbus/deployment");
        if (deploymentTag != spec.tags.end() && !deploymentTag->second.empty()) {
            const DeploymentId candidate = DeploymentId::fromString(deploymentTag->second);
            if (candidate.isValid()) deployment = candidate;
        }
        query.addBindValue(idVariant(id));
        query.addBindValue(idVariant(tenant));
        query.addBindValue(optionalIdVariant(project));
        query.addBindValue(optionalIdVariant(deployment));
        query.addBindValue(static_cast<int>(spec.kind));
        query.addBindValue(QString::fromStdString(spec.name));
        query.addBindValue(static_cast<qlonglong>(now));
        query.addBindValue(static_cast<qlonglong>(now));
        if (!query.exec()) return storage("insert resource", query.lastError());
    }
    {
        QSqlQuery query(database_.db());
        const auto prepared = database_.prepare(
            query,
            QStringLiteral("INSERT INTO resource_specs (resource_id, desired, image, template,"
                           " zone, cpu_milli, ram_mib, storage_mib, pinned_host, priority,"
                           " affinity, anti_affinity, generation)"
                           " VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 1)"));
        if (!prepared) return prepared.error();
        query.addBindValue(idVariant(id));
        query.addBindValue(static_cast<int>(spec.desired));
        query.addBindValue(QString::fromStdString(spec.image));
        query.addBindValue(QString::fromStdString(spec.templateName));
        query.addBindValue(QString::fromStdString(spec.availabilityZone));
        query.addBindValue(static_cast<qlonglong>(spec.requested.cpuMilli));
        query.addBindValue(static_cast<qlonglong>(spec.requested.ramMiB));
        query.addBindValue(static_cast<qlonglong>(spec.requested.storageMiB));
        query.addBindValue(optionalIdVariant(spec.pinnedHost));
        query.addBindValue(static_cast<int>(spec.priority));
        query.addBindValue(QString::fromStdString(encodeIds(spec.affinity)));
        query.addBindValue(QString::fromStdString(encodeIds(spec.antiAffinity)));
        if (!query.exec()) return storage("insert resource spec", query.lastError());
    }
    {
        QSqlQuery query(database_.db());
        const auto prepared = database_.prepare(
            query,
            QStringLiteral("INSERT INTO resource_status (resource_id, observed, since, detail,"
                           " placed_on, generation) VALUES (?, ?, ?, ?, NULL, 1)"));
        if (!prepared) return prepared.error();
        query.addBindValue(idVariant(id));
        query.addBindValue(static_cast<int>(ObservedState::Pending));
        query.addBindValue(static_cast<qlonglong>(now));
        query.addBindValue(QStringLiteral("en attente de placement"));
        if (!query.exec()) return storage("insert resource status", query.lastError());
    }
    for (const auto& [key, value] : spec.tags) {
        QSqlQuery query(database_.db());
        const auto prepared = database_.prepare(
            query, QStringLiteral("INSERT INTO resource_tags (resource_id, key, value)"
                                  " VALUES (?, ?, ?)"));
        if (!prepared) return prepared.error();
        query.addBindValue(idVariant(id));
        query.addBindValue(QString::fromStdString(key));
        query.addBindValue(QString::fromStdString(value));
        if (!query.exec()) return storage("insert resource tag", query.lastError());
    }
    const auto family = insertFamilyRow(id, tenant, spec);
    if (!family) return family.error();

    if (!idempotencyKey.empty()) {
        QSqlQuery query(database_.db());
        const auto prepared = database_.prepare(
            query, QStringLiteral("INSERT INTO idempotency_keys (tenant_id, key, fingerprint,"
                                  " resource_id, created_at) VALUES (?, ?, ?, ?, ?)"));
        if (!prepared) return prepared.error();
        query.addBindValue(idVariant(tenant));
        query.addBindValue(QString::fromStdString(idempotencyKey));
        query.addBindValue(QString::fromStdString(print));
        query.addBindValue(idVariant(id));
        query.addBindValue(static_cast<qlonglong>(now));
        if (!query.exec()) return storage("insert idempotency key", query.lastError());
    }
    const auto committed = transaction.commit();
    if (!committed) return committed.error();
    return id;
}

// ---------------------------------------------------------------------------
// Loading
// ---------------------------------------------------------------------------

namespace {

const char* const kResourceSelect =
    "SELECT r.id, r.tenant_id, r.project_id, r.deployment_id, r.kind, r.name, r.created_at,"
    " r.updated_at, s.desired, s.image, s.template, s.zone, s.cpu_milli, s.ram_mib,"
    " s.storage_mib, s.pinned_host, s.priority, s.affinity, s.anti_affinity, st.observed,"
    " st.since, st.detail, st.placed_on, n.cidr, pa.address, d.desired_instances"
    " FROM resources r"
    " JOIN resource_specs s ON s.resource_id = r.id"
    " JOIN resource_status st ON st.resource_id = r.id"
    " LEFT JOIN networks n ON n.resource_id = r.id"
    " LEFT JOIN public_addresses pa ON pa.resource_id = r.id"
    " LEFT JOIN deployments d ON d.resource_id = r.id";

}  // namespace

contracts::Result<std::vector<ResourceStore::LoadedRow>> ResourceStore::loadRows(
    const QString& whereSql, const std::vector<QVariant>& binds, std::size_t limit) const {
    QSqlQuery query(database_.db());
    QString sql = QString::fromLatin1(kResourceSelect) + QStringLiteral(" WHERE ") + whereSql +
                  QStringLiteral(" ORDER BY r.created_at, r.id");
    if (limit > 0) sql += QStringLiteral(" LIMIT ") + QString::number(limit);
    const auto prepared = database_.prepare(query, sql);
    if (!prepared) return prepared.error();
    for (const QVariant& bind : binds) query.addBindValue(bind);
    if (!query.exec()) return storage("load resources", query.lastError());

    std::vector<LoadedRow> rows;
    while (query.next()) {
        LoadedRow row;
        ResourceFields& fields = row.fields;
        fields.id = idFromBytes<ResourceTag>(query.value(0).toByteArray());
        fields.tenant = idFromBytes<TenantTag>(query.value(1).toByteArray());
        fields.project = optionalIdFromVariant<ProjectTag>(query.value(2));
        fields.deployment = optionalIdFromVariant<DeploymentTag>(query.value(3));
        fields.spec.kind = static_cast<ResourceKind>(query.value(4).toInt());
        fields.spec.name = query.value(5).toString().toStdString();
        fields.createdAt = toI64(query.value(6));
        fields.updatedAt = toI64(query.value(7));
        fields.spec.desired = static_cast<DesiredState>(query.value(8).toInt());
        fields.spec.image = query.value(9).toString().toStdString();
        fields.spec.templateName = query.value(10).toString().toStdString();
        fields.spec.availabilityZone = query.value(11).toString().toStdString();
        fields.spec.requested.cpuMilli = toI64(query.value(12));
        fields.spec.requested.ramMiB = toI64(query.value(13));
        fields.spec.requested.storageMiB = toI64(query.value(14));
        fields.spec.pinnedHost = optionalIdFromVariant<HostTag>(query.value(15));
        fields.spec.priority = query.value(16).toInt();
        fields.spec.affinity = decodeIds(query.value(17).toString().toStdString());
        fields.spec.antiAffinity = decodeIds(query.value(18).toString().toStdString());
        fields.status.observed = static_cast<ObservedState>(query.value(19).toInt());
        fields.status.since = toI64(query.value(20));
        fields.status.detail = query.value(21).toString().toStdString();
        fields.status.placedOn = optionalIdFromVariant<HostTag>(query.value(22));
        row.extras.cidr = query.value(23).toString().toStdString();
        row.extras.address = query.value(24).toString().toStdString();
        row.extras.desiredInstances =
            static_cast<std::size_t>(std::max<qint64>(0, toI64(query.value(25))));
        rows.push_back(std::move(row));
    }
    return rows;
}

namespace {

contracts::Result<void> attachTags(EngineDatabase& database, const TenantId& tenant,
                                   std::vector<ResourceStore::LoadedRow>& rows) {
    if (rows.empty()) return {};
    QSqlQuery query(database.db());
    const auto prepared = database.prepare(
        query, QStringLiteral("SELECT t.resource_id, t.key, t.value FROM resource_tags t"
                              " JOIN resources r ON r.id = t.resource_id WHERE r.tenant_id = ?"));
    if (!prepared) return prepared.error();
    query.addBindValue(idVariant(tenant));
    if (!query.exec()) return Error(ErrorCode::StorageFailure, "load tags: " +
                                                                  query.lastError().text().toStdString());
    std::map<QByteArray, ResourceFields*> byId;
    for (auto& row : rows) byId.insert({idBytes(row.fields.id), &row.fields});
    while (query.next()) {
        const auto it = byId.find(query.value(0).toByteArray());
        if (it == byId.end()) continue;
        it->second->tags[query.value(1).toString().toStdString()] =
            query.value(2).toString().toStdString();
    }
    return {};
}

}  // namespace

contracts::Result<void> attachHistory(EngineDatabase& database, const TenantId& tenant,
                                     std::vector<ResourceStore::LoadedRow>& rows) {
    (void)tenant;
    if (rows.empty()) return {};
    std::map<QByteArray, ResourceFields*> byId;
    for (auto& row : rows) byId.insert({idBytes(row.fields.id), &row.fields});

    QSqlQuery query(database.db());
    if (!query.exec(QStringLiteral("SELECT resource_id, at, from_state, to_state, reason"
                                   " FROM resource_state_history ORDER BY at, id"))) {
        return Error(ErrorCode::StorageFailure,
                     "load history: " + query.lastError().text().toStdString());
    }
    while (query.next()) {
        const auto it = byId.find(query.value(0).toByteArray());
        if (it == byId.end()) continue;
        StateTransition transition;
        transition.at = toI64(query.value(1));
        transition.from = static_cast<ObservedState>(query.value(2).toInt());
        transition.to = static_cast<ObservedState>(query.value(3).toInt());
        transition.reason = query.value(4).toString().toStdString();
        it->second->status.history.push_back(std::move(transition));
    }
    return {};
}

/// Deployments report how many of their instances are currently observed Running.
contracts::Result<void> attachDeploymentHealth(EngineDatabase& database, const TenantId& tenant,
                                               std::vector<ResourceStore::LoadedRow>& rows) {
    for (auto& row : rows) {
        if (row.fields.spec.kind != ResourceKind::Deployment) continue;
        QSqlQuery query(database.db());
        const auto prepared = database.prepare(
            query, QStringLiteral("SELECT COUNT(*) FROM resources r JOIN resource_status st"
                                  " ON st.resource_id = r.id WHERE r.tenant_id = ?"
                                  " AND r.deployment_id = ? AND st.observed = ?"));
        if (!prepared) return prepared.error();
        query.addBindValue(idVariant(tenant));
        query.addBindValue(idVariant(row.fields.id));
        query.addBindValue(static_cast<int>(ObservedState::Running));
        if (!query.exec()) {
            return Error(ErrorCode::StorageFailure,
                         "count healthy instances: " + query.lastError().text().toStdString());
        }
        if (query.next()) {
            row.extras.healthyInstances =
                static_cast<std::size_t>(std::max<qint64>(0, query.value(0).toLongLong()));
        }
    }
    return {};
}

contracts::Result<std::vector<std::unique_ptr<IResource>>> ResourceStore::list(
    const TenantId& tenant, const ResourceFilter& filter) const {
    if (!tenant.isValid()) return invalid("tenant is required");

    QString where = QStringLiteral("r.tenant_id = ?");
    std::vector<QVariant> binds{idVariant(tenant)};
    if (filter.kind.has_value()) {
        where += QStringLiteral(" AND r.kind = ?");
        binds.push_back(static_cast<int>(*filter.kind));
    }
    if (filter.desired.has_value()) {
        where += QStringLiteral(" AND s.desired = ?");
        binds.push_back(static_cast<int>(*filter.desired));
    }
    if (filter.observed.has_value()) {
        where += QStringLiteral(" AND st.observed = ?");
        binds.push_back(static_cast<int>(*filter.observed));
    }
    if (filter.project.has_value()) {
        where += QStringLiteral(" AND r.project_id = ?");
        binds.push_back(idVariant(*filter.project));
    }
    for (const auto& [key, value] : filter.tags) {
        where += QStringLiteral(
            " AND EXISTS (SELECT 1 FROM resource_tags rt WHERE rt.resource_id = r.id"
            " AND rt.key = ? AND rt.value = ?)");
        binds.push_back(QString::fromStdString(key));
        binds.push_back(QString::fromStdString(value));
    }
    const std::size_t limit = filter.limit == 0 ? 200 : std::min<std::size_t>(filter.limit, 1000);

    auto rows = loadRows(where, binds, limit);
    if (!rows) return Error(rows.error());
    const auto tagged = attachTags(database_, tenant, rows.value());
    if (!tagged) return tagged.error();
    const auto health = attachDeploymentHealth(database_, tenant, rows.value());
    if (!health) return health.error();

    std::vector<std::unique_ptr<IResource>> resources;
    resources.reserve(rows.value().size());
    for (auto& row : rows.value()) {
        resources.push_back(makeResource(std::move(row.fields), row.extras));
    }
    return resources;
}

contracts::Result<std::unique_ptr<IResource>> ResourceStore::get(const TenantId& tenant,
                                                                const ResourceId& id) const {
    if (!tenant.isValid()) return invalid("tenant is required");
    auto rows = loadRows(QStringLiteral("r.tenant_id = ? AND r.id = ?"),
                         {idVariant(tenant), idVariant(id)});
    if (!rows) return Error(rows.error());
    if (rows.value().empty()) return notFound();

    const auto tagged = attachTags(database_, tenant, rows.value());
    if (!tagged) return tagged.error();
    const auto health = attachDeploymentHealth(database_, tenant, rows.value());
    if (!health) return health.error();
    auto& row = rows.value().front();
    const auto history = attachHistory(database_, tenant, rows.value());
    if (!history) return history.error();
    return makeResource(std::move(row.fields), row.extras);
}

contracts::Result<void> ResourceStore::setDesired(const TenantId& tenant, const ResourceId& id,
                                                  DesiredState desired) {
    QSqlQuery query(database_.db());
    const auto prepared = database_.prepare(
        query,
        QStringLiteral("UPDATE resource_specs SET desired = ? WHERE resource_id = ?"
                       " AND EXISTS (SELECT 1 FROM resources r WHERE r.id = ? AND r.tenant_id = ?)"));
    if (!prepared) return prepared.error();
    query.addBindValue(static_cast<int>(desired));
    query.addBindValue(idVariant(id));
    query.addBindValue(idVariant(id));
    query.addBindValue(idVariant(tenant));
    if (!query.exec()) return storage("set desired state", query.lastError());
    if (query.numRowsAffected() == 0) return notFound();
    return {};
}

contracts::Result<void> ResourceStore::updateStatus(const TenantId& tenant, const ResourceId& id,
                                                    const ResourceStatus& observed) {
    QSqlQuery read(database_.db());
    const auto preparedRead = database_.prepare(
        read, QStringLiteral("SELECT st.observed, st.detail, st.placed_on FROM resource_status st"
                             " JOIN resources r ON r.id = st.resource_id"
                             " WHERE r.id = ? AND r.tenant_id = ?"));
    if (!preparedRead) return preparedRead.error();
    read.addBindValue(idVariant(id));
    read.addBindValue(idVariant(tenant));
    if (!read.exec()) return storage("read status", read.lastError());
    if (!read.next()) return notFound();

    const auto previous = static_cast<ObservedState>(read.value(0).toInt());
    const std::string previousDetail = read.value(1).toString().toStdString();
    const auto previousHost = optionalIdFromVariant<HostTag>(read.value(2));
    read.finish();

    const bool changed = previous != observed.observed || previousDetail != observed.detail ||
                         previousHost != observed.placedOn;
    if (!changed) return {};

    Transaction transaction(database_);
    {
        QSqlQuery query(database_.db());
        const auto prepared = database_.prepare(
            query,
            QStringLiteral("UPDATE resource_status SET observed = ?, since = ?, detail = ?,"
                           " placed_on = ? WHERE resource_id = ?"));
        if (!prepared) return prepared.error();
        query.addBindValue(static_cast<int>(observed.observed));
        query.addBindValue(static_cast<qlonglong>(observed.since));
        query.addBindValue(QString::fromStdString(observed.detail));
        query.addBindValue(optionalIdVariant(observed.placedOn));
        query.addBindValue(idVariant(id));
        if (!query.exec()) return storage("update status", query.lastError());
    }
    {
        QSqlQuery query(database_.db());
        const auto prepared = database_.prepare(
            query,
            QStringLiteral("INSERT INTO resource_state_history (resource_id, at, from_state,"
                           " to_state, reason) VALUES (?, ?, ?, ?, ?)"));
        if (!prepared) return prepared.error();
        query.addBindValue(idVariant(id));
        query.addBindValue(static_cast<qlonglong>(observed.since));
        query.addBindValue(static_cast<int>(previous));
        query.addBindValue(static_cast<int>(observed.observed));
        query.addBindValue(QString::fromStdString(observed.detail));
        if (!query.exec()) return storage("insert history", query.lastError());
    }
    {
        QSqlQuery query(database_.db());
        const auto prepared = database_.prepare(
            query, QStringLiteral("UPDATE resources SET updated_at = ? WHERE id = ?"));
        if (!prepared) return prepared.error();
        query.addBindValue(static_cast<qlonglong>(observed.since));
        query.addBindValue(idVariant(id));
        if (!query.exec()) return storage("touch resource", query.lastError());
    }
    return transaction.commit();
}

contracts::Result<void> ResourceStore::remove(const TenantId& tenant, const ResourceId& id) {
    Transaction transaction(database_);
    {
        QSqlQuery place(database_.db());
        const auto prepared = database_.prepare(
            place, QStringLiteral("DELETE FROM placements WHERE resource_id = ? AND tenant_id = ?"));
        if (!prepared) return prepared.error();
        place.addBindValue(idVariant(id));
        place.addBindValue(idVariant(tenant));
        if (!place.exec()) return storage("delete placement", place.lastError());
    }
    QSqlQuery query(database_.db());
    const auto prepared = database_.prepare(
        query, QStringLiteral("DELETE FROM resources WHERE id = ? AND tenant_id = ?"));
    if (!prepared) return prepared.error();
    query.addBindValue(idVariant(id));
    query.addBindValue(idVariant(tenant));
    if (!query.exec()) return storage("delete resource", query.lastError());
    if (query.numRowsAffected() == 0) return notFound();
    return transaction.commit();
}

// ---------------------------------------------------------------------------
// Placements
// ---------------------------------------------------------------------------

contracts::Result<void> ResourceStore::place(const PlacementRecord& placement) {
    Transaction transaction(database_);
    QSqlQuery owned(database_.db());
    const auto preparedOwned = database_.prepare(
        owned, QStringLiteral("SELECT 1 FROM resources WHERE id = ? AND tenant_id = ?"));
    if (!preparedOwned) return preparedOwned.error();
    owned.addBindValue(idVariant(placement.resource));
    owned.addBindValue(idVariant(placement.tenant));
    if (!owned.exec()) return storage("check resource owner", owned.lastError());
    if (!owned.next()) return notFound();
    owned.finish();
    {
        QSqlQuery query(database_.db());
        const auto prepared = database_.prepare(
            query,
            QStringLiteral("INSERT OR REPLACE INTO placements (resource_id, tenant_id, host_id,"
                           " strategy, explanation, priority, at) VALUES (?, ?, ?, ?, ?, ?, ?)"));
        if (!prepared) return prepared.error();
        query.addBindValue(idVariant(placement.resource));
        query.addBindValue(idVariant(placement.tenant));
        query.addBindValue(idVariant(placement.host));
        query.addBindValue(QString::fromStdString(placement.strategy));
        query.addBindValue(QString::fromStdString(placement.explanation));
        query.addBindValue(static_cast<int>(placement.priority));
        query.addBindValue(static_cast<qlonglong>(placement.at));
        if (!query.exec()) return storage("insert placement", query.lastError());
    }
    {
        QSqlQuery query(database_.db());
        const auto prepared = database_.prepare(
            query, QStringLiteral("UPDATE resource_status SET placed_on = ? WHERE resource_id = ?"));
        if (!prepared) return prepared.error();
        query.addBindValue(idVariant(placement.host));
        query.addBindValue(idVariant(placement.resource));
        if (!query.exec()) return storage("update placement status", query.lastError());
    }
    return transaction.commit();
}

contracts::Result<void> ResourceStore::unplace(const TenantId& tenant, const ResourceId& id) {
    Transaction transaction(database_);
    {
        QSqlQuery query(database_.db());
        const auto prepared = database_.prepare(
            query, QStringLiteral("DELETE FROM placements WHERE resource_id = ? AND tenant_id = ?"));
        if (!prepared) return prepared.error();
        query.addBindValue(idVariant(id));
        query.addBindValue(idVariant(tenant));
        if (!query.exec()) return storage("delete placement", query.lastError());
    }
    {
        QSqlQuery query(database_.db());
        const auto prepared = database_.prepare(
            query, QStringLiteral("UPDATE resource_status SET placed_on = NULL"
                                  " WHERE resource_id = ?"));
        if (!prepared) return prepared.error();
        query.addBindValue(idVariant(id));
        if (!query.exec()) return storage("clear placement status", query.lastError());
    }
    return transaction.commit();
}

contracts::Result<std::vector<PlacementRecord>> ResourceStore::placements() const {
    QSqlQuery query(database_.db());
    if (!query.exec(QStringLiteral(
            "SELECT resource_id, tenant_id, host_id, strategy, explanation, priority, at"
            " FROM placements ORDER BY at, resource_id"))) {
        return storage("list placements", query.lastError());
    }
    std::vector<PlacementRecord> result;
    while (query.next()) {
        PlacementRecord record;
        record.resource = idFromBytes<ResourceTag>(query.value(0).toByteArray());
        record.tenant = idFromBytes<TenantTag>(query.value(1).toByteArray());
        record.host = idFromBytes<HostTag>(query.value(2).toByteArray());
        record.strategy = query.value(3).toString().toStdString();
        record.explanation = query.value(4).toString().toStdString();
        record.priority = query.value(5).toInt();
        record.at = toI64(query.value(6));
        result.push_back(std::move(record));
    }
    return result;
}

// ---------------------------------------------------------------------------
// Networks and addresses
// ---------------------------------------------------------------------------

contracts::Result<void> ResourceStore::setNetworkCidr(const TenantId& tenant,
                                                      const ResourceId& network,
                                                      const std::string& cidr) {
    const auto parsed = f2::Cidr::parse(cidr);
    if (!parsed) return invalid("invalid network CIDR: " + cidr);
    QSqlQuery query(database_.db());
    const auto prepared = database_.prepare(
        query, QStringLiteral("UPDATE networks SET cidr = ? WHERE resource_id = ?"
                              " AND tenant_id = ?"));
    if (!prepared) return prepared.error();
    query.addBindValue(QString::fromStdString(parsed.value().toString()));
    query.addBindValue(idVariant(network));
    query.addBindValue(idVariant(tenant));
    if (!query.exec()) return storage("update network CIDR", query.lastError());
    if (query.numRowsAffected() == 0) return notFound();
    return {};
}

contracts::Result<std::string> ResourceStore::allocateAddress(const TenantId& tenant,
                                                              const ResourceId& network,
                                                              const ResourceId& owner) {
    QSqlQuery networkQuery(database_.db());
    const auto preparedNetwork = database_.prepare(
        networkQuery, QStringLiteral("SELECT cidr FROM networks WHERE resource_id = ?"
                                     " AND tenant_id = ?"));
    if (!preparedNetwork) return preparedNetwork.error();
    networkQuery.addBindValue(idVariant(network));
    networkQuery.addBindValue(idVariant(tenant));
    if (!networkQuery.exec()) return storage("read network", networkQuery.lastError());
    if (!networkQuery.next()) return notFound();
    const std::string cidrText = networkQuery.value(0).toString().toStdString();
    networkQuery.finish();

    QSqlQuery subnetQuery(database_.db());
    const auto preparedSubnet = database_.prepare(
        subnetQuery, QStringLiteral("SELECT id FROM subnets WHERE network_id = ?"
                                    " AND tenant_id = ?"));
    if (!preparedSubnet) return preparedSubnet.error();
    subnetQuery.addBindValue(idVariant(network));
    subnetQuery.addBindValue(idVariant(tenant));
    if (!subnetQuery.exec()) return storage("read subnet", subnetQuery.lastError());
    if (!subnetQuery.next()) return Error(ErrorCode::Internal, "network has no subnet");
    const QByteArray subnetBytes = subnetQuery.value(0).toByteArray();
    subnetQuery.finish();

    auto parsed = f2::Cidr::parse(cidrText);
    if (!parsed) return Error(ErrorCode::StorageFailure, "stored network CIDR is invalid");

    f2::Ipam ipam(parsed.value());
    {
        QSqlQuery existing(database_.db());
        const auto prepared = database_.prepare(
            existing, QStringLiteral("SELECT address, resource_id, reserved, expires_at"
                                     " FROM ip_allocations WHERE subnet_id = ?"));
        if (!prepared) return prepared.error();
        existing.addBindValue(QVariant(subnetBytes));
        if (!existing.exec()) return storage("read allocations", existing.lastError());
        while (existing.next()) {
            const auto address = f2::IPv4Address::parse(existing.value(0).toString().toStdString());
            if (!address) continue;
            const auto holder = optionalIdFromVariant<ResourceTag>(existing.value(1));
            (void)ipam.reserve(address.value(), holder.value_or(ResourceId{}),
                               toI64(existing.value(3)));
        }
    }

    const Tick lease = 0;
    auto allocated = ipam.allocate(owner, lease);
    if (!allocated) return Error(allocated.error());

    QSqlQuery insert(database_.db());
    const auto preparedInsert = database_.prepare(
        insert, QStringLiteral("INSERT INTO ip_allocations (subnet_id, address, tenant_id,"
                               " resource_id, reserved, expires_at) VALUES (?, ?, ?, ?, ?, ?)"));
    if (!preparedInsert) return preparedInsert.error();
    insert.addBindValue(QVariant(subnetBytes));
    insert.addBindValue(QString::fromStdString(allocated.value().address));
    insert.addBindValue(idVariant(tenant));
    insert.addBindValue(idVariant(owner));
    insert.addBindValue(allocated.value().reserved ? 1 : 0);
    insert.addBindValue(static_cast<qlonglong>(allocated.value().reservedUntil));
    if (!insert.exec()) return storage("insert allocation", insert.lastError());
    return allocated.value().address;
}

contracts::Result<std::vector<IpRecord>> ResourceStore::addresses(const TenantId& tenant,
                                                                  const ResourceId& network) const {
    QSqlQuery query(database_.db());
    const auto prepared = database_.prepare(
        query,
        QStringLiteral("SELECT a.address, a.resource_id, a.reserved, a.expires_at"
                       " FROM ip_allocations a"
                       " JOIN subnets s ON s.id = a.subnet_id"
                       " WHERE s.network_id = ? AND a.tenant_id = ? ORDER BY a.address"));
    if (!prepared) return prepared.error();
    query.addBindValue(idVariant(network));
    query.addBindValue(idVariant(tenant));
    if (!query.exec()) return storage("list allocations", query.lastError());
    std::vector<IpRecord> result;
    while (query.next()) {
        IpRecord record;
        record.address = query.value(0).toString().toStdString();
        record.owner = optionalIdFromVariant<ResourceTag>(query.value(1));
        record.reserved = query.value(2).toInt() != 0;
        record.expiresAt = toI64(query.value(3));
        result.push_back(std::move(record));
    }
    return result;
}

// ---------------------------------------------------------------------------
// Deployments
// ---------------------------------------------------------------------------

contracts::Result<void> ResourceStore::saveDeployment(const DeploymentRecord& deployment) {
    QSqlQuery query(database_.db());
    const auto prepared = database_.prepare(
        query,
        QStringLiteral("INSERT OR REPLACE INTO deployments (resource_id, tenant_id,"
                       " desired_instances, min_instances, max_instances, up_threshold,"
                       " down_threshold, cooldown_ms, template_name, version, previous_version)"
                       " VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));
    if (!prepared) return prepared.error();
    query.addBindValue(idVariant(deployment.id));
    query.addBindValue(idVariant(deployment.tenant));
    query.addBindValue(deployment.desiredInstances);
    query.addBindValue(deployment.minInstances);
    query.addBindValue(deployment.maxInstances);
    query.addBindValue(deployment.upThresholdPercent);
    query.addBindValue(deployment.downThresholdPercent);
    query.addBindValue(static_cast<qlonglong>(deployment.cooldownMs));
    query.addBindValue(QString::fromStdString(deployment.templateName));
    query.addBindValue(QString::fromStdString(deployment.version));
    query.addBindValue(QString::fromStdString(deployment.previousVersion));
    if (!query.exec()) return storage("save deployment", query.lastError());
    return {};
}

contracts::Result<DeploymentRecord> ResourceStore::deployment(const TenantId& tenant,
                                                             const DeploymentId& id) const {
    QSqlQuery query(database_.db());
    const auto prepared = database_.prepare(
        query, QStringLiteral("SELECT desired_instances, min_instances, max_instances,"
                              " up_threshold, down_threshold, cooldown_ms, template_name,"
                              " version, previous_version FROM deployments"
                              " WHERE resource_id = ? AND tenant_id = ?"));
    if (!prepared) return prepared.error();
    query.addBindValue(idVariant(id));
    query.addBindValue(idVariant(tenant));
    if (!query.exec()) return storage("read deployment", query.lastError());
    if (!query.next()) return notFound();
    DeploymentRecord record;
    record.id = id;
    record.tenant = tenant;
    record.desiredInstances = query.value(0).toInt();
    record.minInstances = query.value(1).toInt();
    record.maxInstances = query.value(2).toInt();
    record.upThresholdPercent = query.value(3).toInt();
    record.downThresholdPercent = query.value(4).toInt();
    record.cooldownMs = toI64(query.value(5));
    record.templateName = query.value(6).toString().toStdString();
    record.version = query.value(7).toString().toStdString();
    record.previousVersion = query.value(8).toString().toStdString();
    return record;
}

contracts::Result<std::vector<ResourceId>> ResourceStore::instances(const TenantId& tenant,
                                                                    const DeploymentId& deployment) const {
    QSqlQuery query(database_.db());
    const auto prepared = database_.prepare(
        query, QStringLiteral("SELECT id FROM resources WHERE tenant_id = ? AND deployment_id = ?"
                              " ORDER BY created_at, id"));
    if (!prepared) return prepared.error();
    query.addBindValue(idVariant(tenant));
    query.addBindValue(idVariant(deployment));
    if (!query.exec()) return storage("list deployment instances", query.lastError());
    std::vector<ResourceId> result;
    while (query.next()) result.push_back(idFromBytes<ResourceTag>(query.value(0).toByteArray()));
    return result;
}

contracts::Result<std::size_t> ResourceStore::instanceCount(
    const TenantId& tenant, const DeploymentId& deployment,
    std::optional<ObservedState> only) const {
    QSqlQuery query(database_.db());
    QString sql =
        QStringLiteral("SELECT COUNT(*) FROM resources r JOIN resource_status st"
                       " ON st.resource_id = r.id WHERE r.tenant_id = ? AND r.deployment_id = ?");
    if (only.has_value()) sql += QStringLiteral(" AND st.observed = ?");
    const auto prepared = database_.prepare(query, sql);
    if (!prepared) return prepared.error();
    query.addBindValue(idVariant(tenant));
    query.addBindValue(idVariant(deployment));
    if (only.has_value()) query.addBindValue(static_cast<int>(*only));
    if (!query.exec()) return storage("count instances", query.lastError());
    if (!query.next()) return std::size_t{0};
    return static_cast<std::size_t>(query.value(0).toLongLong());
}

// ---------------------------------------------------------------------------
// Chaos journal
// ---------------------------------------------------------------------------

contracts::Result<void> ResourceStore::appendEvent(const SimulationEvent& event,
                                                  std::uint64_t seed) {
    QSqlQuery query(database_.db());
    const auto prepared = database_.prepare(
        query, QStringLiteral("INSERT OR REPLACE INTO chaos_events (sequence, at, type, subject,"
                              " detail, seed) VALUES (?, ?, ?, ?, ?, ?)"));
    if (!prepared) return prepared.error();
    query.addBindValue(static_cast<qint64>(event.sequence));
    query.addBindValue(static_cast<qlonglong>(event.at));
    query.addBindValue(QString::fromStdString(event.type));
    query.addBindValue(QString::fromStdString(event.subject));
    query.addBindValue(QString::fromStdString(event.detail));
    query.addBindValue(static_cast<qint64>(seed));
    if (!query.exec()) return storage("append chaos event", query.lastError());
    return {};
}

contracts::Result<std::vector<SimulationEvent>> ResourceStore::events() const {
    QSqlQuery query(database_.db());
    if (!query.exec(QStringLiteral("SELECT sequence, at, type, subject, detail FROM chaos_events"
                                   " ORDER BY sequence"))) {
        return storage("list chaos events", query.lastError());
    }
    std::vector<SimulationEvent> result;
    while (query.next()) {
        SimulationEvent event;
        event.sequence = static_cast<std::uint64_t>(query.value(0).toLongLong());
        event.at = toI64(query.value(1));
        event.type = query.value(2).toString().toStdString();
        event.subject = query.value(3).toString().toStdString();
        event.detail = query.value(4).toString().toStdString();
        result.push_back(std::move(event));
    }
    return result;
}

}  // namespace nimbus::f1
