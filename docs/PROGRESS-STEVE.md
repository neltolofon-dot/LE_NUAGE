# Progression — EDJROSSE Steve

## État courant

- **Branche** : `feat/cloud-engine`, créée depuis le socle (`main`).
- **Responsabilités** : F1, F2, F3, F4, F11 et simulateur `hotes`.
- **Dernière validation** : build Ninja Debug avec `NIMBUS_WERROR=ON` + `ctest`
  → **19/19 tests passent**, dont `hotes.scenes` (9) et
  `f11.chaos_generator` (14).
- **Scènes 1 à 4** : exécutables et auto-vérifiées par `hotes` ; l'intégration
  console/API (Nel) n'est pas faite.

## Ce qui est terminé

### F1 — Modèle de ressources et persistance SQLite (terminé)

- `nimbus-core/f1-resources/schema/001_initial.sql` : migration 001 (références
  locataires/projets, hôtes, ressources, spécifications, statut, historique, étiquettes,
  réseaux, sous-réseaux, allocations IP, groupes de sécurité et règles, adresses publiques,
  volumes, déploiements, placements, journal de chaos, clés d'idempotence). Schéma embarqué
  à la configuration, appliqué dans une transaction, somme de contrôle vérifiée.
- `EngineDatabase` : connexion QtSql confinée à son thread, WAL, clés étrangères, délai
  d'attente borné, requêtes préparées. Correction : un handle déplacé ne ferme plus la
  connexion appartenant à sa destination.
- `ResourceStore` : locataires/projets (copies d'affichage), hôtes (capacité, zone, état),
  création polymorphe des VM, conteneurs, volumes, réseaux (CIDR + sous-réseau), groupes de
  sécurité, adresses publiques et déploiements ; lecture par type concret via `makeResource` ;
  étiquettes, historique de transitions, états désiré/observé distincts, placement,
  allocations IP, déploiements et journal de chaos. Identifiants 128 bits fournis par le
  générateur injecté, jamais devinés.
- Isolation : chaque requête filtre `tenant_id` **avant** la recherche de ligne ; une
  ressource étrangère renvoie `NotFound`, jamais `Forbidden`. Création idempotente par clé +
  empreinte (conflit si la clé est réutilisée avec une autre demande).
- Tests : `tests/test_resources.cpp` (modèle pur, sans I/O) et `tests/test_store.cpp`
  (SQLite réel : aller-retour de tous les types, étiquettes, projet, historique,
  idempotence, filtres, isolation, hôtes, réseaux/allocations, déploiements, journal,
  entrées invalides).

### F2 — Réseaux privés (terminé)

- CIDR maison (`nimbus/f2/Cidr.hpp`) : analyse stricte, forme canonique, plage utilisable,
  appartenance, chevauchement, découpage en sous-réseaux borné à 65 536 enfants.
- IPAM : allocation de la plus petite adresse libre, libération contrôlée par propriétaire
  (`NotFound` uniforme sinon), baux expirables, `reserve()` pour recharger une allocation
  persistée. Réseau, passerelle et diffusion ne sont jamais distribués ; /31 et /32 n'offrent
  aucune adresse allouable. Curseur d'allocation pour éviter un balayage complet du pool à
  chaque appel.
- Groupes de sécurité : règles entrantes/sortantes validées (protocole, ports, CIDR), refus
  par défaut, suivi de connexions à état avec expiration, fermeture explicite et délai
  configurable ; seule une règle entrante `stateful` ouvre la réponse sortante.
- Appairage : refus si même locataire ou CIDR chevauchants, activation uniquement après
  consentement explicite des deux propriétaires, retrait immédiat, réactivation possible.
- Tests : `f2.cidr` (36), `f2.ipam` (17), `f2.security_group` (17), `f2.pairing` (16),
  couvrant cas nominaux, refus et limites (préfixes 0/31/32, explosion de sous-réseaux,
  pool plein, adresses spéciales, ports 0/65535, expiration, non-propriétaire).
- Isolation : toutes les opérations de réseau persistées passent par `tenant_id` (F1) ; au
  niveau F2, un locataire étranger ne peut ni consentir à un appairage ni libérer une adresse
  qui ne lui appartient pas.

### F3 — Ordonnanceur (terminé)

- Deux stratégies polymorphes interchangeables derrière `IPlacementStrategy` :
  `first-fit` (premier hôte éligible dans l'ordre du catalogue) et `weighted-score`
  (0,45 CPU + 0,35 RAM + 0,20 stockage restants, égalité tranchée sur `HostId`).
- `nimbus/f3/Constraints.*` : évaluation unique des contraintes dures (état observé,
  zone, CPU/RAM/stockage, affinité, anti-affinité) partagée par les deux stratégies et
  par la préemption, avec un motif de refus par hôte.
- `nimbus/f3/Scheduler.*` : orchestration commune.
  - Barrière de quota via `contracts::IBillingEngine::checkQuota` (interface convenue avec
    Nel) : `HardLimit` refuse et explique, `SoftLimit` place et le signale, erreur propagée.
  - Préemption uniquement si `PlacementRequest::allowPreemption` ; victimes de priorité
    strictement inférieure, triées par priorité puis identifiant, évincées au minimum
    nécessaire et jamais deux fois dans la même passe ; jamais sur un refus de
    zone/état/affinité ; capacité inconnue = échec fermé.
  - Réordonnancement après panne : `replan()` replace les demandes par priorité décroissante
    (égalité sur l'identifiant) sur une capacité simulée cumulée, donc sans surréservation.
- `nimbus/f3/PlatformMetrics.*` : taux de remplissage pondéré (mêmes poids que le score) et
  fragmentation = capacité immobilisée par la disproportion des dimensions libres
  (0 = hôte équilibré ou plein, 1 = une dimension épuisée). Doubles d'affichage uniquement.
- Tests : `f3.strategies` (15) et `f3.scheduler` (19) couvrent capacité insuffisante par
  dimension, zone, affinité/anti-affinité, hôte dégradé, déterminisme, quota dur/souple/erreur,
  préemption autorisée ou non, priorité égale, victimes trop petites, réordonnancement par
  priorité, reprise avec préemption et métriques.

### F4 — Réconciliation et déploiements (terminé)

- `nimbus/f4/Reconciler.*` : comparaison pure et déterministe de l'état désiré (nombre
  d'instances, état) et des réplicas observés ; produit un écart explicite (à créer, à
  supprimer, à remplacer) et une explication française. Les réplicas en création occupent
  déjà leur place, donc un tick répété ne duplique rien ; un déploiement convergé renvoie un
  écart vide.
- `nimbus/f4/Autoscaler.*` : charge simulée entière en pourcentage, bande morte entre seuils
  bas et haut (hystérésis), refroidissement global par `Tick`, pas de montée/descente
  configurables, bornes min/max respectées, explication de chaque décision (y compris « aucune
  action » et « refroidissement en cours »).
- `nimbus/f4/DeploymentController.*` : boucle idempotente `reconcile()` sur l'horloge simulée.
  - `snapshot()` expose à la console (F12) l'état désiré et observé, la phase
    (`Converged`, `Scaling`, `Recovering`, `RollingOut`, `RollingBack`, `Stopped`, `Absent`),
    la révision courante et cible, l'avancement des vagues, les compteurs (réconciliations,
    sondes de santé, créations, suppressions, remplacements, montées en charge, rollbacks) et
    le taux de convergence.
  - Remplacement des instances perdues (`markReplicaLost`) ou en échec de santé
    (`markReplicaUnhealthy`), maintien du nombre désiré, arrêt/absence supprimant tout.
  - Mise à jour progressive par vagues avec surplus temporaire : une vague est créée, doit
    devenir `Running` et saine avant que le même nombre d'anciennes instances soit supprimé ;
    toute instance cible perdue ou en échec, ou une vague hors délai, déclenche le retour
    arrière automatique vers la révision précédente (`rollout.failed` puis
    `rollback.completed`). Un arrêt pendant la mise à jour l'annule de la même façon.
  - Tous les événements sont des `contracts::SimulationEvent` (`deployment.replica.created`,
    `.running`, `.lost`, `.unhealthy`, `.recovered`, `.deleted`, `deployment.autoscaled`,
    `deployment.rollout.started`, `.wave`, `.completed`, `deployment.rollout.failed`,
    `deployment.rollback.completed`, `deployment.converged`), avec `sequence` strictement
    croissante et `at` issu de l'horloge injectée. Aucun appel réseau, aucune lecture d'horloge
    système.
- Tests : `f4.reconciler` (14), `f4.autoscaler` (11), `f4.deployment` (18) couvrent la
  convergence depuis zéro, l'idempotence de ticks répétés, les pertes et échecs répétés,
  l'hystérésis, le refroidissement, les bornes, les vagues, le rollback sur réplica malsain ou
  perdu, l'arrêt pendant une mise à jour, les commandes invalides et les métriques de console.

### F11 — Pannes et chaos (terminé)

- `nimbus/f11/ChaosGenerator.*` : calendrier déterministe à partir d'une graine, d'un
  inventaire et d'un profil borné. Pannes d'hôte et de zone, latence et perte de liaison,
  pics de charge 70–99 % suivis d'une normalisation à 25 %, chaque panne d'hôte/zone étant
  suivie de sa réparation. Événements triés par `(at, sequence)`, séquence strictement
  croissante, aucun événement hors `[0, horizon]`.
- `ChaosSchedule` : requêtes `failuresOf`, `isHostDownAt`, `isZoneDownAt` pour éviter aux
  contrôleurs de parcourir tout le calendrier. L'aléa injecté ne sert qu'à dériver les flux
  nommés à la construction ; `generate()` est pur et appelable plusieurs fois.
- Correctif de vérification : l'événement `load.normal` portait la valeur du pic (94 %) au
  lieu d'une charge normale ; il porte désormais 25 %, et un test le vérifie.
- Application au monde simulé : `hotes` traduit le calendrier en état observé
  (`SimulatedHost`/`SimulatedFleet`), en latence/perte de liaison et en charge d'hôte.
- Tests : `f11.chaos_generator` (14) couvre rejeu identique, divergence entre graines,
  ordre/séquence, réparation systématique, bornes de latence/perte, valeurs de charge,
  inventaire vide, doublons, profil invalide, requêtes temporelles et JSON sans secret.

### Simulateur `hotes` et scènes 1 à 4 (terminé pour les scènes 1–4)

- `hotes` est une bibliothèque (`nimbus-hotes`) plus un exécutable :
  - `SimulatedHost` : vue `contracts::IHost` avec état observé pilotable, capacité libre,
    charge et zone.
  - `SimulatedFleet` : inventaire, placements, pannes d'hôte/zone, liens et implémentation
    de `f3::IHostCatalog` ; tout surbooking est refusé.
  - `TranscriptSink` : transcript d'événements renuméroté pour la console.
  - `runScene(SceneId, seed)` : exécution auto-vérifiée, utilisée par le CLI et CTest.
- Scène 1 : `ResourceStore` SQLite réel, réseaux `Cidr` disjoints, refus d'un préfixe
  invalide et d'un chevauchement, quatre machines, adresses uniques hors passerelle et
  diffusion, isolation `NotFound`, groupe de sécurité en refus par défaut avec réponse à
  état, topologie filtrée par locataire.
- Scène 2 : deux locataires, `WeightedScoreStrategy` et `Scheduler` sur une flotte simulée,
  gabarit `vm-small`/`vm-large`, anti-affinité, quotas (budget local explicite en attendant
  F10) et refus de capacité expliqués, aucune surallocation.
- Scène 3 : `ChaosGenerator` applique une panne d'hôte puis une panne de zone ; les
  machines perdues sont replacées par `Scheduler::replan` par priorité décroissante, aucune
  sur une zone morte, puis réparation complète après retour des hôtes. Les liens et les
  charges sont observés et bornés.
- Scène 4 : `DeploymentController`/`Autoscaler` sur horloge simulée, bande morte,
  montée/descente avec refroidissement, absence d'oscillation, vague v2 malsaine et
  rollback automatique vers v1, compteurs de console.
- CLI : `hotes --scene all --seed 20261209`, `--scene 1..4`, `--liste` ; code de sortie 1
  si un contrôle échoue. Transcript et décisions en français, aucune donnée secrète.
- Tests : `hotes.scenes` (9) exécute les quatre scènes, vérifie zéro échec, rejoue deux fois
  la même graine (empreinte identique) et vérifie la divergence entre graines.

## Ce qui reste

- **Scènes 5 à 10** : Chacal, escalade, facture/preuve et mémoire/concurrence appartiennent
  à Nel ; les scènes 1 à 4 sont exécutables via `hotes`, pas encore via la console/API.
- Console (F12) et API (F7) appartiennent à Nel ; `ICloudEngine` n'est pas encore branché
  sur `ResourceStore` ni sur les contrôleurs F4. `DeploymentController::snapshot()` fournit
  les valeurs à publier, mais la conversion vers `ConsoleSnapshot` reste à faire avec Nel.
- `docs/REQUIREMENTS.md` marque encore F1–F4/F11 « non implémenté » : document partagé avec
  Nel, non modifié unilatéralement ; `docs/DEMONSTRATION.md` est actualisé pour signaler que
  les scènes 1–4 sont exécutables par `hotes` et que l'intégration console reste à faire.

## Commandes de validation

```
cmake -S . -B build-debug -G Ninja -DCMAKE_BUILD_TYPE=Debug \
      -DNIMBUS_BUILD_TESTS=ON -DNIMBUS_WERROR=ON
cmake --build build-debug -j4
ctest --test-dir build-debug --output-on-failure
```

Résultat réel (09/12/2026) : compilation **sans avertissement** avec `NIMBUS_WERROR=ON`,
**19/19 tests** : `contracts`, `core`, `f1.resources`, `f1.store`, `f2.cidr`, `f2.ipam`,
`f2.pairing`, `f2.security_group`, `f3.strategies`, `f3.scheduler`, `f4.autoscaler`,
`f4.deployment`, `f4.reconciler`, `f11.chaos_generator`, `hotes.scenes`, `api`,
`integration.smoke`.

Scènes en direct :

```
.\build-debug\hotes.exe --scene all --seed 20261209
```

Résultat : 4 scènes, 0 contrôle en échec (scène 1 : 34 contrôles ; scène 2 : 27 ; scène 3 :
23 ; scène 4 : 14).

Sanitizers : **non disponibles** dans la chaîne MinGW/Qt 6.12.1 utilisée. La sonde
`g++ -fsanitize=address` et `g++ -fsanitize=undefined` échoue à l'édition de liens
(`cannot find -lasan`, `cannot find -lubsan`) ; aucune exécution ASan/UBSan n'est donc
revendiquée. Le contrôle mémoire de la scène 10 reste à faire avec un outil disponible sur
la machine de soutenance.

## Limites connues

- Les scènes 1 à 4 sont exécutées par `hotes` sur les composants réels du moteur ; elles ne
  passent pas encore par `nimbus-api` ni par la console de Nel. Aucune scène n'est déclarée
  terminée côté console.
- Le quota de la scène 2 est un budget local explicite (`LocalQuota`), pas le moteur de
  facturation F10 ; la facturation n'est pas simulée dans cette scène.
- Les dégradations de liaison sont des états observés (latence/perte bornées) ; aucun modèle
  de paquets, de retransmission ou de temps de bout en bout n'est simulé.
- Les règles de groupe de sécurité sont persistées par le schéma mais leur API CRUD
  appartient à F2 (le groupe en mémoire y vit déjà) ; aucun contrat `ISecurityGroup` n'existe.
- Aucune attache/détache de volume dans les contrats actuels : la colonne `volumes.attached_to`
  reste nulle.
- Les tests du socle et de F1 ne valident ni F4 ni les scènes S1–S10 ; seuls les contrôles
  explicites de `hotes.scenes` et des tests F4 couvrent les scènes 1–4.

## Prochaine action précise

Brancher `DeploymentController::snapshot()` et le transcript `hotes` sur `ICloudEngine` /
`ConsoleSnapshot` avec Nel, puis étendre `hotes` aux scènes 5 à 10 lorsque F5–F9 seront
disponibles. Ne pas modifier `docs/REQUIREMENTS.md` unilatéralement.

## F10 - Mesure, quotas et facturation (implementation socle)

- **Branche** : `feat/billing` (cree depuis `origin/main` `1e555e9`, PR #1 fusionnee).
- **Responsable** : EDJROSSE Steve (F10). Aucun fichier securite/console Nel modifie.

### Fichiers ajoutes/modifies
- `nimbus-core/f10-billing/` (nouveau module) :
  - `include/nimbus/f10/BillingDatabase.hpp` + `src/BillingDatabase.cpp` : connexion SQLite `billing.sqlite` thread-confinee (modele F1), WAL + FK + busy_timeout, migrations versionnees (`schema_migrations`), requetes preparees, transactions `BEGIN IMMEDIATE`/`COMMIT`.
  - `schema/001_initial.sql` + `schema/billing_schema.cpp.in` : schema `usage_events`, `quotas`, `quota_usage`, `invoices`, `invoice_lines`, index `(tenant_id, period_start, period_end)` et contrainte d'unicite `(tenant_id, resource_id, period_start, period_end)` pour deduplication des mesures.
  - `include/nimbus/f10/BillingEngine.hpp` + `src/BillingEngine.cpp` : `IMeter` + `IBillingEngine` concrets. Mesure (`recordUsage`/`events`), agregation par periode, quotas souples/durs (`checkQuota` compatible F3), politique tarifaire par paliers (`PricingPolicy`/`PriceTier`), facture (`invoice`), recalcul independant (`independentRecompute` relit les evenements bruts et reprix), digest de verification FNV-1a, persistance idempotente facture (meme digest = no-op, digest different = conflit), rendu PDF local via `QPdfWriter` (Qt Gui, aucune dependance tierce/reseau).
- `nimbus-core/f10-billing/tests/test_billing.cpp` : tests CTest F10.
- `nimbus-core/CMakeLists.txt` : ajout `add_subdirectory(f10-billing)` + lien `nimbus-f10` dans `nimbus-core`.
- `CMakeLists.txt` : ajout composant Qt `Gui` (pour `QPdfWriter`).

### Contrat / integration F3
- `BillingEngine::checkQuota(const TenantId&, const Capacity&)` respecte `contracts::IBillingEngine` : `HardLimit` si depassement CPU/RAM/stockage (ou plafond depense dur atteint), `SoftLimit` si plafond depense souple atteint, `Within` sinon. Aucun quota configure => `Within` explicite (pas de refus silencieux).
- Integration prouvee par test reel : `schedulerQuotaGateUsesRealBillingEngine` cable `nimbus::f3::Scheduler` avec `BillingEngine` reel ; une demande depassant le quota CPU est refusee avec explication contenant `quota`. Les tests F3 existants (`f3.scheduler`) restent verts.

### Monnaie / paliers / arrondi (preuve)
- Montants = `contracts::Money` (`int64_t`) ; aucune arithmetique flottante.
- Calcul : `amount_ligne = sum(trunc(q_i * prix_i / echelle_i))` par palier, troncature vers zero une seule fois par ligne/palier (division entiere C++ sur entiers signes). Somme des lignes puis taxe = `trunc(sous_total * permille / 1000)` (une fois). Overflow detecte (`__int128` intermediaire sur MinGW/GCC).
- Test `tieredPricingIsIntegerAndTruncatedOncePerLine` : CPU 3700s => 7300 ; stockage 12000 MiB-heures => 11120 ; trafic 2000 MiB => 8048 ; troncature 1/3=>0, 2/3=>0, 3/3=>1.
- Test `invoiceAndIndependentRecomputeMatch` : total facture = recompute independant = 13302 (CPU 7200s = 10800, stockage 2 MiB-heures = 2, trafic 500 MiB = 2500). Digest non vide.

### Commandes executees (09/12/2026, PowerShell, Qt/MinGW)
```powershell
$env:Path="C:\Qt\Tools\CMake_64\bin;C:\Qt\Tools\Ninja;C:\Qt\Tools\mingw1510_64\bin;C:\Qt\6.12.1\mingw_64\bin;"+$env:Path
$env:CMAKE_PREFIX_PATH="C:/Qt/6.12.1/mingw_64;C:/Qt/Tools/mingw1510_64/opt"
cmake -S . -B build-debug -G Ninja -DCMAKE_BUILD_TYPE=Debug -DNIMBUS_BUILD_TESTS=ON -DNIMBUS_WERROR=ON
cmake --build build-debug -j4
ctest --test-dir build-debug --output-on-failure
```
Resultat reel : configuration OK, compilation **sans avertissement** (`NIMBUS_WERROR=ON`), **20/20 tests PASS** (19 existants + `f10.billing`).
`f10.billing` (8 sous-tests Qt) : `recordAndQueryUsage`, `deduplicatesSamePeriod`, `rejectsInvalidUsage`, `tieredPricingIsIntegerAndTruncatedOncePerLine`, `invoiceAndIndependentRecomputeMatch`, `quotaHardAndSoft`, `renderPdfProducesFile`, `schedulerQuotaGateUsesRealBillingEngine` — tous PASS.

### Limites / non fait
- **Scene 9 (console/facture bout en bout)** : non cablee ici (console F12/API F7 = Nel). Le PDF est genere localement par `renderInvoicePdf()` et prouve par test (fichier cree, taille > 500 o). L'integration `ConsoleSnapshot`/bouton facture reste a faire avec Nel.
- **Mesure periodique "live"** : le moteur expose `recordUsage`/`events` et le calcul sur fenetre ; le branchement d'un tick periodique depuis les controleurs F4/hotes n'est pas fait (necessite point d'integration coordonne avec la boucle de reconciliation). Les evenements sont persistes et requetables par periode.
- **`IMeter::record` (void)** : avale l'erreur par contrainte d'interface ; `recordUsage()` retourne `Result<void>` pour le chemin sur.
- **Quota "reseau/max_vms"** : dimensions stockees, mais `checkQuota` applique CPU/RAM/stockage + plafonds depense (dimensions pertinentes pour le scheduler F3). Extension VM/reseaux triviale mais non validee par un appelant reel.
- **Sanitizers** : ASan/UBSan indisponibles sur la chaine MinGW/Qt 6.12.1 utilisee (link `-lasan/-lubsan` absent) — non executes, non revendiques.
- **`docs/REQUIREMENTS.md`** non modifie (document partage/Nel).
