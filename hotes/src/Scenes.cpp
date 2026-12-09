#include "nimbus/hotes/Scenes.hpp"

#include <QDir>
#include <QTemporaryDir>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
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
#include "nimbus/f11/ChaosGenerator.hpp"
#include "nimbus/hotes/Simulation.hpp"

namespace nimbus::hotes {
namespace {

using namespace contracts;

constexpr std::uint64_t kSceneSalt = 0x9E3779B97F4A7C15ULL;

template <class Id>
Id nextId(SeededIdGenerator& ids) {
    return makeId<Id>(ids);
}

std::string escapeJson(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 8);
    for (const char c : text) {
        switch (c) {
            case '"':
                out += "\\\"";
                break;
            case '\\':
                out += "\\\\";
                break;
            case '\n':
                out += "\\n";
                break;
            default:
                out += c;
                break;
        }
    }
    return out;
}

void publishEvent(TranscriptSink& sink, Tick at, std::string type, std::string subject,
          std::string detail) {
    SimulationEvent event;
    event.at = at;
    event.type = std::move(type);
    event.subject = std::move(subject);
    event.detail = std::move(detail);
    sink.publish(event);
}

struct Recorder {
    SceneReport& report;

    void check(std::string label, bool passed, std::string detail = {}) {
        report.checks.push_back(SceneCheck{std::move(label), passed, std::move(detail)});
    }

    void decision(std::string text) { report.decisions.push_back(std::move(text)); }
};

std::size_t countEvents(const TranscriptSink& sink, std::string_view type) {
    std::size_t count = 0;
    for (const auto& event : sink.events()) {
        if (event.type == type) ++count;
    }
    return count;
}

bool containsPlacement(const std::vector<SimulatedPlacement>& placements,
                       const ResourceId& resource) {
    return std::any_of(placements.begin(), placements.end(),
                       [&resource](const SimulatedPlacement& placement) {
                           return placement.resource == resource;
                       });
}

// ---------------------------------------------------------------------------
// Scene 1 - opening the region.
// ---------------------------------------------------------------------------

ResourceSpec vmSpec(const std::string& name, const std::optional<ProjectId>& project,
                    std::string zone) {
    ResourceSpec spec;
    spec.kind = ResourceKind::VirtualMachine;
    spec.desired = DesiredState::Running;
    spec.name = name;
    spec.image = "nimbus/debian:12";
    spec.templateName = "standard-1";
    spec.availabilityZone = std::move(zone);
    spec.requested = Capacity{1000, 1024, 10240};
    if (project.has_value()) spec.tags["nimbus/project"] = project->toString();
    return spec;
}

ResourceSpec networkSpec(const std::string& name, const std::string& cidr, std::string zone) {
    ResourceSpec spec;
    spec.kind = ResourceKind::Network;
    spec.desired = DesiredState::Running;
    spec.name = name;
    spec.availabilityZone = std::move(zone);
    spec.tags["nimbus/cidr"] = cidr;
    return spec;
}

SceneReport runRegionOpening(std::uint64_t seed) {
    SceneReport report;
    report.scene = SceneId::RegionOpening;
    report.title = sceneTitle(report.scene);
    report.seed = seed;
    Recorder rec{report};
    TranscriptSink sink;

    ManualSimClock clock(0);
    SeededIdGenerator ids(seed);
    QTemporaryDir directory;
    if (!directory.isValid()) {
        rec.check("répertoire SQLite temporaire", false, "QTemporaryDir invalide");
        report.events = sink.events();
        return report;
    }

    const QString databasePath = QDir(directory.path()).filePath(QStringLiteral("engine.sqlite"));
    auto opened = f1::EngineDatabase::open(databasePath);
    rec.check("base moteur SQLite ouverte", opened.isOk(),
              opened.isOk() ? std::string{} : opened.error().detail);
    if (!opened.isOk()) {
        report.events = sink.events();
        return report;
    }
    f1::EngineDatabase& database = opened.value();
    f1::ResourceStore store(database, ids, clock);

    const TenantId alpha = nextId<TenantId>(ids);
    const TenantId beta = nextId<TenantId>(ids);
    const ProjectId projectAlpha = nextId<ProjectId>(ids);
    const ProjectId projectBeta = nextId<ProjectId>(ids);

    auto tenantA = store.upsertTenant(alpha, "Locataire Alpha");
    auto tenantB = store.upsertTenant(beta, "Locataire Beta");
    rec.check("locataires enregistrés", tenantA.isOk() && tenantB.isOk(),
              tenantA.isOk() ? std::string{} : tenantA.error().detail);
    auto projectA = store.upsertProject(projectAlpha, alpha, "projet-alpha");
    auto projectB = store.upsertProject(projectBeta, beta, "projet-beta");
    rec.check("projets enregistrés", projectA.isOk() && projectB.isOk(),
              projectA.isOk() ? std::string{} : projectA.error().detail);
    if (!tenantA.isOk() || !tenantB.isOk() || !projectA.isOk() || !projectB.isOk()) {
        report.events = sink.events();
        return report;
    }

    // CIDR validation before persistence: an invalid prefix is refused, an
    // overlapping block is refused, the two tenant blocks are disjoint.
    auto invalidCidr = f2::Cidr::parse("10.10.0.0/33");
    rec.check("CIDR invalide refusé", !invalidCidr.isOk(), "10.10.0.0/33 hors 0..32");
    rec.decision("refus: 10.10.0.0/33 n'est pas un préfixe IPv4 valide; aucun réseau créé");
    publishEvent(sink, clock.now(), "network.refused", "10.10.0.0/33",
         "{\"reason\":\"préfixe hors 0..32\"}");

    auto alphaBlock = f2::Cidr::parse("10.10.0.0/24");
    auto betaBlock = f2::Cidr::parse("10.20.0.0/24");
    auto overlapping = f2::Cidr::parse("10.10.0.128/25");
    rec.check("plages des deux locataires disjointes",
              alphaBlock.isOk() && betaBlock.isOk() && !alphaBlock.value().overlaps(betaBlock.value()));
    rec.check("chevauchement CIDR détecté",
              alphaBlock.isOk() && overlapping.isOk() &&
                  alphaBlock.value().overlaps(overlapping.value()));
    rec.decision(
        "refus: 10.10.0.128/25 chevauche le réseau Alpha 10.10.0.0/24; aucun réseau créé");
    publishEvent(sink, clock.now(), "network.refused", "10.10.0.128/25",
         "{\"reason\":\"chevauchement avec 10.10.0.0/24\"}");
    if (!alphaBlock.isOk() || !betaBlock.isOk() || !overlapping.isOk()) {
        report.events = sink.events();
        return report;
    }

    auto alphaNetwork = store.create(alpha, networkSpec("net-alpha", "10.10.0.0/24", "Zone Alpha"),
                                     "net-alpha");
    auto betaNetwork = store.create(beta, networkSpec("net-beta", "10.20.0.0/24", "Zone B"),
                                    "net-beta");
    rec.check("réseaux privés créés", alphaNetwork.isOk() && betaNetwork.isOk(),
              alphaNetwork.isOk() ? std::string{} : alphaNetwork.error().detail);
    if (!alphaNetwork.isOk() || !betaNetwork.isOk()) {
        report.events = sink.events();
        return report;
    }
    publishEvent(sink, clock.now(), "network.created", "net-alpha",
         "{\"tenant\":\"" + escapeJson(alpha.toString()) + "\",\"cidr\":\"10.10.0.0/24\"}");
    publishEvent(sink, clock.now(), "network.created", "net-beta",
         "{\"tenant\":\"" + escapeJson(beta.toString()) + "\",\"cidr\":\"10.20.0.0/24\"}");

    // First machines, two per tenant, with validated images and templates.
    std::vector<ResourceId> alphaVms;
    std::vector<ResourceId> betaVms;
    for (int index = 1; index <= 2; ++index) {
        const std::string name = "vm-alpha-" + std::to_string(index);
        auto created = store.create(alpha, vmSpec(name, projectAlpha, "Zone Alpha"),
                                    "alpha-" + std::to_string(index));
        rec.check("machine " + name + " créée", created.isOk(),
                  created.isOk() ? std::string{} : created.error().detail);
        if (!created.isOk()) continue;
        alphaVms.push_back(created.value());
        publishEvent(sink, clock.now(), "resource.created", created.value().toString(),
             "{\"kind\":\"vm\",\"name\":\"" + escapeJson(name) +
                 "\",\"tenant\":\"" + escapeJson(alpha.toString()) + "\"}");
    }
    for (int index = 1; index <= 2; ++index) {
        const std::string name = "vm-beta-" + std::to_string(index);
        auto created =
            store.create(beta, vmSpec(name, projectBeta, "Zone B"), "beta-" + std::to_string(index));
        rec.check("machine " + name + " créée", created.isOk(),
                  created.isOk() ? std::string{} : created.error().detail);
        if (!created.isOk()) continue;
        betaVms.push_back(created.value());
        publishEvent(sink, clock.now(), "resource.created", created.value().toString(),
             "{\"kind\":\"vm\",\"name\":\"" + escapeJson(name) +
                 "\",\"tenant\":\"" + escapeJson(beta.toString()) + "\"}");
    }
    rec.check("quatre machines visibles", alphaVms.size() == 2U && betaVms.size() == 2U);

    // Address allocation inside each private range, no collision.
    std::vector<std::string> alphaAddresses;
    for (const ResourceId& vm : alphaVms) {
        auto address = store.allocateAddress(alpha, alphaNetwork.value(), vm);
        rec.check("adresse allouée dans 10.10.0.0/24", address.isOk(),
                  address.isOk() ? std::string{} : address.error().detail);
        if (!address.isOk()) continue;
        auto parsed = f2::IPv4Address::parse(address.value());
        rec.check("adresse dans la plage Alpha",
                  parsed.isOk() && alphaBlock.value().contains(parsed.value()));
        rec.check("adresse différente de la passerelle et de la diffusion",
                  parsed.isOk() && parsed.value() != alphaBlock.value().firstUsable() &&
                      parsed.value() != f2::IPv4Address(alphaBlock.value().broadcast()));
        alphaAddresses.push_back(address.value());
        publishEvent(sink, clock.now(), "address.allocated", address.value(),
             "{\"tenant\":\"" + escapeJson(alpha.toString()) +
                 "\",\"resource\":\"" + escapeJson(vm.toString()) + "\"}");
    }
    rec.check("aucune collision d'adresses",
              alphaAddresses.size() == 2U && alphaAddresses[0] != alphaAddresses[1]);
    for (const ResourceId& vm : betaVms) {
        auto address = store.allocateAddress(beta, betaNetwork.value(), vm);
        rec.check("adresse allouée dans 10.20.0.0/24", address.isOk(),
                  address.isOk() ? std::string{} : address.error().detail);
        if (address.isOk()) {
            publishEvent(sink, clock.now(), "address.allocated", address.value(),
                 "{\"tenant\":\"" + escapeJson(beta.toString()) +
                     "\",\"resource\":\"" + escapeJson(vm.toString()) + "\"}");
        }
    }

    // Isolation: a foreign tenant cannot read the machine nor use the network.
    if (!alphaVms.empty()) {
        auto foreignGet = store.get(beta, alphaVms.front());
        rec.check("lecture étrangère refusée uniformément",
                  !foreignGet.isOk() && foreignGet.code() == ErrorCode::NotFound);
        rec.decision("lecture de vm-alpha-1 par Beta: NotFound (aucune fuite d'existence)");
    }
    if (!betaVms.empty()) {
        auto foreignAllocation = store.allocateAddress(beta, alphaNetwork.value(), betaVms.front());
        rec.check("allocation dans le réseau étranger refusée",
                  !foreignAllocation.isOk() &&
                      foreignAllocation.code() == ErrorCode::NotFound);
    }

    ResourceFilter filter;
    filter.kind = ResourceKind::VirtualMachine;
    auto alphaList = store.list(alpha, filter);
    auto betaList = store.list(beta, filter);
    rec.check("topologie isolée par locataire",
              alphaList.isOk() && betaList.isOk() && alphaList.value().size() == 2U &&
                  betaList.value().size() == 2U);
    if (alphaList.isOk() && betaList.isOk()) {
        for (const auto& resource : alphaList.value()) {
            rec.check("liste Beta sans ressource Alpha",
                      resource->tenantId() == alpha &&
                          std::none_of(betaList.value().begin(), betaList.value().end(),
                                       [&resource](const std::unique_ptr<IResource>& other) {
                                           return other->id() == resource->id();
                                       }));
        }
    }

    // Security groups: default deny, one allowed ingress, stateful return flow.
    ResourceSpec groupSpec;
    groupSpec.kind = ResourceKind::SecurityGroup;
    groupSpec.desired = DesiredState::Running;
    groupSpec.name = "sg-web";
    groupSpec.availabilityZone = "Zone Alpha";
    auto groupResource = store.create(alpha, groupSpec, "sg-web");
    rec.check("groupe de sécurité créé", groupResource.isOk(),
              groupResource.isOk() ? std::string{} : groupResource.error().detail);

    f2::SecurityGroup group;
    SecurityGroupRule ssh;
    ssh.ingress = true;
    ssh.protocol = "tcp";
    ssh.portFrom = 22;
    ssh.portTo = 22;
    ssh.cidr = "10.10.0.0/24";
    ssh.stateful = true;
    auto sshRule = group.addRule(ssh);
    SecurityGroupRule https;
    https.ingress = true;
    https.protocol = "tcp";
    https.portFrom = 443;
    https.portTo = 443;
    https.cidr = "0.0.0.0/0";
    https.stateful = true;
    auto httpsRule = group.addRule(https);
    rec.check("règles de groupe appliquées", sshRule.isOk() && httpsRule.isOk(),
              sshRule.isOk() ? std::string{} : sshRule.error().detail);

    auto inside = f2::IPv4Address::parse("10.10.0.42");
    auto outside = f2::IPv4Address::parse("10.20.0.1");
    auto remote = f2::IPv4Address::parse("203.0.113.9");
    auto statefulRemote = f2::IPv4Address::parse("198.51.100.7");
    if (inside.isOk() && outside.isOk() && remote.isOk() && statefulRemote.isOk()) {
        rec.check("SSH autorisé depuis la plage privée",
                  group.isAllowed(true, "tcp", 22, inside.value(), 0));
        rec.check("SSH refusé depuis une plage étrangère",
                  !group.isAllowed(true, "tcp", 22, outside.value(), 0));
        rec.check("export HTTPS autorisé", group.isAllowed(true, "tcp", 443, remote.value(), 100));
        rec.check("réponse sortante refusée sans connexion établie",
                  !group.isAllowed(false, "tcp", 443, statefulRemote.value(), 100));
        rec.check("connexion entrante établie",
                  group.isAllowed(true, "tcp", 443, statefulRemote.value(), 200));
        rec.check("réponse sortante autorisée par l'état",
                  group.isAllowed(false, "tcp", 443, statefulRemote.value(), 200));
        publishEvent(sink, clock.now(), "security.rule.applied", "sg-web",
             "{\"ingress\":\"tcp/22 depuis 10.10.0.0/24\",\"default\":\"deny\"}");
    }

    rec.decision(
        "topologie: 2 locataires, 2 réseaux disjoints, 4 machines, adresses uniques, "
        "groupe sg-web en refus par défaut");
    report.events = sink.events();
    return report;
}

// ---------------------------------------------------------------------------
// Scene 2 - first clients, placement, quotas.
// ---------------------------------------------------------------------------

/// Local stand-in for F10's billing quota source. Nel's engine is not merged in
/// this branch; the scene needs a deterministic quota policy, so it supplies an
/// explicit per-tenant capacity budget and never claims to be the real meter.
class LocalQuota final : public IBillingEngine {
public:
    void setBudget(const TenantId& tenant, const Capacity& budget) {
        limits_[tenant.toString()] = budget;
    }

    void consume(const TenantId& tenant, const Capacity& capacity) {
        Capacity& used = used_[tenant.toString()];
        used = used + capacity;
    }

    [[nodiscard]] Result<QuotaDecision> checkQuota(const TenantId& tenant,
                                                   const Capacity& additional) const override {
        const auto found = limits_.find(tenant.toString());
        if (found == limits_.end()) {
            return QuotaDecision{QuotaDecisionKind::Within, "aucun budget simulé"};
        }
        Capacity used{};
        const auto usage = used_.find(tenant.toString());
        if (usage != used_.end()) used = usage->second;
        const Capacity after = used + additional;
        const Capacity& limit = found->second;
        if (after.cpuMilli > limit.cpuMilli || after.ramMiB > limit.ramMiB ||
            after.storageMiB > limit.storageMiB) {
            return QuotaDecision{
                QuotaDecisionKind::HardLimit,
                "budget simulé dépassé (cpu " + std::to_string(after.cpuMilli) + "/" +
                    std::to_string(limit.cpuMilli) + " mCPU, ram " +
                    std::to_string(after.ramMiB) + "/" + std::to_string(limit.ramMiB) + " MiB)"};
        }
        return QuotaDecision{QuotaDecisionKind::Within, "budget simulé respecté"};
    }

    [[nodiscard]] Result<Invoice> invoice(const TenantId&, Tick, Tick) const override {
        return Error{ErrorCode::Unavailable,
                     "facturation réelle non branchée: scène de placement uniquement"};
    }
    [[nodiscard]] Result<Money> independentRecompute(const TenantId&, Tick, Tick) const override {
        return Error{ErrorCode::Unavailable,
                     "recalcul indépendant non branché: scène de placement uniquement"};
    }

private:
    std::map<std::string, Capacity> limits_;
    std::map<std::string, Capacity> used_;
};

SceneReport runFirstClients(std::uint64_t seed) {
    SceneReport report;
    report.scene = SceneId::FirstClients;
    report.title = sceneTitle(report.scene);
    report.seed = seed;
    Recorder rec{report};
    TranscriptSink sink;
    ManualSimClock clock(0);
    SeededIdGenerator ids(seed ^ kSceneSalt);

    SimulatedFleet fleet;
    const Capacity hostCapacity{4000, 8192, 20480};
    std::vector<HostId> alphaHosts;
    std::vector<HostId> betaHosts;
    for (int index = 1; index <= 3; ++index) {
        alphaHosts.push_back(fleet.addHost(nextId<HostId>(ids), "host-alpha-" + std::to_string(index),
                                           "Zone Alpha", hostCapacity));
    }
    for (int index = 1; index <= 2; ++index) {
        betaHosts.push_back(fleet.addHost(nextId<HostId>(ids), "host-beta-" + std::to_string(index),
                                          "Zone B", hostCapacity));
    }
    rec.check("flotte simulée: 3 hôtes Alpha, 2 hôtes B",
              fleet.hostCount() == 5U && !alphaHosts.empty() && !betaHosts.empty());

    const TenantId alpha = nextId<TenantId>(ids);
    const TenantId beta = nextId<TenantId>(ids);
    const TenantId gamma = nextId<TenantId>(ids);
    const ProjectId projectAlpha = nextId<ProjectId>(ids);
    const ProjectId projectBeta = nextId<ProjectId>(ids);
    const ProjectId projectGamma = nextId<ProjectId>(ids);

    LocalQuota quota;
    quota.setBudget(alpha, Capacity{100000, 1000000, 10000000});
    quota.setBudget(beta, Capacity{2000, 4096, 8192});
    quota.setBudget(gamma, Capacity{100000, 1000000, 10000000});

    f3::WeightedScoreStrategy strategy(&fleet);
    f3::Scheduler scheduler(strategy, fleet, &quota);

    const Capacity small{500, 1024, 2048};
    const Capacity large{1000, 2048, 4096};

    struct Placed {
        ResourceId id;
        std::string deployment;
    };
    std::vector<Placed> placed;

    const auto placeReplica = [&](const TenantId& tenant, const ProjectId& project,
                                  const Capacity& capacity, const std::string& zone,
                                  const std::vector<ResourceId>& antiAffinity,
                                  std::int32_t priority, const std::string& deployment,
                                  const std::string& templateName, bool expectPlaced) {
        PlacementRequest request;
        request.tenant = tenant;
        request.project = project;
        request.resource = nextId<ResourceId>(ids);
        request.required = capacity;
        request.preferredZone = zone;
        request.antiAffinity = antiAffinity;
        request.priority = priority;
        request.at = clock.now();

        auto decision = scheduler.place(request, fleet.hosts());
        const bool ok = decision.isOk() && decision.value().placed == expectPlaced;
        rec.check(std::string(expectPlaced ? "placement accepté: " : "placement refusé: ") +
                      deployment,
                  ok, decision.isOk() ? decision.value().explanation : decision.error().detail);
        if (!decision.isOk()) return;
        rec.decision("décision " + std::string(decision.value().strategy) + " [" + deployment +
                     "]: " + decision.value().explanation);

        if (!expectPlaced) {
            rec.check("refus expliqué avec motif",
                      !decision.value().explanation.empty() &&
                          (!decision.value().rejections.empty() ||
                           decision.value().explanation.find("quota") != std::string::npos));
            publishEvent(sink, clock.now(), "placement.refused", deployment,
                 "{\"tenant\":\"" + escapeJson(tenant.toString()) +
                     "\",\"reason\":\"" + escapeJson(decision.value().explanation) + "\"}");
            return;
        }

        if (!decision.value().host.has_value()) {
            rec.check("hôte retenu pour " + deployment, false, "décision sans hôte");
            return;
        }
        const HostId host = *decision.value().host;
        const SimulatedHost* hostView = fleet.findHost(host);
        rec.check("zone respectée pour " + deployment,
                  hostView != nullptr && hostView->zone() == zone);
        rec.check("capacité restante non négative sur l'hôte retenu",
                  hostView != nullptr && fleet.usedCapacity(host).fitsWithin(hostView->totalCapacity()) &&
                      (fleet.usedCapacity(host) + capacity).fitsWithin(hostView->totalCapacity()));
        auto reserved = fleet.place(
            SimulatedPlacement{request.resource, tenant, host, capacity, priority, deployment});
        rec.check("réservation de capacité pour " + deployment, reserved.isOk(),
                  reserved.isOk() ? std::string{} : reserved.error().detail);
        if (!reserved.isOk()) return;
        quota.consume(tenant, capacity);
        placed.push_back(Placed{request.resource, deployment});
        rec.decision("gabarit " + templateName + " placé sur " + host.toString() + " (" +
                     zone + ") pour " + deployment);
        publishEvent(sink, clock.now(), "placement.decided", deployment,
             "{\"tenant\":\"" + escapeJson(tenant.toString()) + "\",\"host\":\"" +
                 escapeJson(host.toString()) + "\",\"template\":\"" + escapeJson(templateName) +
                 "\",\"strategy\":\"" + escapeJson(decision.value().strategy) + "\"}");
    };

    // Tenant Alpha: three small replicas, anti-affinity from the jury.
    std::vector<ResourceId> alphaAnti;
    for (int index = 1; index <= 3; ++index) {
        placeReplica(alpha, projectAlpha, small, "Zone Alpha", alphaAnti, 5,
                     "alpha-web-" + std::to_string(index), "vm-small", true);
        if (!placed.empty()) alphaAnti.push_back(placed.back().id);
    }
    rec.check("anti-affinité Alpha respectée", [&]() {
        std::vector<HostId> hosts;
        for (const auto& placement : fleet.placements()) {
            if (placement.deployment.rfind("alpha-web-", 0) != 0) continue;
            const auto host = fleet.hostOf(placement.resource);
            if (!host.has_value()) return false;
            if (std::find(hosts.begin(), hosts.end(), *host) != hosts.end()) return false;
            hosts.push_back(*host);
        }
        return hosts.size() == 3U;
    }());

    // Tenant Beta: two large replicas, then a third one refused by its budget.
    std::vector<ResourceId> betaAnti;
    for (int index = 1; index <= 2; ++index) {
        placeReplica(beta, projectBeta, large, "Zone B", betaAnti, 5,
                     "beta-api-" + std::to_string(index), "vm-large", true);
        if (!placed.empty()) betaAnti.push_back(placed.back().id);
    }
    placeReplica(beta, projectBeta, large, "Zone B", betaAnti, 5, "beta-api-3", "vm-large", false);

    // Tenant Gamma: a request larger than any host; capacity refusal, not quota.
    placeReplica(gamma, projectGamma, Capacity{8000, 16384, 40000}, "Zone Alpha", {}, 2,
                 "gamma-huge-1", "vm-jumbo", false);

    // No over-allocation anywhere.
    bool overbooked = false;
    for (const HostId& host : fleet.hostIds()) {
        const SimulatedHost* hostView = fleet.findHost(host);
        if (hostView == nullptr) {
            overbooked = true;
            continue;
        }
        const Capacity used = fleet.usedCapacity(host);
        if (used.cpuMilli > hostView->totalCapacity().cpuMilli ||
            used.ramMiB > hostView->totalCapacity().ramMiB ||
            used.storageMiB > hostView->totalCapacity().storageMiB) {
            overbooked = true;
        }
    }
    rec.check("aucune surallocation", !overbooked);
    rec.decision("bilan: 5 machines placées, 1 refus de quota locataire, 1 refus de capacité");
    report.events = sink.events();
    return report;
}

// ---------------------------------------------------------------------------
// Scene 3 - host failure then zone failure, priority repair.
// ---------------------------------------------------------------------------

struct TrackedResource {
    ResourceId id;
    TenantId tenant;
    ProjectId project;
    Capacity capacity;
    std::int32_t priority = 0;
    std::string deployment;
};

SceneReport runFailure(std::uint64_t seed) {
    SceneReport report;
    report.scene = SceneId::Failure;
    report.title = sceneTitle(report.scene);
    report.seed = seed;
    Recorder rec{report};
    TranscriptSink sink;
    SeededIdGenerator ids(seed ^ kSceneSalt);

    SimulatedFleet fleet;
    const Capacity hostCapacity{2000, 4096, 8192};
    const Capacity replicaCapacity{1000, 2048, 4096};
    std::vector<HostId> hosts;
    const std::vector<std::string> zones{"Zone Alpha", "Zone B"};
    for (const std::string& zone : zones) {
        for (int index = 1; index <= 3; ++index) {
            hosts.push_back(fleet.addHost(nextId<HostId>(ids),
                                          zone + "-host-" + std::to_string(index), zone,
                                          hostCapacity));
        }
    }
    rec.check("six hôtes répartis sur deux zones", hosts.size() == 6U);

    const TenantId tenant = nextId<TenantId>(ids);
    const ProjectId project = nextId<ProjectId>(ids);

    f3::WeightedScoreStrategy strategy(&fleet);
    f3::Scheduler scheduler(strategy, fleet, nullptr);

    std::vector<TrackedResource> tracked;
    for (int index = 1; index <= 4; ++index) {
        tracked.push_back(TrackedResource{nextId<ResourceId>(ids), tenant, project, replicaCapacity,
                                          10, "api-" + std::to_string(index)});
    }
    for (int index = 1; index <= 4; ++index) {
        tracked.push_back(TrackedResource{nextId<ResourceId>(ids), tenant, project, replicaCapacity,
                                          1, "batch-" + std::to_string(index)});
    }
    std::map<std::string, TrackedResource> byId;
    for (const auto& resource : tracked) byId[resource.id.toString()] = resource;

    // Existing topology, built by the scenario: each zone hosts both a critical
    // service and a background one, and Zone Alpha keeps one free slot so a
    // zone loss forces a real priority arbitration instead of a trivial refusal.
    const std::size_t topology[8] = {0, 1, 2, 3, 0, 1, 3, 4};
    bool topologyOk = true;
    for (std::size_t index = 0; index < tracked.size(); ++index) {
        auto reserved = fleet.place(SimulatedPlacement{tracked[index].id, tenant,
                                                       hosts[topology[index]], replicaCapacity,
                                                       tracked[index].priority,
                                                       tracked[index].deployment});
        if (!reserved.isOk()) topologyOk = false;
    }
    rec.check("topologie initiale de huit machines", topologyOk && fleet.placements().size() == 8U,
              topologyOk ? std::string{} : "réservation impossible");
    rec.decision("topologie initiale: api-1..4 et batch-1..4 répartis sur les deux zones");
    for (const auto& placement : fleet.placements()) {
        const SimulatedHost* host = fleet.findHost(placement.host);
        publishEvent(sink, 0, "placement.decided", placement.deployment,
             "{\"host\":\"" + escapeJson(placement.host.toString()) + "\",\"zone\":\"" +
                 escapeJson(host == nullptr ? std::string{} : host->zone()) + "\",\"priority\":" +
                 std::to_string(placement.priority) + "}");
    }

    f11::ChaosInventory inventory;
    for (const HostId& host : hosts) {
        const SimulatedHost* hostView = fleet.findHost(host);
        inventory.hosts.push_back(
            f11::HostEntry{host, hostView == nullptr ? std::string{} : hostView->zone()});
    }
    inventory.zones = zones;
    inventory.links = {f11::LinkEntry{"alpha-beta", "Zone Alpha", "Zone B"},
                       f11::LinkEntry{"beta-alpha", "Zone B", "Zone Alpha"}};

    f11::ChaosProfile profile;
    profile.horizon = 600000;
    profile.hostFailureCount = 1;
    profile.zoneFailureCount = 1;
    profile.linkDegradationCount = 2;
    profile.loadSpikeCount = 2;
    profile.minRepairDelayMs = 60000;
    profile.maxRepairDelayMs = 180000;
    profile.minLatencyMs = 50;
    profile.maxLatencyMs = 400;
    profile.minLossPercent = 5;
    profile.maxLossPercent = 30;

    SplitMix64Rng rng(seed ^ kSceneSalt);
    f11::ChaosGenerator generator(rng, seed ^ kSceneSalt, profile);
    auto generated = generator.generate(inventory);
    rec.check("calendrier de pannes déterministe généré", generated.isOk(),
              generated.isOk() ? std::string{} : generated.error().detail);
    if (!generated.isOk()) {
        report.events = sink.events();
        return report;
    }
    const f11::ChaosSchedule& schedule = generated.value();
    const bool hasHostFailure =
        std::any_of(schedule.events().begin(), schedule.events().end(), [](const auto& event) {
            return event.type == std::string(f11::kHostFailed);
        });
    const bool hasZoneFailure =
        std::any_of(schedule.events().begin(), schedule.events().end(), [](const auto& event) {
            return event.type == std::string(f11::kZoneFailed);
        });
    rec.check("panne d'hôte planifiée", hasHostFailure);
    rec.check("panne de zone planifiée", hasZoneFailure);

    Tick lastFailureAt = 0;
    for (const auto& event : schedule.events()) {
        if (event.type == std::string(f11::kHostFailed) ||
            event.type == std::string(f11::kZoneFailed)) {
            lastFailureAt = std::max(lastFailureAt, event.at);
        }
    }

    std::vector<ResourceId> pending;
    auto loseDownResources = [&](Tick at) {
        const auto lost = fleet.placementsOnDownHosts();
        for (const auto& placement : lost) {
            if (containsPlacement(fleet.placements(), placement.resource)) {
                fleet.unplace(placement.resource);
            }
            if (std::find(pending.begin(), pending.end(), placement.resource) == pending.end()) {
                pending.push_back(placement.resource);
            }
        }
        if (!lost.empty()) {
            publishEvent(sink, at, "deployment.degraded", "region",
                 "{\"lost\":" + std::to_string(lost.size()) + ",\"pending\":" +
                     std::to_string(pending.size()) + "}");
            rec.decision("dégradation: " + std::to_string(lost.size()) +
                         " machine(s) perdue(s), désiré inchangé, réparation en attente");
        }
    };

    bool priorityOrderChecked = false;
    bool lowRefusedWhileCriticalServed = false;
    auto repair = [&](Tick at) {
        if (pending.empty()) return;
        std::vector<PlacementRequest> requests;
        requests.reserve(pending.size());
        for (const ResourceId& id : pending) {
            const auto found = byId.find(id.toString());
            if (found == byId.end()) continue;
            PlacementRequest request;
            request.tenant = found->second.tenant;
            request.project = found->second.project;
            request.resource = found->second.id;
            request.required = found->second.capacity;
            request.priority = found->second.priority;
            request.at = at;
            requests.push_back(request);
        }
        const auto outcomes = scheduler.replan(requests, fleet.hosts());
        if (!priorityOrderChecked) {
            bool ordered = true;
            for (std::size_t index = 1; index < outcomes.size(); ++index) {
                if (outcomes[index - 1].priority < outcomes[index].priority) ordered = false;
            }
            rec.check("réparation ordonnée par priorité décroissante", ordered,
                      "attendu: api (10) avant batch (1)");
            priorityOrderChecked = true;
        }

        bool criticalRefused = false;
        bool criticalServed = false;
        std::vector<ResourceId> stillPending;
        for (const auto& outcome : outcomes) {
            const auto found = byId.find(outcome.resource.toString());
            if (found == byId.end()) continue;
            const TrackedResource& resource = found->second;
            if (!outcome.placed || !outcome.host.has_value()) {
                if (resource.priority >= 10) {
                    criticalRefused = true;
                } else if (criticalServed) {
                    lowRefusedWhileCriticalServed = true;
                }
                stillPending.push_back(resource.id);
                publishEvent(sink, at, "repair.refused", resource.deployment,
                     "{\"priority\":" + std::to_string(resource.priority) +
                         ",\"reason\":\"" + escapeJson(outcome.explanation) + "\"}");
                continue;
            }
            const SimulatedHost* target = fleet.findHost(*outcome.host);
            rec.check("replacement sur un hôte sain",
                      target != nullptr && !target->down() && !fleet.isZoneDown(target->zone()),
                      "hôte " + outcome.host->toString());
            rec.check("service critique servi avant une priorité basse",
                      !criticalRefused || resource.priority >= 10, resource.deployment);
            const auto reserved =
                fleet.place(SimulatedPlacement{resource.id, resource.tenant, *outcome.host,
                                               resource.capacity, resource.priority,
                                               resource.deployment});
            if (reserved.isOk()) {
                if (resource.priority >= 10) criticalServed = true;
                publishEvent(sink, at, "repair.placed", resource.deployment,
                     "{\"host\":\"" + escapeJson(outcome.host->toString()) +
                         "\",\"priority\":" + std::to_string(resource.priority) + "}");
                rec.decision("réparation: " + resource.deployment + " (priorité " +
                             std::to_string(resource.priority) + ") replacé sur " +
                             outcome.host->toString());
            } else {
                stillPending.push_back(resource.id);
                rec.check("réservation de reprise", false, reserved.error().detail);
            }
        }
        pending = stillPending;
        publishEvent(sink, at, "deployment.repaired", "region",
             "{\"placed\":" + std::to_string(fleet.placements().size()) + ",\"pending\":" +
                 std::to_string(pending.size()) + "}");
    };

    bool sawSpike = false;
    bool sawNormal = false;
    std::size_t applied = 0;
    for (; applied < schedule.events().size(); ++applied) {
        const SimulationEvent& event = schedule.events()[applied];
        if (event.at > lastFailureAt) break;
        sink.publish(event);
        if (event.type == std::string(f11::kHostFailed)) {
            fleet.failHost(HostId::fromString(event.subject), "panne d'hôte simulée");
            loseDownResources(event.at);
            repair(event.at);
        } else if (event.type == std::string(f11::kZoneFailed)) {
            fleet.failZone(event.subject, "panne de zone simulée");
            loseDownResources(event.at);
            repair(event.at);
        } else if (event.type == std::string(f11::kHostRecovered)) {
            fleet.recoverHost(HostId::fromString(event.subject));
            repair(event.at);
        } else if (event.type == std::string(f11::kZoneRecovered)) {
            fleet.recoverZone(event.subject);
            repair(event.at);
        } else if (event.type == std::string(f11::kLinkLatency)) {
            const auto latency = jsonInteger(event.detail, "latencyMs");
            const auto from = jsonString(event.detail, "from");
            const auto to = jsonString(event.detail, "to");
            fleet.setLink(SimulatedLink{event.subject, from.value_or(""), to.value_or(""),
                                        static_cast<std::int32_t>(latency.value_or(0)), 0});
        } else if (event.type == std::string(f11::kLinkLoss)) {
            const auto loss = jsonInteger(event.detail, "lossPercent");
            const auto from = jsonString(event.detail, "from");
            const auto to = jsonString(event.detail, "to");
            fleet.setLink(SimulatedLink{event.subject, from.value_or(""), to.value_or(""),
                                        0, static_cast<std::uint32_t>(loss.value_or(0))});
        } else if (event.type == std::string(f11::kLoadSpike)) {
            const auto load = jsonInteger(event.detail, "loadPercent");
            fleet.setLoad(HostId::fromString(event.subject),
                          static_cast<int>(load.value_or(0)));
            sawSpike = true;
        } else if (event.type == std::string(f11::kLoadNormal)) {
            const auto load = jsonInteger(event.detail, "loadPercent");
            fleet.setLoad(HostId::fromString(event.subject),
                          static_cast<int>(load.value_or(0)));
            sawNormal = true;
        }
    }

    std::size_t downHosts = 0;
    for (const HostId& host : hosts) {
        if (fleet.isHostDown(host)) ++downHosts;
    }
    rec.check("désiré conservé pendant la panne", fleet.placements().size() + pending.size() == 8U);
    rec.check("état dégradé visible: machines en attente",
              !pending.empty() || downHosts > 0);
    rec.decision(lowRefusedWhileCriticalServed
                     ? "sous contention: priorité critique replacée, priorité basse refusée"
                     : "sous contention: priorité critique refusée faute de capacité, aucune "
                       "priorité basse servie avant elle");
    rec.check("aucune machine placée sur une zone morte", [&]() {
        for (const auto& placement : fleet.placements()) {
            const SimulatedHost* host = fleet.findHost(placement.host);
            if (host == nullptr || host->down() || fleet.isZoneDown(host->zone())) return false;
        }
        return true;
    }());
    rec.decision("état console après pannes: désiré=8, placé=" +
                 std::to_string(fleet.placements().size()) + ", en attente=" +
                 std::to_string(pending.size()) + ", hôtes indisponibles=" +
                 std::to_string(downHosts));

    // Apply the recoveries and the remaining link/load events.
    for (; applied < schedule.events().size(); ++applied) {
        const SimulationEvent& event = schedule.events()[applied];
        sink.publish(event);
        if (event.type == std::string(f11::kHostRecovered)) {
            fleet.recoverHost(HostId::fromString(event.subject));
            repair(event.at);
        } else if (event.type == std::string(f11::kZoneRecovered)) {
            fleet.recoverZone(event.subject);
            repair(event.at);
        } else if (event.type == std::string(f11::kHostFailed)) {
            fleet.failHost(HostId::fromString(event.subject), "panne d'hôte simulée");
            loseDownResources(event.at);
            repair(event.at);
        } else if (event.type == std::string(f11::kZoneFailed)) {
            fleet.failZone(event.subject, "panne de zone simulée");
            loseDownResources(event.at);
            repair(event.at);
        } else if (event.type == std::string(f11::kLinkLatency)) {
            const auto latency = jsonInteger(event.detail, "latencyMs");
            const auto from = jsonString(event.detail, "from");
            const auto to = jsonString(event.detail, "to");
            fleet.setLink(SimulatedLink{event.subject, from.value_or(""), to.value_or(""),
                                        static_cast<std::int32_t>(latency.value_or(0)), 0});
        } else if (event.type == std::string(f11::kLinkLoss)) {
            const auto loss = jsonInteger(event.detail, "lossPercent");
            const auto from = jsonString(event.detail, "from");
            const auto to = jsonString(event.detail, "to");
            fleet.setLink(SimulatedLink{event.subject, from.value_or(""), to.value_or(""),
                                        0, static_cast<std::uint32_t>(loss.value_or(0))});
        } else if (event.type == std::string(f11::kLoadSpike)) {
            const auto load = jsonInteger(event.detail, "loadPercent");
            fleet.setLoad(HostId::fromString(event.subject),
                          static_cast<int>(load.value_or(0)));
            sawSpike = true;
        } else if (event.type == std::string(f11::kLoadNormal)) {
            const auto load = jsonInteger(event.detail, "loadPercent");
            fleet.setLoad(HostId::fromString(event.subject),
                          static_cast<int>(load.value_or(0)));
            sawNormal = true;
        }
    }

    rec.check("réparation complète après retour des hôtes",
              pending.empty() && fleet.placements().size() == 8U,
              "placé=" + std::to_string(fleet.placements().size()) + ", en attente=" +
                  std::to_string(pending.size()));
    rec.check("plus aucun hôte indisponible", [&]() {
        for (const HostId& host : hosts) {
            if (fleet.isHostDown(host)) return false;
        }
        return true;
    }());
    rec.check("latences de liaison bornées", [&]() {
        for (const auto& entry : std::vector<std::string>{"alpha-beta", "beta-alpha"}) {
            const auto link = fleet.link(entry);
            if (!link.has_value()) continue;
            if (link->latencyMs < 0 || link->latencyMs > profile.maxLatencyMs) return false;
            if (link->lossPercent > profile.maxLossPercent) return false;
        }
        return true;
    }());
    rec.check("variation de charge observée", sawSpike && sawNormal);
    rec.decision("état final: 8 machines saines réparties sur les deux zones, pannes réparées");
    report.events = sink.events();
    return report;
}

// ---------------------------------------------------------------------------
// Scene 4 - load spike, hysteresis, failed rollout and rollback.
// ---------------------------------------------------------------------------

f4::DeploymentConfig deploymentConfig(const TenantId& tenant, const ProjectId& project) {
    f4::DeploymentConfig config;
    config.tenant = tenant;
    config.project = project;
    config.name = "web";
    config.templateName = "vm-small";
    config.zone = "Zone Alpha";
    config.revision = "v1";
    config.desiredInstances = 2;
    config.minInstances = 1;
    config.maxInstances = 4;
    config.upThresholdPercent = 70;
    config.downThresholdPercent = 30;
    config.cooldownMs = 60000;
    config.creationDelayMs = 1000;
    config.healthTimeoutMs = 3000;
    config.rolloutBatchSize = 1;
    config.capacityPerReplica = Capacity{500, 1024, 2048};
    return config;
}

SceneReport runLoadSpike(std::uint64_t seed) {
    SceneReport report;
    report.scene = SceneId::LoadSpike;
    report.title = sceneTitle(report.scene);
    report.seed = seed;
    Recorder rec{report};
    TranscriptSink sink;
    ManualSimClock clock(0);
    SeededIdGenerator ids(seed ^ kSceneSalt);
    const TenantId tenant = nextId<TenantId>(ids);
    const ProjectId project = nextId<ProjectId>(ids);

    f4::DeploymentController controller(ids, clock, &sink, deploymentConfig(tenant, project));
    const auto converge = [&]() {
        controller.reconcile();
        clock.advance(1000);
        controller.reconcile();
    };
    const auto snapshot = [&]() { return controller.snapshot(); };

    converge();
    rec.check("déploiement initial convergé",
              snapshot().phase == f4::DeploymentPhase::Converged &&
                  snapshot().healthyInstances == 2U);
    rec.decision("v1 convergée: 2 instances saines");

    clock.set(60000);
    publishEvent(sink, clock.now(), "load.sample", "web", "{\"percent\":60}");
    controller.observeLoad(60);
    rec.check("bande morte: aucune action à 60 %",
              countEvents(sink, "deployment.autoscaled") == 0U);

    clock.set(130000);
    publishEvent(sink, clock.now(), "load.sample", "web", "{\"percent\":90}");
    controller.observeLoad(90);
    rec.check("montée en charge déclenchée à 90 %",
              countEvents(sink, "deployment.autoscaled") == 1U &&
                  snapshot().desiredInstances == 3U);
    converge();
    rec.check("trois instances saines après la montée",
              snapshot().healthyInstances == 3U &&
                  snapshot().phase == f4::DeploymentPhase::Converged);
    rec.decision("autoscaling: 2 -> 3 instances (charge 90 %, seuil haut 70 %)");

    clock.set(150000);
    publishEvent(sink, clock.now(), "load.sample", "web", "{\"percent\":95}");
    controller.observeLoad(95);
    rec.check("refroidissement: pas de seconde montée immédiate",
              countEvents(sink, "deployment.autoscaled") == 1U &&
                  snapshot().desiredInstances == 3U);
    rec.decision("refroidissement 60 s: 95 % sans nouvelle montée");

    clock.set(200000);
    publishEvent(sink, clock.now(), "load.sample", "web", "{\"percent\":25}");
    controller.observeLoad(25);
    rec.check("descente après refroidissement à 25 %",
              countEvents(sink, "deployment.autoscaled") == 2U &&
                  snapshot().desiredInstances == 2U);
    converge();
    rec.check("deux instances saines après la descente",
              snapshot().healthyInstances == 2U);
    rec.decision("autoscaling: 3 -> 2 instances (charge 25 %, seuil bas 30 %, après 60 s)");

    clock.set(205000);
    publishEvent(sink, clock.now(), "load.sample", "web", "{\"percent\":50}");
    controller.observeLoad(50);
    rec.check("aucune oscillation dans la bande morte",
              countEvents(sink, "deployment.autoscaled") == 2U &&
                  snapshot().desiredInstances == 2U);

    clock.set(210000);
    auto revision = controller.requestRevision("v2");
    rec.check("mise à jour progressive demandée", revision.isOk(),
              revision.isOk() ? std::string{} : revision.error().detail);
    controller.reconcile();
    ResourceId fresh;
    for (const auto& replica : controller.replicas()) {
        if (replica.revision == "v2") fresh = replica.id;
    }
    rec.check("première vague v2 créée", fresh.isValid() &&
                                             controller.replicas().size() == 3U);
    clock.set(211000);
    if (fresh.isValid()) controller.markReplicaUnhealthy(fresh);
    controller.reconcile();
    const auto rolledBack = snapshot();
    rec.check("retour arrière déclenché par la santé en échec",
              rolledBack.phase == f4::DeploymentPhase::RollingBack &&
                  rolledBack.currentRevision == "v1" &&
                  countEvents(sink, "deployment.rollout.failed") == 1U &&
                  countEvents(sink, "deployment.rollback.completed") == 1U);
    rec.check("ancienne version rétablie",
              std::all_of(rolledBack.replicas.begin(), rolledBack.replicas.end(),
                          [](const f4::Replica& replica) { return replica.revision == "v1"; }));
    controller.reconcile();
    const auto settled = snapshot();
    rec.check("convergence après retour arrière",
              settled.phase == f4::DeploymentPhase::Converged &&
                  settled.healthyInstances == 2U && settled.currentRevision == "v1");
    rec.check("compteur de rollback exposé à la console",
              settled.metrics.rollbacks == 1U &&
                  settled.desiredInstances == settled.healthyInstances);
    rec.decision("rollout v2 échoué: vague 1 malsaine, rollback automatique vers v1, 2 instances saines");
    report.decisions.push_back("état console: phase=" + std::string(f4::toString(settled.phase)) +
                               ", désiré=" + std::to_string(settled.desiredInstances) +
                               ", saines=" + std::to_string(settled.healthyInstances) +
                               ", révision=" + settled.currentRevision);
    report.events = sink.events();
    return report;
}

}  // namespace

std::size_t SceneReport::violations() const noexcept {
    return static_cast<std::size_t>(
        std::count_if(checks.begin(), checks.end(), [](const SceneCheck& check) {
            return !check.passed;
        }));
}

std::size_t SceneReport::passed() const noexcept {
    return checks.size() - violations();
}

std::uint64_t SceneReport::fingerprint() const noexcept {
    const std::uint64_t eventHash = hotes::fingerprint(events);
    std::uint64_t hash = eventHash ^ (seed + 0x9E3779B97F4A7C15ULL);
    const auto mix = [&hash](std::string_view text) {
        for (const char raw : text) {
            hash ^= static_cast<unsigned char>(raw);
            hash *= 1099511628211ULL;
        }
    };
    for (const std::string& decision : decisions) mix(decision);
    for (const SceneCheck& check : checks) {
        mix(check.label);
        mix(check.passed ? "1" : "0");
        mix(check.detail);
    }
    return hash;
}

const char* sceneTitle(SceneId scene) noexcept {
    switch (scene) {
        case SceneId::RegionOpening:
            return "Scène 1 — L'ouverture de la région";
        case SceneId::FirstClients:
            return "Scène 2 — Les premiers clients";
        case SceneId::Failure:
            return "Scène 3 — La panne";
        case SceneId::LoadSpike:
            return "Scène 4 — Le pic de charge";
    }
    return "Scène inconnue";
}

std::string sceneKey(SceneId scene) {
    switch (scene) {
        case SceneId::RegionOpening:
            return "region";
        case SceneId::FirstClients:
            return "clients";
        case SceneId::Failure:
            return "failure";
        case SceneId::LoadSpike:
            return "load";
    }
    return "unknown";
}

std::optional<SceneId> sceneFromString(std::string_view text) noexcept {
    if (text == "1" || text == "region" || text == "opening") return SceneId::RegionOpening;
    if (text == "2" || text == "clients" || text == "placement") return SceneId::FirstClients;
    if (text == "3" || text == "failure" || text == "panne") return SceneId::Failure;
    if (text == "4" || text == "load" || text == "autoscaling") return SceneId::LoadSpike;
    return std::nullopt;
}

SceneReport runScene(SceneId scene, std::uint64_t seed) {
    switch (scene) {
        case SceneId::RegionOpening:
            return runRegionOpening(seed);
        case SceneId::FirstClients:
            return runFirstClients(seed);
        case SceneId::Failure:
            return runFailure(seed);
        case SceneId::LoadSpike:
            return runLoadSpike(seed);
    }
    SceneReport report;
    report.scene = scene;
    report.title = sceneTitle(scene);
    report.seed = seed;
    report.checks.push_back(SceneCheck{"scène connue", false, "identifiant inconnu"});
    return report;
}

}  // namespace nimbus::hotes
