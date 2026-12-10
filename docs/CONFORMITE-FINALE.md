# Document de Conformité Finale — Nimbus

> **Livraison finale (PR #3)** : le freeze ci-dessous (`b8a3a04`) a été
> fusionné dans `main` par la PR #3 (merge `62b091c`). Les mentions
> « aucune fusion vers `main` » ci-dessous datent du freeze et sont
> conservées comme historique; S10 reste non validé.

**Reprise du 10 décembre 2026 depuis `9404389`**, sur `feat/security-console`.
La PR #2 de Steve est fusionnée dans `feat/security-console` (`46247b0`) ; aucune fusion vers `main` (`1e555e9` distant) dans ce lot. Le cahier source a été relu intégralement :
extraction fraîche du PDF comparée au texte local par `cmp` (sortie 0). Le PDF n'est pas
redistribué.

Code du freeze : `b8a3a04ff27299ff5580312af51f4bcc7aca9b6f` (sur le merge PR #2 `46247b0` et les documents `2a59f24`). Historique : `8cc1b3b`, `566393f`, nettoyage OpenSSL `233ed35`.

## Statut global

Cette livraison est un **état audité avec blocages**, pas une release certifiée.
Elle ne revendique pas une conformité universitaire intégrale. Les réserves
explicites ci-dessous doivent être annoncées lors de la soutenance.

## Matrice de réalisation F1–F12

| ID | Réalisation | Statut | Réserve |
|---|---|---|---|
| **F1** | Ressources polymorphes, SQLite préparé, historique, désiré/observé | ✅ 44/44 Debug, 44/44 ASan | Reprise monde entier distincte de la reprise journalisée des contrôleurs. |
| **F2** | CIDR maison, IPAM, groupes stateful, appairage consenti | ✅ 44/44 Debug | Pas de CRUD d'appairage complet dans l'API/console ; connexions stateful volatiles après redémarrage. |
| **F3** | Deux stratégies, exclusions, quotas, priorités, préemption | ✅ 44/44 Debug | La préemption est autorisée explicitement ; aucune capacité inventée. |
| **F4** | Réconciliation, hystérésis/refroidissement, vagues, rollback | ✅ 44/44 Debug | Journal des contrôleurs récents uniquement ; effets incertains jamais rejoués automatiquement. |
| **F5** | IAM persistant, Deny prioritaire, conditions, bornes, rôles temporaires | ✅ 44/44 Debug | HMAC n'est pas MFA ; simulations hypothétiques à interpréter avec leurs hypothèses. |
| **F6** | Graphe de privilèges, trois familles de chemins, corrections | ✅ 44/44 Debug | Traversée hypothétique des étapes, pas d'exploitation opérationnelle ni élévation effective. |
| **F7** | TCP loopback, HMAC canonique, bornes, nonces, débit, idempotence | ✅ 44/44 Debug | Pas de TLS ; débit en mémoire ; résultat connu/audit différé distinct d'effet incertain. |
| **F8** | Coffre AES-256-GCM, enveloppe par locataire, versions/rotation | ✅ 44/44 Debug | Clés externes à conserver ; pas d'effacement de version. |
| **F9** | Chaîne HMAC et tête authentifiée, anomalies, CSV protégé | ✅ 44/44 Debug | Clé externe nécessaire ; l'historique ne prouve pas sa propre fraîcheur après restauration. |
| **F10** | Mesures persistantes, quotas cumulés, paliers entiers **par gabarit**, recalcul séparé | ✅ 44/44 Debug + ASan | Ventilation par gabarit à totaux inchangés ; pas de transaction distribuée mesure/moteur/audit. |
| **F11** | Pannes d'hôte/zone/liaison, perte/latence déterministes | ✅ 44/44 Debug | Pas de vraie virtualisation ni simulation détaillée des paquets. |
| **F12** | Console premium, Model/View/proxy, QPainter, éditeur/simulateur, arbre hiérarchique, topologie liens/flux | ✅ 44/44 Debug + ASan (voir réserve) | Arbre reconstruit côté page (pas proxy du tableau) ; éditeur IAM JSON + assistant structuré. |

## Matrice de sécurité S1–S10

| ID | Preuves dans les tests | Limite |
|---|---|---|
| **S1** | Signatures absentes/fausses/anciennes, rejeu et recul d'horloge refusés | Jetons opaques sur loopback signé, non chiffré. |
| **S2** | Deny/Allow/implicite, jokers, conditions, plafonds | Pas de preuve formelle pour tout document possible. |
| **S3** | Recherche tenant-scopée, absent/étranger uniforme, secrets/snapshots réels | Toute nouvelle route doit conserver ces frontières. |
| **S4** | Trois chemins sur politiques fautives et corrections | Fixture volontairement vulnérable ; aucune cible tierce. |
| **S5** | Expiration, révocation, plafond du rôle assumé | Hypothèses d'horloge et configuration locale. |
| **S6** | Chiffrement/AAD, altération refusée, isolation, pas de clair en base/journal | Clair nécessaire en mémoire à lecture autorisée ; garantie d'effacement mémoire absolu non revendiquée. |
| **S7** | Quotas cumulés, clients concurrents, débit/trames bornées | Sérialisation du serveur propriétaire ; pas de réservation distribuée multi-hôtes. |
| **S8** | JSON/UTF-8/profondeur/taille, politiques et CIDR hostiles | Pas de campagne exhaustive de fuzzing revendiquée. |
| **S9** | Altérations, localisation, suppression, mauvaise clé, CSV, corrélation | Pas d'immuabilité absolue ni de fraîcheur externe. |
| **S10** | **Non validé** : Debug/ASan complets : 44/44 chacun, TSan complet du freeze : 38/44, 6 échecs (`contracts.clock`, `api.tcp`, `api.real_tcp`, `api.console_api`, `console.preview`, `console.workflows`) | Diagnostics TSan non qualifiés ; fuite OpenSSL antérieure corrigée et non reproduite sous ASan au freeze. Aucune suppression ni classement global en faux positifs. |

## Sept scènes — résultats exécutés

| Scène | Contrôles réellement exécutés | Sortie | Statut |
|---|---|---|---|
| 1 — Ouverture | Deux locataires, CIDR distincts, IP sans collision, groupes persistants | 0 | ✅ Passé |
| 2 — Premiers clients | Deux clients TCP concurrents, création par locataire, anti-affinité | 0 | ✅ Passé |
| 3 — Panne/réparation | VM prioritaire sans zone, hôte indisponible, replacement, zone morte | 0 | ✅ Passé |
| 4 — Pic de charge | Montée/descente, minimum stable, rollback automatique | 0 | ✅ Passé |
| 5 — Laboratoire local | Refus rejeu/signature fautive/expiration, absent/étranger uniformes | 0 | ✅ Passé |
| 6 — Privilèges | Trois familles, étapes/politiques/correction, simulateur avant/après | 0 | ✅ Passé (démonstration hypothétique) |
| 7 — Facture/preuve | Usage réel non nul, recalcul indépendant, copie événements réels | 0 | ✅ Passé |

## Validations techniques

| Configuration | Tests | Résultat | Temps |
|---|---|---|---|
| Debug (vierge) | build `-Wall -Wextra -Werror` | 0 avertissement/erreur | — |
| Debug (`build-freeze-debug`) | 44/44 CTest | Sortie 0 | dossiers vierges, voir journaux freeze |
| ASan (vierge) | build `-Wall -Wextra -Werror` | 0 avertissement/erreur | — |
| ASan (`build-freeze-asan`, fuites) | 44/44 CTest | Sortie 0 | dossiers vierges, contention comprise |
| TSan complet (`build-freeze-tsan`) | 44 tests | **38/44, sortie 8, 6 échecs** nommés en S10 | dossiers vierges ; les 8 `demonstration.*` passent |
| Scènes 1–7 séparées + chaîne, hors connexion, SIGKILL | voir DEMO-JURY | sorties 0 | graine 20261209 |

## Réserves pour la soutenance

- **S10 non validé** : la suite TSan complète échoue (résumés dans glib/Qt non instrumentées, piles traversant le cycle de vie des threads du projet : ni courses projet ni faux positifs démontrés).
- **F12** : arbre hiérarchique et flux dessinés présents au freeze ; réserve résiduelle = modèle d'arbre reconstruit côté page et éditeur IAM encore textuel (validation en direct + assistant). Branding/animations conservés.
- **S10 global** : ne pas revendiquer une conformité mémoire/concurrence universelle.
- **Scène 6** : simulation hypothétique fondée sur graphe réel, sans exploitation opérationnelle ni élévation effective.
- **PDF tiers** : rapport et PowerPoint préparés séparément ; impression, contribution réelle de DOVENON Jerry, seconde machine et répétition physique hors réseau à confirmer.
- **PR #2 fusionnée** (`46247b0`) dans `feat/security-console` ; `main` était à `1e555e9` au moment du freeze.
- **Code `b8a3a04`** poussé sur `feat/security-console` avec `git ls-remote` confirmé.

## Commandes de validation

```sh
# Dossiers vierges du freeze — voir FINAL-VALIDATION.md pour les commandes intégrales
cmake -S . -B build-freeze-debug -DCMAKE_BUILD_TYPE=Debug -DNIMBUS_WERROR=ON -DNIMBUS_BUILD_TESTS=ON
cmake --build build-freeze-debug -j"$(nproc)"
QT_QPA_PLATFORM=offscreen ctest --test-dir build-freeze-debug --output-on-failure  # 44/44
cmake -S . -B build-freeze-asan -DCMAKE_BUILD_TYPE=Debug -DNIMBUS_WERROR=ON -DNIMBUS_BUILD_TESTS=ON \
  -DCMAKE_CXX_FLAGS="-fsanitize=address -fno-omit-frame-pointer -fno-sanitize-recover=all" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address"
cmake --build build-freeze-asan -j"$(nproc)"
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 QT_QPA_PLATFORM=offscreen \
  ctest --test-dir build-freeze-asan --output-on-failure  # 44/44
ctest --test-dir build-freeze-debug -N  # 44 tests, même liste qu'ASan/TSan
git merge-base --is-ancestor b8a3a04 HEAD  # sortie 0 si le code du freeze est inclus
git ls-remote origin feat/security-console
```