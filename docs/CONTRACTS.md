# Contrats partagés

Référence : tous les en-têtes de `contracts/include/nimbus/contracts/`. Les interfaces décrivent la cible, pas une implémentation métier. Nel possède l’architecture des contrats ; **tout changement de signature, champ, unité, code ou sémantique est coordonné avec Steve**, puis adapté et testé chez tous les consommateurs. Les propriétaires ci-dessous sont les référents de chaque fichier.

## Inventaire exhaustif des types et interfaces

### `Types.hpp` — Nel

- `Tick` : int64, millisecondes depuis le début simulé ; `Money` : int64, plus petite unité monétaire ; `Bytes` : compteur int64 dont l’unité effective est indiquée par le champ.
- `StrongId<Tag>` : stockage 16 octets (128 bits), nul invalide, construction explicite, `raw`, `isValid`, `toString`, `fromString`, égalité/inégalité et spécialisation `std::hash`. Tags distincts sans conversion implicite : `OpaqueTag`, `TenantTag`, `ProjectTag`, `HostTag`, `ResourceTag`, `UserTag`, `RoleTag`, `SessionTag`, `PolicyTag`, `SecretTag`, `DeploymentTag`.
- Alias : `TenantId`, `ProjectId`, `HostId`, `ResourceId`, `UserId`, `RoleId`, `SessionId`, `PolicyId`, `SecretId`, `DeploymentId`. `IIdGenerator::next128` fournit les octets ; `makeId<Id>` construit l’alias choisi.
- `ResourceKind` : Tenant, Project, Host, VirtualMachine, Container, Volume, Network, SecurityGroup, PublicAddress, Deployment.
- `DesiredState` : Unspecified=0, Absent=1, Present=2, Running=3, Stopped=4. `ObservedState` : Unknown=0, Pending=1, Creating=2, Running=3, Degraded=4, Stopped=5, Failed=6, Deleting=7, Absent=8. `toString` pour ces trois enums.
- `Capacity` : cpuMilli (milli-cœurs), ramMiB, storageMiB ; somme, différence, égalité, `fitsWithin`, `isNegative`. Pas de saturation : les débordements doivent être contrôlés dans le cœur.
- `Tags` : map string/string. `StateTransition` : date, ancien/nouvel état observé, raison. `ResourceFilter` : filtres optionnels type/désiré/observé/projet, correspondance exacte de toutes les étiquettes et limite (200 par défaut), jamais autorité locataire.

### `Errors.hpp` — Nel

`ErrorCode` est stable, jamais renuméroté : Ok=0, InvalidArgument=1, Unauthenticated=2, Forbidden=3, NotFound=4, Conflict=5, AlreadyExists=6, RateLimited=7, QuotaExceeded=8, ReplayDetected=9, SignatureInvalid=10, Expired=11, ValidationFailed=12, PreconditionFailed=13, StorageFailure=14, Unavailable=15, Internal=16.

`Error` contient code et détail **interne**. `toString`, `errorCodeFromString`, `publicMessage` assurent conversion et message public sobre. `Result<T>` contient valeur ou erreur : `isOk`, conversion bool, `value`, `take`, `error`, `code`, `map` ; consulter le statut avant accès. `Result<void>` représente succès ou erreur sans valeur.

`NimbusException` est abstraite avec `code()` ; dérivées finales `ValidationException`, `AuthenticationException`, `AuthorizationException`, `NotFoundException`, `StorageException`, `InternalException`. `codeOf` traduit les exceptions. Aucun détail interne brut vers le client.

### `Clock.hpp` — Nel

`ISimClock` : `now`, `advance`, `set`, `subscribe` ; `ManualSimClock` maintient temps et callbacks, pilotable par QTimer ou harnais. `IDeterministicRng` : `nextUint64`, `bounded` (borne supérieure exclusive), `fork(label)` pour flux indépendants. `SplitMix64Rng` fournit le RNG déterministe ; `seedFromLabel` utilise FNV-1a.

`SeededIdGenerator` produit des identifiants rejouables : **pas cryptographiquement sûr**. `RandomIdGenerator` utilise `std::random_device` hors scènes rejouables ; ne pas en déduire une garantie de sécurité indépendante de la plateforme. Injecter horloge/RNG, ne pas partager un état mutable global.

### `Resources.hpp` — Steve

- `ResourceSpec` : type, désiré, nom, image, gabarit, zone, capacité demandée, étiquettes, hôte imposé optionnel, affinité/anti-affinité, priorité.
- `ResourceStatus` : observé, date, détail, placement optionnel, historique.
- `IResource` : identifiant, locataire, projet optionnel, type, spec, statut, tags ; `reconcile(observed)` idempotent renvoie si un changement a eu lieu. Destructeur virtuel.
- `IHost` : capacités totale/libre et zone ; type Host final. `IVirtualMachine` : `isContainer`, image, type VM ou Container. `INetwork` : CIDR et chevauchement. `IVolume` : taille MiB. `IDeployment` : nombres d’instances désirées/saines. Ces familles étendent `IResource`.
- `CidrBlock` : préfixe canonique validé, égalité/inégalité ; pas d’arithmétique CIDR implémentée par ce DTO.
- `IpAllocation` : adresse, propriétaire ressource, expiration de réservation, marque réservée.
- `SecurityGroupRule` : sens ingress, protocole tcp/udp/icmp, plage de ports, CIDR, état stateful (réponses implicitement autorisées).
- `SimulationEvent` : date, type (`host.failed`, `zone.failed`, `link.latency`…), sujet, détail JSON sans secret, séquence. `IEventSink::publish` distribue l’événement simulé.

### `Placement.hpp` — Steve

`PlacementRequest` : tenant/projet/ressource, capacité, zone préférée, affinités, priorité, autorisation de préemption et date. Le tenant interne est dérivé du contexte, jamais adopté depuis le client.

`Rejection` : hôte et raison. `PlacementDecision` : placé ou non, hôte optionnel, stratégie, explication toujours renseignée, exclusions ordonnées, préemption et victimes. `IPlacementStrategy` : `name`, `decide(request, hosts)` ; pointeurs `IHost*` empruntés, sans transfert de propriété. `PlatformUtilization` : capacité totale/allouée, taux de remplissage et fragmentation en double pour affichage uniquement, jamais argent.

### `Identity.hpp` — Nel

`Origin` : hôte/port, `toString`. `AuthenticationLevel` : None=0, Signed=1, Mfa=2, AssumedRole=3.

`AuthContext` : tenant faisant autorité issu de l’authentification vérifiée, acteur, session, rôles, rôle assumé optionnel, niveau, preuve MFA, origine, dates d’authentification/expiration, nonce. `isAuthenticated` exige tenant/acteur valides et niveau non nul ; `isExpired(now)` teste `now >= expiresAt`. Ces helpers ne remplacent pas vérification cryptographique, révocation ou politiques. Principal sans tenant rejeté avant appel métier.

`RoleAssumption` : rôle, acteur, émission, expiration, nonce, révocation. `PermissionBound` : actions maximales, capacité maximale et plafond de dépense.

### `Policy.hpp` — Nel

`Effect` : Deny=0/Allow=1. `ConditionKind` : None, SourceAddress, TimeWindow, ResourceTag, MfaRequired, MaxResources ; `toString` pour les deux.

`PolicyCondition` : type/clé/valeur. `PolicyStatement` : effet, actions, ressources, conditions, sid. `PolicyDocument` : id, version (défaut `2026-10-01`), tenant, nom, statements, utilisateurs/rôles attachés, `toJson`. `PolicyValidationIssue` : chemin et message.

`AccessRequest` : contexte, action, ressource, type, tags, capacité optionnelle ; `matchedPolicies` rempli uniquement par le moteur. `Decision` : allowed, effet, raison, politique, statements évalués ; défaut refus.

`IPolicyEngine` : `evaluate`, `validate`, `whoCanAccess`. Ordre obligatoire : refus explicite, autorisation explicite, sinon refus implicite, avec plafonds. `IPolicySimulator::can` renvoie `Answer` (question, réponse, explications).

`PrivilegePath` : Kind SelfPolicyEdit/RoleEscalation/RoleTransfer/ResourceTakeover, étapes, politiques, explication, correction minimale, sévérité 0–100. `IPrivilegeAnalyzer` : `findEscalationPaths`, `findings`.

### `Audit.hpp` — Nel

`AuditEvent` : séquence, date, tenant/acteur optionnels (appel non authentifié possible), méthode, chemin, origine, résultat, politique, hash de requête canonique, hash précédent, hash courant. Chaînage HMAC-SHA256 prévu sur séquence/date/tenant/acteur/méthode/chemin/origine/résultat/politique/hash requête/hash précédent. Aucun secret, même pas son condensat de valeur ; la construction du hash de requête doit respecter cette interdiction.

`AnomalyKind` : Burst, Enumeration, RepeatedDenials, UnusualOrigin, ReplayAttempt, avec `toString`. `Anomaly` : type/date/tenant optionnel/origine/détail/confiance. `AuditQuery` : tenant optionnel, intervalle et limite (200). Le filtre ne donne pas de privilège global.

`IAuditLog` : `append` (échec fermé : échec de l’appel entier), `query`, `anomalies`, `verifyChain` (0 si valide, sinon premier lien fautif indexé à partir de 1).

Implémentation F9 : `nimbus::core::audit::AuditLog`, sans modification de cette
interface. La séquence/tête est attribuée par le journal, les alertes sont
authentifiées et les requêtes/exportations sont bornées. `exportCsv` est une
méthode supplémentaire de cette implémentation, pas une nouvelle méthode du
contrat partagé. Voir `AUDIT.md` pour le modèle de menace et les limites.

Précision F7 pour le consommateur API : puisque les paramètres signés peuvent
contenir un jeton de session, `AuditEvent::requestHash` est calculé à partir
d'une projection canonique **expurgée**, et non du message signé brut.
Ne pas journaliser ni condenser la valeur du jeton, d'une clé ou d'un secret.
Une erreur d'audit après mutation ne signifie pas rollback ; conserver le
résultat et sa preuve non livrée, sans réexécuter l'effet. Les méthodes et
champs du contrat restent inchangés.

### `Billing.hpp` — Nel

`UsageEvent` : séquence, période, tenant, ressource, gabarit, cpuSeconds, storageMiBSeconds, trafficMiB. `Quota` : maxima VM/CPU/RAM/stockage/réseaux et limites monétaires souple/dure. `QuotaUsage` : consommations correspondantes et dépense.

`QuotaDecisionKind` : Within/SoftLimit/HardLimit ; `QuotaDecision` ajoute l’explication. `InvoiceLine` : libellé, quantité entière, prix unitaire entier, montant exact. `Invoice` : tenant, période, lignes, sous-total, taxe, total, condensat de vérification.

`IMeter` : `record`, `events` filtrés par tenant/période. `IBillingEngine` : `invoice`, `independentRecompute`, `checkQuota(tenant, additional)`. L’appelant interne impose le tenant authentifié ; arrondi dans `DATABASE.md`.

### `Secrets.hpp` — Nel

`SecretMetadata` : id, tenant, nom, version courante, création/rotation. `SecretVersionInfo` : version, création, actif, nonce de chiffrement base64 (pas valeur).

`ISecretStore` : `put`, `get` (version 0 : sélection courante à implémenter), `rotate`, `list`, `versions`, tous avec `AuthContext` et autorisation IAM. Le clair nécessaire à put/get reste limité en mémoire au traitement autorisé. `ISecretEnvelope` : encrypt/decrypt par tenant ; cible OpenSSL EVP, AES-256-GCM et clé locataire enveloppée par clé maîtresse. Pas encore implémenté.

### `Snapshots.hpp` — Nel

DTO copiés par valeur, traités comme immuables après publication :

- `ResourceSnapshot` : id, tenant, projet/hôte optionnels, type, désiré/observé, nom/zone/image, capacité, tags, mise à jour.
- `TopologyNodeSnapshot` : id, libellé, zone, type, état, coordonnées, animation de réparation.
- `TopologyLinkSnapshot` : source, destination, libellé, dégradation.
- `DashboardMetrics` : remplissage, fragmentation, coût entier, appels/seconde, alertes actives, utilisation.
- `ConsoleSnapshot` : date, focusedTenant, ressources, nœuds, liens, alertes, métriques. `focusedTenant` est un filtre d’affichage, jamais autorité d’accès.
- `IConsoleFeed::snapshot(context)` : production asynchrone et consommation via signal mis en file, appel peu coûteux.

### `Engine.hpp` — Steve (frontière coordonnée Nel)

`ICloudEngine` expose `listResources`, `getResource`, `createResource` avec clé d’idempotence string, `setDesiredState`, `previewPlacement`, `snapshot`, `utilization`, tous avec `AuthContext`. List/get filtrent **avant** exécution ; absent et étranger donnent le même NotFound. `inject(SimulationEvent)` est une entrée de simulation privilégiée interne, pas une route publique implicite ; `clock()` retourne l’horloge injectée.

L’API appelle cette frontière ; **console et Chacal passent par `IApiClient`**, jamais directement par le moteur ou SQL.

### `Api.hpp` — Nel

`ApiRequest` : méthode majuscule, chemin commençant par `/`, octets canoniques signés, body JSON compact, keyId public, signatureHex HMAC-SHA256, timestamp, nonce, idempotencyKey uint32 (0 par défaut). La frontière moteur utilise une string : conversion canonique à fixer conformément au protocole.

`ApiResponse` : statut uint16 (200 par défaut), ErrorCode, body JSON et requestId. `IApiClient` : `call` renvoie `Result<ApiResponse>`, `isConnected` indique la connexion. `RateLimitState` : tenant, jetons, date de renouvellement.

### `TestDoubles.hpp` — Nel

**Test double, jamais preuve du moteur réel.**

`FakeFixtureTenants` : alpha, beta, chacal ; `makeFakeFixture` construit les mêmes tenants/ressources avec générateur et horloge injectés. `FakeCloudEngine` implémente la frontière pour fixtures (graine par défaut `0xC0FFEE`), expose `fixture()` et `injectedEvents()`. Ce n’est ni ordonnanceur, ni réconciliateur, ni persistance de production.

`FakePolicyEngine` utilise des documents en mémoire ; `validate` et `whoCanAccess` retournent des listes vides. `FakeAuditLog` garde des entrées en mémoire ; `anomalies` retourne vide et `verifyChain` retourne toujours 0. Cela ne prouve absolument pas validation des politiques, détection d’anomalies ou détection de falsification.

### `Contracts.hpp` — Nel

En-tête parapluie de tous les fichiers ci-dessus ; sa modification relève également de l’accord Nel/Steve.

## Threads, signaux et transactions

Les interfaces C++ n’annoncent aucune sûreté multithread implicite. Sérialiser les mutations dans le worker propriétaire ; ne pas partager horloge, RNG, callbacks ou doubles mutables sans synchronisation. Références/pointeurs empruntés doivent rester valides pendant l’appel. Les DTO traversent les threads par copie ; déclarer/enregistrer les métatypes Qt nécessaires lors de l’intégration, utiliser connexions queued et contexte QObject. Aucun signal métier Qt n’est actuellement défini par ces interfaces.

| Connexion logique | Base | Propriétaire / périmètre |
|---|---|---|
| API | `api.sqlite` | Nel, nonces et idempotence |
| IAM | `iam.sqlite` | Nel, F5 |
| Audit | `audit.sqlite` | Nel, F9 |
| Facturation | `billing.sqlite` | Nel, F10 |
| Secrets | `secrets.sqlite` | Nel, F8 |
| Moteur | `engine.sqlite` | Steve, F1–F4, F11 |

Connexions distinctes, nommées et confinées au thread créateur ; console/Chacal n’en ouvrent aucune. Transactions courtes, un writer par base. Aucun contrat actuel ne réalise une transaction distribuée entre mutation, audit et idempotence : une stratégie durable d’intention/reprise est nécessaire avant de revendiquer atomicité ou échec fermé sans effet résiduel. Voir `DATABASE.md`.
