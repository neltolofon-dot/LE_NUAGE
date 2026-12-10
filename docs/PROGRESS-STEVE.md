# Progression — EDJROSSE Steve

> Journal historique de la contribution Steve ; les limites d'intégration décrites ci-dessous ne représentent pas nécessairement la branche actuelle. Voir [FINAL-VALIDATION.md](FINAL-VALIDATION.md). Les tests Windows restent à rejouer après fusion.

## Vérification QA Windows — branche `feat/quality-assurance`

Branche créée depuis `8d670be6e129fa401748e1cf2cfb093da38b66a4`
(`feat/security-console`). Mission : portabilité Windows du projet complet,
sans modifier la sécurité, l'API ni l'interface graphique de Nel (seuls des
gardes de compilation/portabilité ont été ajoutés, à relire par Nel).

- **Environnement** : Windows 11, Qt 6.12.1 MinGW 64 bits, GCC 15.1.0, CMake
  3.30.5, Ninja 1.12.1, OpenSSL 3.4.1 fourni par Qt.
- **Compilation** : deux dossiers vierges indépendants (Ninja manuel et preset
  `windows-debug`) ; 209 cibles, **zéro avertissement** avec `NIMBUS_WERROR=ON`.
- **Tests** : `ctest` → **30/30** dans les deux dossiers (≈ 66 s), y compris
  `core.iam_persistence`, `core.audit`, `f1.store`, `api.tcp`,
  `console.preview`, `hotes.scenes`, `chacal.scenarios`, `integration.smoke`.
- **Scènes `hotes`** : `--scene all --seed 20261209` → 4 scènes, 0 échec
  (34/27/23/14 contrôles). Deux exécutions même graine : sorties identiques ;
  graine 7 : sortie différente. Entrées invalides (`--scene 99`, `--seed abc`,
  `--wat`) : code 2 et message explicite.
- **Persistance** : vrai serveur API sur SQLite réel ; bootstrap, puis deux
  redémarrages dans de nouveaux processus retrouvent le compte IAM, vérifient
  la chaîne d'audit et recréent `api.sqlite`. Acteur inconnu, clé d'audit
  réutilisée et variables absentes refusés (code 2).
- **Correctifs de portabilité** :
  - `nimbus-api/src/main.cpp` : contrôles de propriété/mode POSIX isolés dans
    une branche `Q_OS_WIN` (fichier régulier, non lien, taille bornée), chemin
    Linux inchangé ; `getuid` n'existe pas sous MinGW.
  - `nimbus-console/src/main.cpp` : lecture des identifiants via `QFile` sous
    Windows (`open`/`O_CLOEXEC`/`geteuid` absents), validation JSON inchangée.
  - `nimbus-console/src/ResourceModel.cpp` : `invalidateFilter()` déprécié par
    Qt 6.12 et bloquant en `-Werror` ; bascule conditionnelle vers
    `beginFilterChange`/`endFilterChange` (Qt ≥ 6.9).
  - `CMakePresets.json` : ajout du preset `windows-debug` (Ninja, `g++`), car
    `Unix Makefiles` ne trouve pas `CMAKE_MAKE_PROGRAM` sous Windows.
  - `scripts/run-preview.py` : profil `%LOCALAPPDATA%`, chemins `.exe` à la
    racine du build, vérification de profil sans `uid`/mode POSIX, configuration
    Ninja/MinGW sur un dossier neuf.
  - `scripts/build-windows.ps1` : build/test/scènes en une commande.
  - `docs/INSTALL-WINDOWS.md` : guide reproductible et matrice des différences.
- **Limites** : la console interactive (clics, rendu) n'a pas été validée
  visuellement ; ASan/UBSan/TSan restent indisponibles sous MinGW et ne sont
  donc pas revendiqués ; sous Windows, l'ACL NTFS n'est pas vérifiée par Qt
  (le dossier d'état privé reste la frontière de confiance, voir le guide).
- **Prochaine action** : revue par Nel des gardes de portabilité dans ses
  fichiers, puis validation visuelle de l'aperçu console dans une session
  graphique.

## Documentation de soutenance — `docs/soutenance/`

Dossier technique préparé sur `feat/quality-assurance`, à partir du code
réellement présent (aucune scène 5–10, aucun raccordement `ICloudEngine`).

- **Fichiers** : `README.md`, `01-classes-moteur.md`, `02-sequences.md`,
  `03-schema-sqlite.md`, `04-algorithmes.md`, `05-demo-scenes.md`,
  `06-questions-jury.md`, `07-tests-limitations.md`, `08-contribution.md`.
- **Contenu** : diagrammes de classes et de séquence (Mermaid), schéma SQLite
  avec dictionnaire, explication F1/F2/F3/F4/F11, guide des scènes 1–4,
  questions/réponses jury, rapport de tests et limites, contribution détaillée.
- **Preuves rejouées** : `ctest --test-dir build-windows-debug` → 30/30
  (48,09 s) ; `hotes --scene all --seed 20261209` → 34/27/23/14 = 98 contrôles,
  0 échec, code 0 ; `--scene 5` et `--seed abc` → code 2.
- **Limites rappelées dans le dossier** : scènes 5–10 absentes, moteur non
  raccordé à l'API/console, F4/F11 non persistés par les scènes, sanitizers
  indisponibles sous MinGW, ACL NTFS non vérifiable, console non validée
  visuellement.
- **Prochaine action** : relecture Nel des gardes de portabilité, puis
  raccordement du moteur à `ICloudEngine` et validation des scènes restantes.

## État courant

- **Branche** : `feat/quality-assurance` (issue de `feat/security-console`) ;
  `feat/cloud-engine` reste la branche de développement du moteur.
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
`ConsoleSnapshot` avec Nel, puis étendre `hotes` aux scènes 5 à 10 lorsque F5-F9 seront
disponibles. Ne pas modifier `docs/REQUIREMENTS.md` unilatéralement.

## Revue F10 — comparaison avec Nel (2026-12-10)

- **Objet** : comparer `feat/billing` (`5400c99`) à l'implémentation F10 de Nel au commit
  demandé `8d670be`, puis constater l'état courant de sa branche, réécrite pendant la
  revue.
- **Livrable** : `docs/BILLING-REVIEW-STEVE.md` (révision 3 ; §1 à §6 portent sur
  `8d670be`, §12 sur l'état courant `ed98359`/`bb2edc7`).
- **Fichiers** : ajout de ce document et de cette note. Aucune branche fusionnée, aucun
  code F10 réécrit, aucun fichier de Nel modifié.
- **Méthode** : `git fetch --all --prune`, lecture intégrale des deux modules,
  compilation des deux versions (`feat/billing` et `8d670be`) et exécution des tests
  ciblés (Qt 6.12.1/MinGW 15.1.0, CMake 3.30.5, OpenSSL 3.4.1), complétées par des
  sondes jetables non versionnées. L'état courant de Nel est analysé statiquement
  (diff `8d670be..ed98359`, points d'appel API), non recompilé.
- **Résultats** : `test_billing` (Steve) 8/8 (412 ms) ; `test-core-billing` (Nel
  `8d670be`) 5/5 (354 ms) ; `BillingEngine.cpp` et `Metering.cpp` compilent sans
  avertissement en `-Wall -Wextra`. `-Werror` non activé, ASan/UBSan/TSan non
  exécutés.
- **Constats à `8d670be`** : Nel — quota non cumulatif, plafonds monétaires fondés sur
  `storageMiB*2`, factures jamais persistées, `LIMIT 10000` silencieux, aucune
  déduplication ; Steve — invariant `amount = quantity × unitPrice` violé (sonde :
  7300 contre 7400), recalcul « indépendant » tautologique, `quota_usage` jamais
  alimenté hors tests, pas de réservation atomique F3.
- **Constat sur l'état courant** : Nel a corrigé ces points (quotas projetés et
  raccordés dans `RealCloudEngine`, dépense réelle, `usage_keys`, refus au-delà de
  10 000, périodes à cheval refusées, arithmétique contrôlée, lignes par palier,
  recalcul par formule fermée). Restent : pas de registre de migration, factures
  archivées nulle part (désormais documenté), `database/schema/billing_001.sql` non
  utilisé et divergent.
- **Recommandation** : conserver l'implémentation F10 courante de Nel comme base
  unique ; **ne pas fusionner `feat/billing`** ; n'en porter que les garanties utiles
  (migrations versionnées, archivage de facture si le produit le demande, tests
  d'intégration `Scheduler`/digest). Décision et intégration appartiennent à Nel ;
  message en §10 du document.
- **Prochaine action** : transmettre le document à Nel, obtenir son arbitrage
  (archivage des factures oui/non, registre de migration), puis fournir les patches
  et tests correspondants sans toucher à ses fichiers.
