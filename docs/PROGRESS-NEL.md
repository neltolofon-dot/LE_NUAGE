# Progression — TOLOFON Nelkaël

## État courant

- **Branche** : `main` (socle en cours, publication en attente du token GitHub).
  Une fois le socle publié, travailler dans `feat/security-console`.
- **Dernier commit** : aucun commit tant que le socle n'est pas finalisé (voir `git log -1`).
- **Responsabilités** : F5, F6, F7, F8, F9, F10, F12, Chacal, architecture, documentation, intégration.

## Tâches terminées (socle, Phase A)

| Tâche | État |
|---|---|
| Lecture intégrale du PDF source de vérité | fait (extraction `nimbus_pdf_text.txt` hors dépôt) |
| Inspection environnement (Parrot, g++ 14.2, Qt 6.8.2, OpenSSL) | fait |
| Installation locale des dépendances SANS sudo (cmake 4.5.1 en venv, en-têtes Qt6 extraits) | fait |
| Clonage du dépôt distant (initialement vide) | fait |
| Contrats communs C++17 (IDs forts, états, capacités, quotas, placement, événements, AuthContext, Result/erreurs, ICloudEngine, snapshots, facturation, audit, horloge/RNG injectables, test doubles) | fait |
| Architecture modulaire + CMake par module + presets Debug/Release/asan/tsan | fait |
| Schéma SQLite initial + scripts + scénarios 1–7 (spécifications) | fait |
| Premiers tests (contrats, core, api, intégration) | fait — 6/6 réussis |

## Fichiers concernés

`contracts/**`, `nimbus-core/CMakeLists.txt`, `nimbus-api/CMakeLists.txt`,
`nimbus-console/**`, `hotes/CMakeLists.txt`, `chacal/CMakeLists.txt`,
`tests/**`, `database/schema/001_initial.sql`, `scripts/**`,
`scenarios/**`, `CMakeLists.txt`, `CMakePresets.json`, `.gitignore`.

## Tests réellement exécutés

```
export PATH=/tmp/opencode/nimbus-venv/bin:$PATH
export CMAKE_PREFIX_PATH=/tmp/opencode/nimbus-deps/usr/lib/x86_64-linux-gnu/cmake
cmake -S . -B build-debug -DCMAKE_BUILD_TYPE=Debug
cmake --build build-debug -j4
QT_QPA_PLATFORM=offscreen ctest --test-dir build-debug --output-on-failure
```

Résultat : compilation sans avertissement avec `-Wall -Wextra`, **6 tests réussis / 6**
(contracts.ids, contracts.clock, contracts.result, core.unit, api.unit, integration.smoke).

## Problèmes connus

- Push `main` bloqué : aucun credential GitHub configuré (`gh auth status` non connecté,
  `git ls-remote` réussit car le dépôt est public mais vide). **Action externe requise** :
  fournir un token ou exécuter `gh auth login`.
- Aucune fonctionnalité métier F1–F12 n'est implémentée : les exécutables `hotes`, `chacal`
  et `nimbus-api-server` affichent uniquement un message de placeholder.
- `FakeCloudEngine` est un **double de test** : il ne prouve pas que le moteur réel fonctionne.

## Prochaine action précise

1. Obtenir l'authentification GitHub, pousser le socle sur `main`, relever le SHA exact.
2. Créer `feat/security-console` depuis ce SHA.
3. Phase B, lot 1 : implémenter le moteur IAM + politiques JSON (F5) avec tests réels
   (refus explicite > autorisation explicite > refus implicite, jokers, conditions, plafonds),
   puis commit et push sur `feat/security-console`.
