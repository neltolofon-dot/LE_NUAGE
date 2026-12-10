# Diagramme de classes du moteur cloud

> **État historique — contribution Steve.** Les résultats et limites de ce document décrivent la branche Windows avant intégration. Pour l'état courant de Nimbus (sept parcours intégrés, validation et blocage S10), consulter la [validation finale](../FINAL-VALIDATION.md) et [la démonstration intégrée](../DEMONSTRATION.md). Les tests Windows de cette version fusionnée restent à rejouer.

Le moteur est séparé en trois couches : les **contrats** (`contracts/`) ne
contiennent que des types, interfaces et doubles de test ; les **implémentations**
(`nimbus-core/f1-resources`, `f2-networks`, `f3-scheduler`, `f4-controllers`,
`f11-chaos`) ne dépendent que des contrats ; la **simulation** (`hotes/`) fournit
une infrastructure physique simulée et les scènes de démonstration.

## 1. Contrats et types partagés

```mermaid
classDiagram
    direction LR

    class StrongId~Tag~ {
        +isValid() bool
        +toString() string
        +fromString(text) StrongId
    }

    class Capacity {
        +int64 cpuMilli
        +int64 ramMiB
        +int64 storageMiB
        +fitsWithin(other) bool
        +isNegative() bool
    }

    class ResourceSpec {
        +ResourceKind kind
        +DesiredState desired
        +string name
        +string image
        +string availabilityZone
        +Capacity requested
        +optional~HostId~ pinnedHost
    }

    class ResourceStatus {
        +ObservedState observed
        +Tick since
        +string detail
        +optional~HostId~ placedOn
    }

    class IResource {
        <<interface>>
        +id() ResourceId
        +tenantId() TenantId
        +projectId() optional~ProjectId~
        +kind() ResourceKind
        +spec() ResourceSpec
        +status() ResourceStatus
        +reconcile(observed) bool
    }

    class IHost {
        <<interface>>
        +totalCapacity() Capacity
        +freeCapacity() Capacity
        +zone() string
    }

    class IVirtualMachine {
        <<interface>>
        +isContainer() bool
        +image() string
    }

    class INetwork {
        <<interface>>
        +cidr() string
        +overlaps(other) bool
    }

    class IVolume {
        <<interface>>
        +sizeMiB() Bytes
    }

    class IDeployment {
        <<interface>>
        +desiredInstances() size_t
        +healthyInstances() size_t
    }

    class IPlacementStrategy {
        <<interface>>
        +name() string
        +decide(request, hosts) PlacementDecision
    }

    class IHostCatalog {
        <<interface>>
        +hosts() vector~IHost*~
        +resourcesOn(host) vector~ResourceId~
        +usedCapacity(host) Capacity
        +priorityOf(resource) int32
        +capacityOf(resource) Capacity
    }

    class IEventSink {
        <<interface>>
        +publish(event)
    }

    class IIdGenerator {
        <<interface>>
        +next128() StrongId
    }

    class ISimClock {
        <<interface>>
        +now() Tick
        +advance(delta)
    }

    class IDeterministicRng {
        <<interface>>
        +nextU64() uint64
        +fork(label) IDeterministicRng
    }

    class IBillingEngine {
        <<interface>>
        +checkQuota(tenant, additional) QuotaDecision
        +invoice(tenant, from, to) Invoice
        +independentRecompute(tenant, from, to) Money
    }

    class ICloudEngine {
        <<interface>>
        +listResources(context, filter)
        +getResource(context, id)
        +createResource(context, spec, key)
        +setDesiredState(context, id, desired)
        +previewPlacement(context, request)
        +snapshot(context)
        +utilization(context)
        +inject(event)
    }

    StrongId <.. ResourceSpec
    Capacity <.. ResourceSpec
    ResourceSpec <.. IResource
    ResourceStatus <.. IResource
    IResource <|-- IHost
    IResource <|-- IVirtualMachine
    IResource <|-- INetwork
    IResource <|-- IVolume
    IResource <|-- IDeployment
    IPlacementStrategy ..> IHostCatalog : utilise
    ICloudEngine ..> IPlacementStrategy : expose les décisions
```

Notes vérifiées dans le code :

- `IResource::reconcile` est **idempotent** : il renvoie `true` uniquement si
  l'état observé, le détail ou l'hôte changent (`f1/ResourceModel.cpp`,
  `applyObserved`).
- `ICloudEngine` est le contrat d'entrée de l'API, mais **aucun adaptateur réel**
  n'est fourni dans cette branche. `FakeCloudEngine` est un double de test, jamais
  une preuve du moteur réel (commentaire explicite dans `contracts/Engine.hpp`).
- `IBillingEngine` est défini dans les contrats ; la scène 2 fournit une
  implémentation locale `LocalQuota` pour le gate de quota, sans facturation.

## 2. Implémentation F1 : modèle et persistance

```mermaid
classDiagram
    direction LR

    class EngineDatabase {
        +open(path) Result~EngineDatabase~
        +db() QSqlDatabase
        +migrate() Result~void~
        +prepare(query, sql) Result~void~
    }

    class ResourceStore {
        +upsertTenant(tenant, label)
        +upsertProject(project, tenant, name)
        +createHost(definition) HostId
        +create(tenant, spec, key) ResourceId
        +get(tenant, id) IResource
        +list(tenant, filter) vector~IResource~
        +setDesired(tenant, id, desired)
        +updateStatus(tenant, id, observed)
        +remove(tenant, id)
        +place(record)
        +unplace(tenant, id)
        +placements() vector~PlacementRecord~
        +allocateAddress(tenant, network, owner) string
        +saveDeployment(record)
        +appendEvent(event, seed)
    }

    class ResourceImpl~Interface~ {
        #ResourceFields fields_
        +reconcile(observed) bool
    }

    class TenantResource
    class ProjectResource
    class HostResource {
        -Capacity used_
        +freeCapacity() Capacity
    }
    class VmResource
    class NetworkResource {
        -string cidr_
        +overlaps(other) bool
    }
    class SecurityGroupResource
    class PublicAddressResource
    class VolumeResource
    class DeploymentResource

    class ResourceFields {
        +ResourceId id
        +TenantId tenant
        +optional~ProjectId~ project
        +ResourceSpec spec
        +ResourceStatus status
        +Tags tags
    }

    class PlacementRecord {
        +ResourceId resource
        +TenantId tenant
        +HostId host
        +string strategy
        +string explanation
        +int32 priority
        +Tick at
    }

    class DeploymentRecord {
        +DeploymentId id
        +TenantId tenant
        +int32 desiredInstances
        +int32 minInstances
        +int32 maxInstances
        +Tick cooldownMs
        +string version
        +string previousVersion
    }

    ResourceStore --> EngineDatabase : une connexion par instance
    ResourceStore ..> ResourceImpl : construit
    ResourceStore ..> PlacementRecord
    ResourceStore ..> DeploymentRecord
    ResourceImpl <|-- TenantResource
    ResourceImpl <|-- ProjectResource
    ResourceImpl <|-- HostResource
    ResourceImpl <|-- VmResource
    ResourceImpl <|-- NetworkResource
    ResourceImpl <|-- SecurityGroupResource
    ResourceImpl <|-- PublicAddressResource
    ResourceImpl <|-- VolumeResource
    ResourceImpl <|-- DeploymentResource
    ResourceImpl --> ResourceFields
```

Points d'architecture :

- `ResourceStore` ne possède pas la base : il reçoit `EngineDatabase&`,
  `IIdGenerator&` et `ISimClock&` par référence. Les identifiants et le temps
  sont donc injectables et rejouables.
- Chaque `EngineDatabase` porte **une connexion QtSql confinée à son thread** ;
  l'utiliser depuis un autre thread lève `InternalException`. WAL, clés
  étrangères et `busy_timeout` sont activés à l'ouverture ; les migrations
  s'exécutent dans une transaction et refusent un checksum modifié.
- Les ressources hôtes sont globales (`tenantId()` invalide) ; les ressources
  locataires portent toujours `tenant_id`, filtré **avant** la recherche.

## 3. Implémentations F2, F3, F4, F11 et simulation

```mermaid
classDiagram
    direction LR

    class IPv4Address {
        +parse(text) Result~IPv4Address~
        +toString() string
        +value() uint32
    }
    class Cidr {
        +parse(text) Result~Cidr~
        +network() IPv4Address
        +broadcast() IPv4Address
        +firstUsable() IPv4Address
        +hostCount() uint64
        +contains(address) bool
        +overlaps(other) bool
    }
    class Ipam {
        -Cidr pool_
        +allocate(owner, reservedUntil) IpAllocation
        +release(address)
        +releaseExpired(now) size_t
    }
    class SecurityGroup {
        -vector~Rule~ rules_
        -map~ConnectionKey,Tick~ connections_
        +addRule(rule)
        +isAllowed(ingress, protocol, port, remote, now) bool
        +expireConnections(now)
    }
    class NetworkPairing {
        -NetworkEndpoint first_
        -NetworkEndpoint second_
        -PairingState state_
        +consent(tenant)
        +withdraw(tenant)
        +isActive() bool
        +refusalReason() string
    }

    class FirstFitStrategy
    class WeightedScoreStrategy {
        -IHostCatalog* catalog_
        +decide(request, hosts) PlacementDecision
    }
    class Scheduler {
        -IPlacementStrategy& strategy_
        -IHostCatalog& catalog_
        -IBillingEngine* quotas_
        +place(request, hosts) PlacementDecision
        +replan(pending, hosts) vector~ReplacementOutcome~
        +utilization(hosts) PlatformUtilization
    }
    class Constraints {
        <<utility>>
        +evaluateHost(host, request, catalog) Eligibility
    }

    class Reconciler {
        <<utility>>
        +compareDeployment(desired, replicas) Drift
    }
    class Autoscaler {
        +observe(loadPercent, at) ScaleDecision
        +reset(desired, at)
    }
    class DeploymentController {
        +reconcile() bool
        +observeLoad(percent)
        +requestRevision(revision)
        +markReplicaUnhealthy(id)
        +snapshot() DeploymentSnapshot
    }

    class ChaosGenerator {
        +generate(inventory) Result~ChaosSchedule~
    }
    class ChaosSchedule {
        +events() vector~SimulationEvent~
        +isHostDownAt(host, at) bool
        +isZoneDownAt(zone, at) bool
    }

    class SimulatedHost
    class SimulatedFleet {
        +addHost(id, name, zone, total) HostId
        +failHost(host, reason) bool
        +failZone(zone, reason) size_t
        +place(placement) Result~void~
        +placementsOnDownHosts() vector~SimulatedPlacement~
    }
    class TranscriptSink {
        +publish(event)
        +events() vector~SimulationEvent~
    }

    Cidr --> IPv4Address
    Ipam --> Cidr
    Scheduler --> IPlacementStrategy
    Scheduler --> IHostCatalog
    Scheduler --> IBillingEngine
    FirstFitStrategy ..|> IPlacementStrategy
    WeightedScoreStrategy ..|> IPlacementStrategy
    WeightedScoreStrategy ..> Constraints
    Scheduler ..> Constraints
    DeploymentController --> Autoscaler
    DeploymentController ..> Reconciler
    ChaosGenerator --> ChaosSchedule
    ChaosGenerator ..> IDeterministicRng
    SimulatedFleet ..|> IHostCatalog
    SimulatedFleet --> SimulatedHost
    TranscriptSink ..|> IEventSink
    SimulatedFleet ..> SimulatedPlacement
```

Précisions sur les frontières :

- `Scheduler` ne décide pas à la place de la stratégie : il ajoute le **quota**,
  la **préemption** et l'**ordre de reprise**, puis délègue le choix d'hôte à
  `IPlacementStrategy`.
- `DeploymentController` ne persiste pas ses réplicas : il travaille sur un
  vecteur en mémoire et publie des `SimulationEvent`. La table `deployments`
  existe et `ResourceStore::saveDeployment` est testée, mais le contrôleur n'est
  pas encore branché dessus.
- `ChaosGenerator` ne lit ni l'horloge ni le hasard système : il dérive des flux
  nommés depuis une graine et un inventaire fournis par l'appelant.
- `SimulatedFleet` implémente exactement `IHostCatalog`, ce qui permet aux
  règles F3 de tourner sans modification contre un monde simulé.
