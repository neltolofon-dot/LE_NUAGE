# Rapport des tests et limitations réelles

> **État historique — contribution Steve.** Les résultats et limites de ce document décrivent la branche Windows avant intégration. Pour l'état courant de Nimbus (sept parcours intégrés, validation et blocage S10), consulter la [validation finale](../FINAL-VALIDATION.md) et [la démonstration intégrée](../DEMONSTRATION.md). Les tests Windows de cette version fusionnée restent à rejouer.

## 1. Environnement de validation

| Composant | Version constatée |
|---|---|
| Système | Windows 11 Professionnel (build 26300) |
| Compilateur | MinGW-w64 GCC 15.1.0 |
| CMake | 3.30.5 |
| Générateur | Ninja 1.12.1 |
| Qt | 6.12.1, kit `mingw_64` |
| OpenSSL | 3.4.1 fourni par Qt |
| Python (aperçu) | 3.14 |

Commande de build utilisée (preset ajouté par la passe QA) :

```powershell
cmake --preset windows-debug
cmake --build --preset windows-debug -j 8
ctest --preset windows-debug
```

Le preset force Ninja et `g++`, car le preset Linux `debug` utilise
`Unix Makefiles`, indisponible ici. La compilation se fait avec
`-Wall -Wextra -Werror` (`NIMBUS_WERROR=ON`) : **aucun avertissement**.

Deux dossiers vierges indépendants ont été utilisés lors de la passe QA
(Ninja manuel et preset `windows-debug`), avec le même résultat.

## 2. Résultat `ctest`

```text
100% tests passed, 0 tests failed out of 30
Total Test time (real) = 48.09 sec
```

Les 30 tests :

| Domaine | Tests |
|---|---|
| Contrats | `contracts.ids`, `contracts.clock`, `contracts.result` |
| Cœur sécurité (Nel) | `core.unit`, `core.iam_policy`, `core.iam_persistence`, `core.iam_sessions`, `core.audit`, `core.secrets`, `core.privileges`, `core.billing` |
| F1 | `f1.resources`, `f1.store` |
| F2 | `f2.cidr`, `f2.ipam`, `f2.pairing`, `f2.security_group` |
| F3 | `f3.scheduler`, `f3.strategies` |
| F4 | `f4.autoscaler`, `f4.deployment`, `f4.reconciler` |
| F11 | `f11.chaos_generator` |
| API (Nel) | `api.unit`, `api.protocol`, `api.tcp` |
| Console (Nel) | `console.preview` |
| Simulation | `hotes.scenes`, `chacal.scenarios` |
| Intégration | `integration.smoke` |

Ce total inclut des tests de Nel. Le présent rapport ne les revendique pas comme
contribution propre ; ils sont exécutés pour vérifier que la portabilité Windows
ne les casse pas.

## 3. Scènes `hotes`

Commande :

```powershell
.\build-windows-debug\hotes.exe --scene all --seed 20261209
```

Résultat observé (rejoué sur cette branche) :

```text
Scène 1 — L'ouverture de la région : 34/34 contrôles, 0 échec
Scène 2 — Les premiers clients     : 27/27 contrôles, 0 échec
Scène 3 — La panne                 : 23/23 contrôles, 0 échec
Scène 4 — Le pic de charge         : 14/14 contrôles, 0 échec
Total : 98 contrôles, 0 échec — code de sortie 0
```

Le test `hotes.scenes` exécute les mêmes scènes et vérifie les empreintes.

## 4. Déterminisme

- Même graine (`20261209`) : deux exécutions produisent un transcript identique
  ligne à ligne.
- Graine `7` : transcript différent.
- F11 : même graine + même inventaire + même profil ⇒ même calendrier ;
  `generate()` est `const` et n'avance pas le RNG injecté.
- Aucune scène ne lit l'horloge système ni `/dev/urandom` : `ManualSimClock` et
  `SeededIdGenerator` sont injectés.

## 5. Entrées invalides

| Commande | Résultat |
|---|---|
| `hotes --scene 5` | code 2, « scène inconnue: 5 » |
| `hotes --seed abc` | code 2, « graine invalide: abc » |
| `hotes --wat` | code 2, « argument inconnu: --wat » |
| `hotes --scene` | code 2, « valeur manquante pour --scene » |
| `hotes --help` | code 0, aide affichée |

Aucun repli silencieux sur une valeur par défaut.

## 6. Persistance et refus de l'API (vérification manuelle)

Une vérification manuelle a été menée avec le **vrai serveur API** et de vraies
bases SQLite, dans un dossier d'état temporaire :

1. bootstrap local (`NIMBUS_BOOTSTRAP=1`) : création du compte et des bases ;
2. arrêt, puis redémarrage dans un **nouveau processus** sans bootstrap :
   le compte IAM est retrouvé, l'API écoute ;
3. second redémarrage : `audit.sqlite` et sa chaîne HMAC sont revérifiés,
   `api.sqlite` est présent, l'API écoute encore.

Contrôles négatifs : acteur inconnu → code 2 ; clé d'audit identique au secret du
compte → code 2 ; variables `NIMBUS_*` absentes → code 2. Aucune clé n'est
affichée.

Cette vérification est **manuelle** : le harnais n'est pas versionné dans le
dépôt, et elle porte sur l'API de Nel, pas sur le moteur F1–F4/F11. Elle ne doit
pas être présentée comme un test automatique de la suite.

## 7. Portabilité Windows

Corrections vérifiées par compilation et tests :

- `nimbus-api/src/main.cpp` : `getuid` absent sous MinGW → contrôles POSIX isolés
  derrière `Q_OS_WIN`, branche Windows « fichier régulier, non lien, taille
  bornée ». Chemin Linux inchangé.
- `nimbus-console/src/main.cpp` : `open`/`O_CLOEXEC`/`geteuid` absents → lecture
  `QFile` sous Windows, validation JSON inchangée.
- `nimbus-console/src/ResourceModel.cpp` : `invalidateFilter()` déprécié par
  Qt 6.12 et bloquant en `-Werror` → `beginFilterChange`/`endFilterChange` pour
  Qt ≥ 6.9, repli conservé.
- `CMakePresets.json` : preset `windows-debug`.
- `scripts/run-preview.py` : `%LOCALAPPDATA%`, chemins `.exe` à la racine du
  build, contrôle de profil sans `uid` POSIX.
- `scripts/build-windows.ps1` : build/test/scènes en une commande.
- `docs/INSTALL-WINDOWS.md` : guide reproductible.

Ces modifications touchent des fichiers de Nel (API/console) : elles sont
limitées à des gardes de compilation/portabilité et **doivent être relues par
Nel**. Aucune logique métier ni aucun contrôle Linux n'a été supprimé.

## 8. Ce qui n'est pas validé

| Sujet | État réel |
|---|---|
| Scènes 5 à 10 | non implémentées, non exécutées |
| Raccordement `ICloudEngine` ↔ API/console/Chacal | non réalisé ; doubles de test |
| Validation visuelle interactive de la console | non réalisée ; seul un démarrage hors écran est testé |
| Persistance F4 (`deployments`, `placements` via le contrôleur) | non branchée ; méthodes testées séparément |
| Persistance F11 (`chaos_events`) | non branchée aux scènes ; `appendEvent` testée séparément |
| ASan/UBSan/TSan sous Windows | indisponibles avec MinGW/Qt 6.12.1 |
| ACL NTFS / mode 0600 sous Windows | non vérifiables via Qt ; dossier privé = frontière de confiance |
| Charge et performance | aucun benchmark, aucun test à grande échelle |
| Facturation réelle F10 dans les scènes | `LocalQuota` local uniquement |
| Sécurité F5–F10, API, console, Chacal | propriété de Nel ; hors contribution, seulement testés |

## 9. Reproductibilité

```powershell
# tests complets
ctest --preset windows-debug --output-on-failure

# scènes et déterminisme
.\build-windows-debug\hotes.exe --scene all --seed 20261209
.\build-windows-debug\hotes.exe --scene all --seed 20261209 > run2.txt
```

Sous Linux, utiliser le preset `debug` et `build-debug/hotes/hotes`. Les
dépendances, le `PATH` et le dépannage sont détaillés dans
`docs/INSTALL-WINDOWS.md`.
