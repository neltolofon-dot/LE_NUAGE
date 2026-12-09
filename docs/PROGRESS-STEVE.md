# Progression — EDJROSSE Steve

## État courant

- **Branche** : `feat/cloud-engine`, créée depuis le socle (`main`).
- **Responsabilités** : F1, F2, F3, F4, F11 et simulateur `hotes`.
- **Dernière validation** : build Ninja Debug + `ctest` → **18/18 tests passent**.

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

Générateur déterministe d'événements (pannes d'hôte/zone, latence, perte) reproductible par
graine, chaque panne suivie d'une réparation.

## Ce qui reste

- **Simulateur `hotes`** : `hotes/src/main.cpp` est encore un placeholder.
- Console (F12) et API (F7) appartiennent à Nel ; `ICloudEngine` n'est pas encore branché
  sur `ResourceStore` ni sur les contrôleurs F4. `DeploymentController::snapshot()` fournit
  les valeurs à publier, mais la conversion vers `ConsoleSnapshot` reste à faire avec Nel.

## Commandes de validation

```
cmake -S . -B build-debug -G Ninja -DCMAKE_BUILD_TYPE=Debug -DNIMBUS_BUILD_TESTS=ON
cmake --build build-debug -j4
ctest --test-dir build-debug --output-on-failure
```

Résultat : compilation sans avertissement, 18/18 tests (`contracts`, `core`, `f1.resources`,
`f1.store`, `f2.cidr`, `f2.ipam`, `f2.pairing`, `f2.security_group`, `f3.strategies`,
`f3.scheduler`, `f4.autoscaler`, `f4.deployment`, `f4.reconciler`, `f11.chaos_generator`,
`api`, `integration.smoke`).

## Limites connues

- Les règles de groupe de sécurité sont persistées par le schéma mais leur API CRUD
  appartient à F2 (le groupe en mémoire y vit déjà) ; aucun contrat `ISecurityGroup` n'existe.
- Aucune attache/détache de volume dans les contrats actuels : la colonne `volumes.attached_to`
  reste nulle.
- Les tests du socle et de F1 ne valident ni F4 ni les scènes S1–S10.

## Prochaine action précise

Implémenter F4 (contrôleurs de réconciliation sur `ResourceStore::instances` /
`DeploymentRecord`), puis remplacer le placeholder `hotes` par le simulateur branché sur le
moteur réel.
