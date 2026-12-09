# Progression — EDJROSSE Steve

## État courant

- **Branche** : `feat/cloud-engine`, créée depuis le socle (`main`).
- **Responsabilités** : F1, F2, F3, F4, F11 et simulateur `hotes`.
- **Dernière validation** : build Ninja Debug + `ctest` → **14/14 tests passent**.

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

CIDR maison (analyse, appartenance, chevauchement, découpage), IPAM sans collision,
groupes de sécurité à états, appairage de réseaux sans chevauchement. Ajout
`Ipam::reserve()` pour recharger une allocation déjà persistée.

### F3 — Ordonnanceur (terminé)

Deux stratégies interchangeables (FirstFit, WeightedScore), explication du placement et
motifs de refus par hôte.

### F11 — Pannes et chaos (terminé)

Générateur déterministe d'événements (pannes d'hôte/zone, latence, perte) reproductible par
graine, chaque panne suivie d'une réparation.

## Ce qui reste

- **F4 — Réconciliation** : contrôleurs d'écart, déploiements maintenus en vie,
  autoscaling avec hystérésis/refroidissement, mise à jour progressive avec retour arrière.
  Non implémenté ; `f4-controllers/` ne contient qu'un README.
- **Simulateur `hotes`** : `hotes/src/main.cpp` est encore un placeholder.
- Console (F12) et API (F7) appartiennent à Nel ; `ICloudEngine` n'est pas encore branché
  sur `ResourceStore`.

## Commandes de validation

```
cmake -S . -B build-debug -G Ninja -DCMAKE_BUILD_TYPE=Debug -DNIMBUS_BUILD_TESTS=ON
cmake --build build-debug -j4
ctest --test-dir build-debug --output-on-failure
```

Résultat : compilation sans avertissement, 14/14 tests (`contracts`, `core`, `f1.resources`,
`f1.store`, `f2.*`, `f3.strategies`, `f11.chaos_generator`, `api`, `integration.smoke`).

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
