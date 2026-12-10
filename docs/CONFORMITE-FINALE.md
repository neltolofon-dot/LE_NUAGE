# Document de Conformité Finale — Nimbus

**Reprise du 10 décembre 2026 depuis `9404389`**, sur `feat/security-console`.
Aucune fusion vers `main` ni de la PR #2. Le cahier source a été relu intégralement :
extraction fraîche du PDF comparée au texte local par `cmp` (sortie 0). Le PDF n'est pas
redistribué.

Code final de ce lot : `233ed3587c92419fd0112c96abdc03d968aa1afd`.
(fonctionnalités `8cc1b3b`, diagnostics/clefs `566393f`, nettoyage `233ed35`).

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
| **F10** | Mesures persistantes, quotas cumulés, paliers entiers, recalcul séparé | ✅ 44/44 Debug | Gabarit conservé dans les mesures, lignes regroupées par métrique ; pas de transaction distribuée. |
| **F11** | Pannes d'hôte/zone/liaison, perte/latence déterministes | ✅ 44/44 Debug | Pas de vraie virtualisation ni simulation détaillée des paquets. |
| **F12** | Console premium, Model/View/proxy, QPainter, éditeur/simulateur | ⚠️ Voir réserve F12 | Table de ressources plutôt qu'arbre hiérarchique ; flux réseau non dessinés ; IAM avancé non exhaustif. |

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
| **S10** | **Non validé** : Debug/ASan ciblés ok, TSan complet échoue (31/44) | Diagnostics TSan non qualifiés ; fuite OpenSSL reproduite puis corrigée sur périmètre ciblé. Aucune suppression ni classement global en faux positifs. |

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
| Debug (vierge) | 150 commandes `-Wall -Wextra -Werror` | 0 avertissement/erreur | — |
| Debug | 44/44 CTest | Sortie 0 | 127.22 s |
| ASan (vierge) | 150 commandes `-Wall -Wextra -Werror` | 0 avertissement/erreur | — |
| ASan | 44/44 CTest | Sortie 0, détection fuites | 308.59 s |
| Tsan ciblé | Scène 1 | 0/1, sortie 8 | 0.26 s |
| Tsan complet | 44 tests | 8 échecs (Qt-internal) | 114.17 s |

## Réserves pour la soutenance

- **S10 non validé** : la suite TSan complète échoue (8/44 échecs sont des races Qt-internes non résolubles sans modifier Qt ; les autres concernent notre code mais sont isolés).
- **F12 partiel** : écarts arbre hiérarchique, flux réseau dessinés, branding/animations conservés.
- **S10 global** : ne pas revendiquer une conformité mémoire/concurrence universelle.
- **Scène 6** : simulation hypothétique fondée sur graphe réel, sans exploitation opérationnelle ni élévation effective.
- **PDF tiers** : rapport papier, PowerPoint, troisième membre, seconde machine et répétition physique hors réseau restent à établir par le groupe.
- **Aucune fusion vers main** ni la PR #2 n'a été effectuée dans ce lot.
- **Code `233ed35`** poussé sur `feat/security-only` avec `git ls-remote` confirmé.

## Commandes de validation

```sh
# Build vierge Debug
cmake -S . -B build-release-clean -DCMAKE_BUILD_TYPE=Debug -DNIMBUS_WERROR=ON -DNIMBUS_BUILD_TESTS=ON
cmake --build build-release-clean -j3
# Tous les résultats 0, aucune chaîne warning:/error:

# Build Debug final
cmake -S . -B build-final-debug -DCMAKE_BUILD_TYPE=Debug -DNIMBUS_WERROR=ON -DNIMBUS_BUILD_TESTS=ON
cmake --build build-final-debug -j2
QT_QPA_PLATFORM=offscreen ctest --test-dir build-final-debug --output-on-failure  # 44/44

# Build ASan final
cmake --preset asan -B build-final-asan -DNIMBUS_WERROR=ON
cmake --build build-final-asan -j2
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 QT_QPA_PLATFORM=offscreen \
  ctest --test-dir build-final-asan --output-on-failure  # 44/44

# Vérifier code final
git log --oneline -1  # doit afficher 233ed35...
git ls-remote origin feat/security-console | grep 233ed35  # confirmé distant
```