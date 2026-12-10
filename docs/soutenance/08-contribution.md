# Contribution précise

> **État historique — contribution Steve.** Les résultats et limites de ce document décrivent la branche Windows avant intégration. Pour l'état courant de Nimbus (sept parcours intégrés, validation et blocage S10), consulter la [validation finale](../FINAL-VALIDATION.md) et [la démonstration intégrée](../DEMONSTRATION.md). Les tests Windows de cette version fusionnée restent à rejouer.

**Auteur du moteur F1–F4/F11 et de `hotes` : EDJROSSE Steve.**
Les contrats, l'IAM, l'audit, les secrets, la facturation, l'API, la console et
`chacal` appartiennent à TOLOFON Nelkaël. La présente section distingue
strictement les deux périmètres.

## 1. Périmètre livré

| Module | Fichiers principaux | Ce qui est réellement implémenté |
|---|---|---|
| F1 — ressources | `nimbus-core/f1-resources/include/nimbus/f1/*`, `src/*`, `schema/001_initial.sql` | modèle polymorphe, `ResourceStore`, `EngineDatabase`, migrations, création idempotente, isolation locataire, placements, adresses, déploiements persistés, journal de chaos |
| F2 — réseaux | `nimbus-core/f2-networks/include/nimbus/f2/*`, `src/*` | `IPv4Address`, `Cidr`, `Ipam`, `SecurityGroup`, `NetworkPairing` |
| F3 — ordonnancement | `nimbus-core/f3-scheduler/include/nimbus/f3/*`, `src/*` | contraintes partagées, `FirstFitStrategy`, `WeightedScoreStrategy`, `Scheduler` (quota, préemption, reprise), métriques |
| F4 — contrôleurs | `nimbus-core/f4-controllers/include/nimbus/f4/*`, `src/*` | `compareDeployment`, `Autoscaler`, `DeploymentController` (phases, rollout, rollback, snapshots) |
| F11 — chaos | `nimbus-core/f11-chaos/include/nimbus/f11/*`, `src/*` | `ChaosProfile`, `ChaosInventory`, `ChaosGenerator`, `ChaosSchedule` |
| Simulation | `hotes/include/nimbus/hotes/*`, `src/*` | `SimulatedHost`, `SimulatedFleet`, `TranscriptSink`, scènes 1 à 4 auto-vérifiées, CLI |
| Tests | `nimbus-core/*/tests/*`, `hotes/tests/*` | 13 tests dédiés aux modules ci-dessus (voir liste ci-dessous) |
| Intégration build | `CMakeLists.txt`, `nimbus-core/CMakeLists.txt`, sous-CMakeLists | cibles bibliothèques, exécutables, CTest |

Tests directement liés à cette contribution :

```text
f1.resources, f1.store
f2.cidr, f2.ipam, f2.pairing, f2.security_group
f3.scheduler, f3.strategies
f4.autoscaler, f4.deployment, f4.reconciler
f11.chaos_generator
hotes.scenes
```

## 2. Décisions techniques assumées

1. **Contrats d'abord.** Aucun composant du moteur n'inclut Qt Widgets ni ne
   connaît l'API. `f1` utilise QtSql, `f2`/`f3`/`f4`/`f11` restent du C++ pur.
2. **Temps et identifiants injectés.** `ISimClock` et `IIdGenerator` sont des
   dépendances explicites ; les scènes utilisent `ManualSimClock` et
   `SeededIdGenerator`, ce qui rend le rejeu possible.
3. **Désiré distinct de l'observé.** `ResourceSpec`/`ResourceStatus` et
   `DesiredDeployment`/`Replica` ne sont jamais confondus. La réconciliation est
   une comparaison, pas une écriture directe.
4. **Refus par défaut, refus explicite prioritaire.** Groupes de sécurité,
   quota, préemption et appairage refusent explicitement avec un motif.
5. **Isolation avant recherche.** Le `tenant_id` filtre la requête SQL avant
   l'identifiant ; un étranger est indiscernable d'un absent.
6. **Idempotence.** `reconcile` ne change rien si rien n'a changé ; `create`
   rejoue une même clé sans doublon ; `reconcile()` de F4 ne publie que sur
   transition.
7. **Entiers uniquement.** Capacités et argent sont des `int64` ; les flottants
   ne servent qu'aux scores d'affichage et aux ratios de métriques.
8. **Simulation stricte.** Aucune commande système, aucun socket, aucun appel
   tiers pour les ressources cloud ; `hotes` simule le monde physique.

## 3. Ce que la contribution ne fait pas

- Elle ne modifie pas les contrats sans accord : `contracts/` reste la propriété
  de Nel.
- Elle n'implémente pas l'adaptateur `ICloudEngine` reliant le moteur à l'API,
  à la console ou à `chacal`.
- Elle ne livre pas les scènes 5 à 10.
- Elle ne revendique pas la facturation F10 : la scène 2 utilise `LocalQuota`,
  un stand-in local explicitement documenté.
- Elle ne prétend pas que les tests de Nel (IAM, audit, secrets, privilèges,
  facturation, API, console, Chacal) prouvent le moteur F1–F4/F11.

## 4. Passe qualité Windows (`feat/quality-assurance`)

Branche créée depuis `8d670be6e129fa401748e1cf2cfb093da38b66a4`
(`feat/security-console`), commit de livraison `ab9b0f7`. Objectif : vérifier la
portabilité complète sous Windows sans modifier la sécurité, l'API ni l'interface
de Nel.

### Corrections de portabilité

| Fichier | Problème | Correctif |
|---|---|---|
| `nimbus-api/src/main.cpp` | `getuid` absent sous MinGW | branche `Q_OS_WIN` : fichier régulier, non lien, taille bornée ; chemin Linux inchangé |
| `nimbus-console/src/main.cpp` | `open`, `O_CLOEXEC`, `geteuid`, mode 0600 absents | lecture `QFile` sous Windows, validation JSON inchangée |
| `nimbus-console/src/ResourceModel.cpp` | `invalidateFilter()` déprécié Qt 6.12, bloquant en `-Werror` | `beginFilterChange`/`endFilterChange` pour Qt ≥ 6.9, repli conservé |
| `CMakePresets.json` | preset `debug` en `Unix Makefiles` | preset `windows-debug` (Ninja + `g++`) |
| `scripts/run-preview.py` | chemins et contrôles POSIX | `%LOCALAPPDATA%`, `.exe` à la racine, contrôle sans `uid` |
| `scripts/build-windows.ps1` | absent | build/test/scènes en une commande |
| `.gitignore` | bytecode Python | `__pycache__/`, `*.pyc` |

### Vérifications exécutées

- Deux dossiers de build vierges indépendants, 209 cibles, **zéro
  avertissement** avec `-Wall -Wextra -Werror`.
- `ctest` : **30/30** dans les deux dossiers.
- `hotes --scene all --seed 20261209` : **98 contrôles, 0 échec**, code 0.
- Déterminisme : même graine identique, graine 7 différente.
- Entrées invalides : code 2 avec message explicite.
- Persistance API : bootstrap + deux redémarrages dans de nouveaux processus
  (vérification manuelle, harnais non versionné).
- Console : `--help` = 0, identifiants invalides = 2, profil valide démarre en
  plateforme `offscreen`.

### Limites de cette passe

- ASan/UBSan/TSan ne sont pas disponibles avec MinGW/Qt 6.12.1 ; aucun résultat
  de sanitizer n'est revendiqué sous Windows.
- Qt n'expose pas l'ACL NTFS : le mode 0600/uid POSIX ne peut pas être vérifié.
  Le dossier d'état privé reste la frontière de confiance ; la limite est
  documentée dans `docs/INSTALL-WINDOWS.md`.
- Les fichiers API/console modifiés appartiennent à Nel et doivent être relus
  par lui.
- La console interactive n'a pas été validée visuellement.

## 5. Traçabilité

- Journal de progression : `docs/PROGRESS-STEVE.md`.
- Guide Windows : `docs/INSTALL-WINDOWS.md`.
- Cahier des charges : `docs/SOURCE/README.md` (autorité).
- Contrats : `docs/CONTRACTS.md`, `contracts/include/nimbus/contracts/*`.
- Schéma : `nimbus-core/f1-resources/schema/001_initial.sql`.
- Preuves : transcript `hotes`, `ctest`, scènes auto-vérifiées.
