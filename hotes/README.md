# hotes — simulateur d'infrastructure et scènes 1 à 4

`hotes` est le côté **monde simulé** de Nimbus : une flotte d'hôtes avec zones,
capacité, état observé, placements et liaisons dégradées. Il exécute les quatre
premières scènes de `docs/DEMONSTRATION.md` sur les vrais composants du moteur
(F1 SQLite, F2 CIDR/IPAM/groupes, F3 ordonnanceur, F4 contrôleurs), sans réseau,
sans horloge système et sans entropie non reproductible.

## Compilation et exécution

```powershell
cmake -S . -B build-debug -G Ninja -DCMAKE_BUILD_TYPE=Debug -DNIMBUS_BUILD_TESTS=ON
cmake --build build-debug -j4
.\build-debug\hotes.exe --scene all --seed 20261209
```

Options : `--scene 1|2|3|4|all`, `--seed N`, `--liste`, `--help`.
Le code de sortie vaut 1 si un contrôle échoue.

## Scènes

| Scène | Ce qui est réellement exécuté | Preuves |
|---|---|---|
| 1 — Ouverture de la région | `ResourceStore` SQLite, `Cidr`, allocation d'adresses, `SecurityGroup` | CIDR invalide et chevauchement refusés, réseaux disjoints, adresses uniques hors passerelle/diffusion, isolation `NotFound`, règles et réponse à état |
| 2 — Premiers clients | `WeightedScoreStrategy`, `Scheduler`, catalogue simulé, quota local explicite | placement expliqué, gabarit et anti-affinité respectés, aucun surbooking, quota dur et capacité refusés avec motif |
| 3 — La panne | `ChaosGenerator` + `SimulatedFleet` + `Scheduler::replan` | panne d'hôte puis de zone, désiré conservé, aucun placement sur zone morte, réparation par priorité décroissante, latence/perte bornées, charge variable, réparation complète |
| 4 — Le pic de charge | `DeploymentController` + `Autoscaler` + rollback F4 | bande morte, montée/descente avec refroidissement, aucune oscillation, vague v2 malsaine, rollback automatique vers v1, compteurs console |

Chaque exécution produit un transcript d'événements `SimulationEvent` (séquences
strictement croissantes) et une liste de contrôles. La graine et les identifiants
sont injectés : deux exécutions identiques ont la même empreinte, deux graines
différentes divergent sur les scènes de chaos.

## Composants

- `SimulatedHost` : vue `contracts::IHost` avec état observé pilotable, capacité
  libre, charge et appartenance à une zone.
- `SimulatedFleet` : inventaire, placements, pannes d'hôte/zone, liens, et
  implémentation de `f3::IHostCatalog`. Refuse tout surbooking.
- `TranscriptSink` : journal d'événements renuméroté pour la console.
- `runScene(SceneId, seed)` : exécution auto-vérifiée, utilisée par le CLI et
  par `tests/test_scenes.cpp`.

## Tests

```powershell
.\build-debug\test-scenes.exe
```

`hotes.scenes` (9 tests) exécute les quatre scènes avec leur graine de
démonstration, vérifie qu'aucun contrôle n'échoue, rejoue deux fois la même
graine et vérifie la divergence entre graines.

## Limites assumées

- Les scènes 5 à 10 et l'intégration console/API restent à faire (Nel).
- Le quota de la scène 2 est un **budget local explicite**, pas le moteur de
  facturation F10 de Nel ; il est nommé et testé comme tel.
- Aucun effet de paquet n'est simulé pour les liaisons : latence et perte sont
  des états observés reproductibles.
- La base SQLite de la scène 1 est temporaire et détruite en fin d'exécution.
