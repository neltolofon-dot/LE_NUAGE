#include "nimbus/f4/DeploymentController.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace nimbus::f4 {

namespace {

using namespace nimbus::contracts;

std::string jsonEscape(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (const char character : text) {
        if (character == '"' || character == '\\') out.push_back('\\');
        out.push_back(character);
    }
    return out;
}

std::string json(const std::vector<std::pair<std::string, std::string>>& fields) {
    std::string out = "{";
    for (std::size_t i = 0; i < fields.size(); ++i) {
        if (i != 0) out += ",";
        out += "\"" + jsonEscape(fields[i].first) + "\":\"" + jsonEscape(fields[i].second) + "\"";
    }
    out += "}";
    return out;
}

std::size_t sanitizeBatch(std::size_t batch) noexcept {
    return batch == 0 ? 1 : batch;
}

DeploymentConfig normalize(DeploymentConfig config) {
    if (config.maxInstances < config.minInstances) config.maxInstances = config.minInstances;
    if (config.rolloutBatchSize == 0) config.rolloutBatchSize = 1;
    if (config.creationDelayMs < 0) config.creationDelayMs = 0;
    if (config.healthTimeoutMs < 0) config.healthTimeoutMs = 0;
    if (config.revision.empty()) config.revision = "v1";
    if (config.upThresholdPercent < config.downThresholdPercent) {
        config.upThresholdPercent = config.downThresholdPercent;
    }
    return config;
}

}  // namespace

const char* toString(DeploymentPhase phase) noexcept {
    switch (phase) {
        case DeploymentPhase::Absent:
            return "absent";
        case DeploymentPhase::Converged:
            return "convergé";
        case DeploymentPhase::Scaling:
            return "mise à l'échelle";
        case DeploymentPhase::Recovering:
            return "récupération";
        case DeploymentPhase::RollingOut:
            return "mise à jour progressive";
        case DeploymentPhase::RollingBack:
            return "retour arrière";
        case DeploymentPhase::Stopped:
            return "arrêté";
    }
    return "inconnu";
}

DeploymentController::DeploymentController(IIdGenerator& ids, ISimClock& clock,
                                           IEventSink* sink, DeploymentConfig config)
    : ids_(ids),
      clock_(clock),
      sink_(sink),
      config_(normalize(std::move(config))),
      autoscaler_(AutoscalerPolicy{config_.minInstances, config_.maxInstances,
                                   config_.upThresholdPercent, config_.downThresholdPercent,
                                   config_.cooldownMs},
                  config_.desiredInstances, clock.now()),
      id_(makeId<ResourceId>(ids_)),
      currentRevision_(config_.revision) {
    desiredInstances_ = config_.desiredInstances;
    if (desiredInstances_ < config_.minInstances) desiredInstances_ = config_.minInstances;
    if (desiredInstances_ > config_.maxInstances) desiredInstances_ = config_.maxInstances;
    autoscaler_.reset(desiredInstances_, clock_.now());
}

Result<void> DeploymentController::setDesiredInstances(std::size_t instances) {
    const Tick now = clock_.now();
    if (instances < config_.minInstances || instances > config_.maxInstances) {
        return Error(ErrorCode::InvalidArgument,
                     "instances désirées hors bornes [" + std::to_string(config_.minInstances) +
                         ", " + std::to_string(config_.maxInstances) + "]: " +
                         std::to_string(instances));
    }
    if (instances == desiredInstances_) return {};
    desiredInstances_ = instances;
    autoscaler_.reset(instances, now);
    metrics_.lastChangeAt = now;
    publish("deployment.desired", id_.toString(),
            json({{"instances", std::to_string(instances)}}), now);
    lastExplanation_ = "nombre d'instances désiré fixé manuellement à " +
                       std::to_string(instances);
    return {};
}

Result<void> DeploymentController::setDesiredState(DesiredState state) {
    if (state == DesiredState::Unspecified) {
        return Error(ErrorCode::InvalidArgument, "état désiré non spécifié");
    }
    if (state == DesiredState::Present) state = DesiredState::Running;
    if (desiredState_ == state) return {};
    const Tick now = clock_.now();
    desiredState_ = state;
    metrics_.lastChangeAt = now;
    publish("deployment.desired.state", id_.toString(), json({{"state", toString(state)}}), now);
    lastExplanation_ = std::string("état désiré fixé à ") + toString(state);
    return {};
}

Result<void> DeploymentController::requestRevision(std::string revision) {
    if (revision.empty()) {
        return Error(ErrorCode::InvalidArgument, "révision vide");
    }
    if (rolloutActive_) {
        return Error(ErrorCode::Conflict,
                     "mise à jour déjà en cours vers " + targetRevision_);
    }
    if (desiredState_ != DesiredState::Running) {
        return Error(ErrorCode::PreconditionFailed,
                     "déploiement non actif: état désiré " + std::string(toString(desiredState_)));
    }
    if (revision == currentRevision_) {
        return Error(ErrorCode::InvalidArgument,
                     "révision déjà déployée: " + revision);
    }

    const Tick now = clock_.now();
    targetRevision_ = std::move(revision);
    rolloutActive_ = true;
    rollingBack_ = false;
    batchInFlight_ = false;
    batchCreated_ = 0;
    replaced_ = 0;
    wave_ = 0;
    const std::size_t batch = sanitizeBatch(config_.rolloutBatchSize);
    waves_ = (desiredInstances_ + batch - 1) / batch;
    ++metrics_.rolloutEvents;
    metrics_.lastChangeAt = now;
    publish("deployment.rollout.started", id_.toString(),
            json({{"from", currentRevision_},
                  {"to", targetRevision_},
                  {"instances", std::to_string(desiredInstances_)},
                  {"batch", std::to_string(batch)},
                  {"waves", std::to_string(waves_)}}),
            now);
    lastExplanation_ = "mise à jour progressive démarrée de " + currentRevision_ + " vers " +
                       targetRevision_ + " par vagues de " + std::to_string(batch);
    return {};
}

void DeploymentController::observeLoad(int loadPercent) {
    const Tick now = clock_.now();
    const ScaleDecision decision = autoscaler_.observe(loadPercent, now);
    lastExplanation_ = decision.explanation;
    if (!decision.changed) return;

    const std::size_t before = desiredInstances_;
    desiredInstances_ = decision.after;
    ++metrics_.autoscaleEvents;
    metrics_.lastChangeAt = now;
    publish("deployment.autoscaled", id_.toString(),
            json({{"loadPercent", std::to_string(loadPercent)},
                  {"from", std::to_string(before)},
                  {"to", std::to_string(desiredInstances_)}}),
            now);
}

void DeploymentController::markReplicaHealthy(const ResourceId& replica) {
    const Tick now = clock_.now();
    for (Replica& candidate : replicas_) {
        if (candidate.id != replica) continue;
        if (candidate.healthy) return;
        candidate.healthy = true;
        metrics_.lastChangeAt = now;
        publish("deployment.replica.recovered", candidate.id.toString(),
                json({{"revision", candidate.revision}}), now);
        return;
    }
}

void DeploymentController::markReplicaUnhealthy(const ResourceId& replica) {
    const Tick now = clock_.now();
    for (Replica& candidate : replicas_) {
        if (candidate.id != replica) continue;
        if (!candidate.healthy) return;
        candidate.healthy = false;
        metrics_.lastChangeAt = now;
        publish("deployment.replica.unhealthy", candidate.id.toString(),
                json({{"revision", candidate.revision},
                      {"observed", toString(candidate.observed)}}),
                now);
        return;
    }
}

void DeploymentController::markReplicaLost(const ResourceId& replica) {
    const Tick now = clock_.now();
    const auto it = std::find_if(replicas_.begin(), replicas_.end(),
                                 [&replica](const Replica& candidate) {
                                     return candidate.id == replica;
                                 });
    if (it == replicas_.end()) return;
    const std::string revision = it->revision;
    replicas_.erase(it);
    metrics_.lastChangeAt = now;
    ++metrics_.replacements;  // the slot must be recreated by the next tick
    publish("deployment.replica.lost", replica.toString(), json({{"revision", revision}}), now);
}

ResourceId DeploymentController::createReplica(const std::string& revision, Tick now,
                                               const std::string& cause) {
    Replica replica;
    replica.id = makeId<ResourceId>(ids_);
    replica.revision = revision;
    replica.observed = ObservedState::Creating;
    replica.healthy = true;
    replica.createdAt = now;
    replica.readyAt = now + config_.creationDelayMs;
    replicas_.push_back(replica);

    ++metrics_.creationRequests;
    metrics_.lastChangeAt = now;
    publish("deployment.replica.created", replica.id.toString(),
            json({{"revision", revision}, {"cause", cause}}), now);
    return replica.id;
}

void DeploymentController::deleteReplica(const ResourceId& replica, const std::string& cause,
                                         Tick now) {
    const auto it = std::find_if(replicas_.begin(), replicas_.end(),
                                 [&replica](const Replica& candidate) {
                                     return candidate.id == replica;
                                 });
    if (it == replicas_.end()) return;
    const std::string revision = it->revision;
    replicas_.erase(it);
    ++metrics_.deletions;
    metrics_.lastChangeAt = now;
    publish("deployment.replica.deleted", replica.toString(),
            json({{"revision", revision}, {"cause", cause}}), now);
}

std::size_t DeploymentController::countRevision(const std::string& revision) const noexcept {
    std::size_t count = 0;
    for (const Replica& replica : replicas_) {
        if (replica.revision == revision) ++count;
    }
    return count;
}

void DeploymentController::publish(const char* type, const std::string& subject,
                                   const std::string& detail, Tick now) {
    ++sequence_;
    if (sink_ == nullptr) return;
    SimulationEvent event;
    event.at = now;
    event.type = type;
    event.subject = subject;
    event.detail = detail;
    event.sequence = sequence_;
    sink_->publish(event);
    ++metrics_.publishedEvents;
}

bool DeploymentController::advanceLifecycle(Tick now) {
    bool changed = false;
    for (Replica& replica : replicas_) {
        if (replica.observed == ObservedState::Running) continue;
        if (replica.observed == ObservedState::Creating && now >= replica.readyAt) {
            replica.observed = ObservedState::Running;
            metrics_.lastChangeAt = now;
            publish("deployment.replica.running", replica.id.toString(),
                    json({{"revision", replica.revision},
                          {"createdAt", std::to_string(replica.createdAt)}}),
                    now);
            changed = true;
        }
    }
    return changed;
}

bool DeploymentController::enforceDesired(Tick now) {
    const DesiredDeployment desired{desiredInstances_, desiredState_, currentRevision_};
    const Drift drift = compareDeployment(desired, replicas_);
    lastExplanation_ = drift.explanation;
    if (drift.converged()) return false;

    bool changed = false;
    for (const ResourceId& replica : drift.toReplace) {
        deleteReplica(replica, "remplacement", now);
        ++metrics_.replacements;
        changed = true;
    }
    const std::string deleteCause =
        desiredState_ == DesiredState::Running ? "réduction" : "arrêt du déploiement";
    for (const ResourceId& replica : drift.toDelete) {
        deleteReplica(replica, deleteCause, now);
        changed = true;
    }
    for (std::size_t i = 0; i < drift.toCreate; ++i) {
        createReplica(currentRevision_, now, "convergence");
        changed = true;
    }
    return changed;
}

bool DeploymentController::stepRollout(Tick now) {
    if (!rolloutActive_) return false;

    const std::size_t expectedNew = replaced_ + (batchInFlight_ ? batchCreated_ : 0);
    if (countRevision(targetRevision_) < expectedNew) {
        return rollbackRollout(now, "instance de la nouvelle révision perdue");
    }

    for (const Replica& replica : replicas_) {
        if (replica.revision != targetRevision_) continue;
        if (replica.observed == ObservedState::Running && !replica.healthy) {
            return rollbackRollout(now,
                                   "réplica " + replica.id.toString() + " en échec de santé");
        }
    }

    if (batchInFlight_) {
        bool allRunning = true;
        for (const Replica& replica : replicas_) {
            if (replica.revision != targetRevision_) continue;
            if (replica.observed != ObservedState::Running) {
                allRunning = false;
                break;
            }
        }
        if (!allRunning) {
            if (now >= batchDeadline_) {
                return rollbackRollout(now, "délai de santé de la vague dépassé");
            }
            return false;
        }

        const std::size_t oldCount = countRevision(currentRevision_);
        const std::size_t toDelete = std::min(batchCreated_, oldCount);
        std::vector<ResourceId> oldReplicas;
        for (const Replica& replica : replicas_) {
            if (replica.revision == currentRevision_) oldReplicas.push_back(replica.id);
        }
        for (std::size_t i = 0; i < toDelete; ++i) {
            deleteReplica(oldReplicas[i], "vague de mise à jour", now);
        }
        replaced_ += toDelete;
        batchCreated_ = 0;
        batchInFlight_ = false;
        metrics_.lastChangeAt = now;
        if (countRevision(currentRevision_) == 0) return finishRollout(now);
        return true;
    }

    const std::size_t oldCount = countRevision(currentRevision_);
    if (oldCount == 0) return finishRollout(now);

    const std::size_t batch =
        std::min(sanitizeBatch(config_.rolloutBatchSize), oldCount);
    for (std::size_t i = 0; i < batch; ++i) {
        createReplica(targetRevision_, now, "vague de mise à jour");
    }
    batchCreated_ = batch;
    batchInFlight_ = true;
    batchDeadline_ = now + config_.creationDelayMs + config_.healthTimeoutMs;
    ++wave_;
    if (wave_ > waves_) waves_ = wave_;
    ++metrics_.rolloutEvents;
    metrics_.lastChangeAt = now;
    publish("deployment.rollout.wave", id_.toString(),
            json({{"revision", targetRevision_},
                  {"wave", std::to_string(wave_)},
                  {"waves", std::to_string(waves_)},
                  {"batch", std::to_string(batch)}}),
            now);
    return true;
}

bool DeploymentController::finishRollout(Tick now) {
    currentRevision_ = targetRevision_;
    targetRevision_.clear();
    rolloutActive_ = false;
    batchInFlight_ = false;
    batchCreated_ = 0;
    ++metrics_.rolloutEvents;
    metrics_.lastChangeAt = now;
    publish("deployment.rollout.completed", id_.toString(),
            json({{"revision", currentRevision_},
                  {"replaced", std::to_string(replaced_)}}),
            now);
    lastExplanation_ = "mise à jour progressive terminée: révision " + currentRevision_ +
                       " sur " + std::to_string(replaced_) + " instance(s)";
    replaced_ = 0;
    wave_ = 0;
    waves_ = 0;
    return true;
}

bool DeploymentController::rollbackRollout(Tick now, const std::string& reason) {
    const std::string failedRevision = targetRevision_;
    publish("deployment.rollout.failed", id_.toString(),
            json({{"from", currentRevision_},
                  {"to", failedRevision},
                  {"reason", reason}}),
            now);

    std::vector<ResourceId> doomed;
    for (const Replica& replica : replicas_) {
        if (replica.revision == failedRevision) doomed.push_back(replica.id);
    }
    const std::size_t removed = doomed.size();
    for (const ResourceId& replica : doomed) {
        deleteReplica(replica, "retour arrière", now);
    }

    ++metrics_.rollbacks;
    ++metrics_.rolloutEvents;
    rolloutActive_ = false;
    batchInFlight_ = false;
    rollingBack_ = true;
    targetRevision_.clear();
    batchCreated_ = 0;
    replaced_ = 0;
    wave_ = 0;
    waves_ = 0;
    publish("deployment.rollback.completed", id_.toString(),
            json({{"revision", currentRevision_},
                  {"removed", std::to_string(removed)},
                  {"reason", reason}}),
            now);
    lastExplanation_ = "retour arrière automatique de " + failedRevision + " vers " +
                       currentRevision_ + ": " + reason;
    return true;
}

DeploymentPhase DeploymentController::computePhase() const noexcept {
    if (rollingBack_) return DeploymentPhase::RollingBack;
    if (rolloutActive_) return DeploymentPhase::RollingOut;
    if (desiredState_ == DesiredState::Absent) {
        return replicas_.empty() ? DeploymentPhase::Absent : DeploymentPhase::Scaling;
    }
    if (desiredState_ == DesiredState::Stopped) {
        return replicas_.empty() ? DeploymentPhase::Stopped : DeploymentPhase::Scaling;
    }

    std::size_t provisioning = 0;
    std::size_t unhealthy = 0;
    std::size_t healthy = 0;
    for (const Replica& replica : replicas_) {
        if (replica.observed == ObservedState::Running) {
            if (replica.healthy) {
                ++healthy;
            } else {
                ++unhealthy;
            }
        } else {
            ++provisioning;
        }
    }
    if (replicas_.size() == desiredInstances_ && provisioning == 0 && unhealthy == 0 &&
        healthy == desiredInstances_) {
        return DeploymentPhase::Converged;
    }
    if (replicas_.size() != desiredInstances_) return DeploymentPhase::Scaling;
    return DeploymentPhase::Recovering;
}

void DeploymentController::refreshMetrics() { metrics_ = currentMetrics(); }

DeploymentMetrics DeploymentController::currentMetrics() const {
    DeploymentMetrics metrics = metrics_;
    metrics.desiredInstances = desiredInstances_;
    metrics.observedInstances = replicas_.size();
    metrics.healthyInstances = 0;
    metrics.provisioningInstances = 0;
    metrics.unhealthyInstances = 0;
    for (const Replica& replica : replicas_) {
        if (replica.observed == ObservedState::Running) {
            if (replica.healthy) {
                ++metrics.healthyInstances;
            } else {
                ++metrics.unhealthyInstances;
            }
        } else {
            ++metrics.provisioningInstances;
        }
    }

    const auto units = static_cast<std::int64_t>(replicas_.size());
    metrics.provisionedCapacity = Capacity{config_.capacityPerReplica.cpuMilli * units,
                                           config_.capacityPerReplica.ramMiB * units,
                                           config_.capacityPerReplica.storageMiB * units};
    metrics.convergence =
        desiredInstances_ == 0
            ? 1.0
            : std::min(1.0, static_cast<double>(metrics.healthyInstances) /
                                static_cast<double>(desiredInstances_));
    return metrics;
}

bool DeploymentController::reconcile() {
    const Tick now = clock_.now();
    ++metrics_.reconciliations;
    if (rollingBack_) rollingBack_ = false;

    bool changed = advanceLifecycle(now);
    for (const Replica& replica : replicas_) {
        if (replica.observed == ObservedState::Running) ++metrics_.healthChecks;
    }
    if (rolloutActive_ && desiredState_ != DesiredState::Running) {
        changed = rollbackRollout(now, "déploiement arrêté pendant la mise à jour") || changed;
    }
    if (rolloutActive_) {
        changed = stepRollout(now) || changed;
    } else {
        changed = enforceDesired(now) || changed;
    }

    const DeploymentPhase nextPhase = computePhase();
    if (nextPhase == DeploymentPhase::Converged && phase_ != DeploymentPhase::Converged) {
        std::size_t healthy = 0;
        for (const Replica& replica : replicas_) {
            if (replica.observed == ObservedState::Running && replica.healthy) ++healthy;
        }
        publish("deployment.converged", id_.toString(),
                json({{"instances", std::to_string(healthy)},
                      {"revision", currentRevision_}}),
                now);
    }
    if (nextPhase != phase_) changed = true;
    phase_ = nextPhase;
    refreshMetrics();
    return changed;
}

DeploymentSnapshot DeploymentController::snapshot() const {
    DeploymentSnapshot view;
    view.id = id_;
    view.tenant = config_.tenant;
    view.project = config_.project;
    view.name = config_.name;
    view.templateName = config_.templateName;
    view.zone = config_.zone;
    view.currentRevision = currentRevision_;
    view.targetRevision = targetRevision_;
    view.phase = phase_;
    view.desired = desiredState_;

    std::size_t provisioning = 0;
    std::size_t unhealthy = 0;
    for (const Replica& replica : replicas_) {
        if (replica.observed == ObservedState::Running) {
            if (!replica.healthy) ++unhealthy;
        } else {
            ++provisioning;
        }
    }
    if (replicas_.empty()) {
        view.observed = desiredState_ == DesiredState::Absent
                            ? ObservedState::Absent
                            : (desiredState_ == DesiredState::Stopped ? ObservedState::Stopped
                                                                      : ObservedState::Creating);
    } else if (unhealthy > 0) {
        view.observed = ObservedState::Degraded;
    } else if (provisioning > 0) {
        view.observed = ObservedState::Creating;
    } else {
        view.observed = ObservedState::Running;
    }

    view.desiredInstances = desiredInstances_;
    view.observedInstances = replicas_.size();
    view.metrics = currentMetrics();
    view.healthyInstances = view.metrics.healthyInstances;
    view.rollout.active = rolloutActive_;
    view.rollout.fromRevision = currentRevision_;
    view.rollout.toRevision = targetRevision_;
    view.rollout.wave = wave_;
    view.rollout.waves = waves_;
    view.rollout.replaced = replaced_;
    view.replicas = replicas_;
    return view;
}

}  // namespace nimbus::f4
