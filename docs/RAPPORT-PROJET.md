# Rapport de Projet — Nimbus

## Équipe et contexte

- **Enseignant** : ADEBIYI Charbel G. Styv
- **Années académiques** : 2026–2027
- **Membres du groupe** : EDRJOSSE Steve, DOVENON Jerry et TOLOFON Nelkaël. Contributions techniques attestées : Nel (architecture, F5–F10, F12, API, console) et Steve (F1–F4, F11, moteur, support Windows). La contribution de Jerry doit être confirmée avec lui.
- **Version étalonnage** : Projet7_Nuage_de_Calavi_VERSION_ETUDIANT.pdf (non redistribué)
- **Dépôt** : `/home/umbra/Workspace/Labs/NIMBUS/LE_NUAGE`, branche `feat/security-console`

## Cahier des charges

Source de vérité : `Projet7_Nuage_de_Calavi_VERSION_ETUDIANT.pdf`, intégrateur n°7 « Le Nuage de Calavi », HECM — Site de Calavi, année 2026–2027.

Le texte intégral a été extrait via `pdftotext -layout` et comparé au texte local (sortie `cmp` : 0). Le PDF n'est pas redistribué dans ce dépôt.

## Realisation — Matrice F1–F12

### Fonctionnalités implémentées et testées

| F-ID | Domaine | Preuves clés | Éstate |
|---|---|---|---|
| **F1** | Modèle de ressources polymorphe, SQLite préparé, historique, désiré/observé | `f1.resources`, `f1.store`, `api.real_engine` | ✅ 44/44 Debug, 44/44 ASan |
| **F2** | Réseaux privés, CIDR, IPAM, groupes stateful, appairage consenti | `f2.cidr`, `f2.ipam`, `f2.pairing`, `f2.security_group` | ✅ 44/44 Debug |
| **F3** | Ordonnanceur, deux stratégies, quotas, priorités, préemption | `f3.scheduler`, `f3.strategies` | ✅ 44/44 Debug |
| **F4** | Réconciliation, hystérésis/refroidissement, vagues, rollback | `f4.reconciler`, `f4.autoscaler`, `f4.deployment` | ✅ 44/44 Debug |
| **F5** | IAM persistant, Deny prioritaire, conditions, bornes, rôles temporaires, simulateur | `core.iam_*`, `api.console_api` | ✅ 44/44 Debug |
| **F6** | Analyseur de privilèges, graphe, trois familles de chemins, corrections | `core.privileges`, scène 6 | ✅ 44/44 Debug (hypothétique) |
| **F7** | API TCP loopback, HMAC canonique, bornes, nonces persistants, débit, idempotence | `api.protocol`, `api.tcp`, `api.real_tcp` | ✅ 44/44 Debug |
| **F8** | Coffre AES-256-GCM, enveloppe par locataire, versions/rotation, IAM/audit | `core.secrets`, `api.real_tcp` | ✅ 44/44 Debug |
| **F9** | Chaîne HMAC et tête authentifiée, anomalies, CSV protégé, déduplication | `core.audit`, `api.tcp` | ✅ 44/44 Debug |
| **F10** | Mesures persistantes, quotas cumulés, paliers entiers **par gabarit** (seuils globaux, totaux inchangés), PDF, recalcul indépendant | `core.billing`, `api.real_tcp` | ✅ 44/44 Debug + ASan |
| **F11** | Pannes d'hôte/zone/liaison, perte/latence déterministes, chaos | `f11.chaos_generator`, `hotes.scenes` | ✅ 44/44 Debug |
| **F12** | Console premium, Model/View/proxy, QPainter, éditeur/simulateur, dashboard | `console.preview`, `console.workflows` | ⚠️ Voir réserve |

### Réserves F1–F12

- **F12** : arbre Locataire→Projet→Type→Ressource basculable avec le tableau ; topologie zones/hôtes/réseaux/groupes avec liens et flux évalués persistés ; assistant de règle structurée IAM dans l'éditeur JSON. Réserve : arbre reconstruit côté page (pas proxy du modèle tableau). Branding/design system conservés.
- **S10 global** : non revendiqué (diagnostics TSan non qualifiés en suite complète).

## Sécurité — Matrice S1–S10

| S-ID | Domaine | Preuves disponibles | Limite |
|---|---|---|---|
| **S1** | Authentification | Signatures absentes/fausses/anciennes, rejeu et recul d'horloge refusés (`api.protocol`, `api.tcp`, Chacal) | Jetons opaques sur loopback signé, non chiffré. |
| **S2** | Politiques exactes | Deny/Allow/implicite, jokers, conditions, plafonds (`core.iam_policy`, `core.iam_sessions`) | Pas de preuve formelle pour tout document possible. |
| **S3** | Isolation | Recherche tenant-scopée, absent/étranger uniforme, secrets/snapshots réels (`f1.store`, `api.real_tcp`) | Toute nouvelle route doit conserver ces frontières. |
| **S4** | Escalade | Trois chemins sur politiques fautives et corrections (`core.privileges`) | Fixture volontairement vulnérable ; aucune cible tierce. |
| **S5** | Jetons temporaires | Expiration, révocation, plafond du rôle assumé (`core.iam_sessions`, `api.tcp`) | Hypothèses d'horloge et configuration locale. |
| **S6** | Secrets protégés | Chiffrement au repos par clé locataire, pas de clair en base/journal (`core.secrets`, `api.real_tcp`) | Clair nécessaire en mémoire à lecture autorisée ; garantie effacement absolu non revendiquée. |
| **S7** | Contrôle des ressources | Quotas cumulés, clients concurrents (`api.real_tcp`), débit/trames bornées (`api.tcp`) | Sérialisation serveur propriétaire ; pas de réservation distribuée multi-hôtes. |
| **S8** | Entrées hostiles | JSON/UTF-8/profondeur/taille, politiques et CIDR hostiles (`api.protocol`, `api.tcp`, `f2.cidr`) | Pas de campagne fuzzing exhaustive revendiquée. |
| **S9** | Audit | Altérations, localisation, suppression, mauvaise clé, CSV, corrélation (`core.audit`, `api.real_tcp`) | Pas d'immuabilité absolue ni fraîcheur externe. |
| **S10** | Mémoire et concurrence | **Non validé** : Debug/ASan complets du freeze verts, TSan complet du freeze : 38/44, 6 échecs (`contracts.clock`, `api.tcp`, `api.real_tcp`, `api.console_api`, `console.preview`, `console.workflows`) | Diagnostics TSan non qualifiés ; pas de suppression ni classement global en faux positifs. |

## Sept scènes — Analyse détaillée

| Scène | Objectif | Moteur | Points clés pour le jury |
|---|---|---|---|
| **1 — Ouverture** | Valider CIDR, allocation IP, groupes sécurité | Services réels + TCP | Plages valides, aucune collision, groupes appliqués, topologie fidèle |
| **2 — Premiers clients** | Placement concurrent, anti-affinité, refus capacité | Services réels + TCP | Gabarit paramétrable et anti-affinité prédéfinie respectés ; refus capacité justifié |
| **3 — Panne** | Replacement après panne d'hôte/zone | Services réels + TCP | Réparation prioritaire, état clair, placement pas zone morte |
| **4 — Pic de charge** | Montée/descente stable, rollback | Services réels + TCP | Montée/descente stable, rollback automatique démontré |
| **5 — Laboratoire local** | Refus rejeu/signature, absent/étranger uniformes | Services réels + TCP | Requêtes fixes contre fixture autorisée ; pas de cible externe |
| **6 — Privilèges** | Trois chemins, analyse/simulateur, correction | Services réels + TCP | Trois chemins visibles, simulation hypothétique et correction vérifiée |
| **7 — Facture/preuve** | Usage réel, recalcul indépendant, ligne falsifiée localisée | Services réels + TCP | Facture entière vérifiable, première entrée fautive localisée |

## Commandes et résultats validés

```sh
# Build initiale vierge
# Dossiers vierges du freeze (voir FINAL-VALIDATION pour les drapeaux ASan/TSan exacts)

# Suite Debug finale
cmake -S . -B build-freeze-debug -DCMAKE_BUILD_TYPE=Debug -DNIMBUS_WERROR=ON
cmake --build build-freeze-debug -j2
QT_QPA_PLATFORM=offscreen ctest --test-dir build-freeze-debug --output-on-failure  # 44/44

# Suite ASan finale
cmake --preset asan -B build-freeze-asan -DNIMBUS_WERROR=ON
cmake --build build-freeze-asan -j2
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 QT_QPA_PLATFORM=offscreen \
  ctest --test-dir build-freeze-asan --output-on-failure  # 44/44, détection des fuites activée

# Vérification TSan scène 1 (ciblée)
cmake --preset tsan -B build-freeze-tsan -DNIMBUS_WERROR=ON
cmake --build build-freeze-tsan -j2
TSAN_OPTIONS=halt_on_error=1 QT_QPA_PLATFORM=offscreen \
  ctest --test-dir build-freeze-tsan --output-on-failure  # 38/44, sortie 8, 6 échecs conservés (S10)

# Chaîne complète scènes 1–4 sous ASan (CLI)
./build-freeze-asan/demonstration/nimbus-demonstration --scene 1 --seed 20261209
./build-freeze-asan/demonstration/nimbus-demonstration --scene 2 --seed 20261209
./build-freeze-asan/demonstration/nimbus-demonstration --scene 3 --seed 20261209
./build-freeze-asan/demonstration/nimbus-demonstration --scene 4 --seed 20261209  # 0 échec ASan

# Publication code
git push origin HEAD:feat/security-console  # sortie 0
git ls-remote origin feat/security-console  # comparer au SHA du freeze b8a3a04 puis au commit de documentation

# Publications documentation (push séparé)
# Voir FINAL-VALIDATION.md pour la procédure exacte
```

## Installation et environnement

- **Linux** : GCC 14.2, CMake 3.31.6, Qt 6.8.2, OpenSSL 3.5.10
- **Windows** : MSYS2 MinGW-w64 cohérent, GCC Make CMake Qt6 OpenSSL même architecture
- **Dépendances durables** : installées via `scripts/setup-local-deps.sh` ou `sudo apt install`
- **Variables d'environnement** : `NIMBUS_STATE_DIR`, `NIMBUS_KEY_FILE`, `NIMBUS_PORT`, `NIMBUS_AUDIT_KEY_FILE`, `NIMBUS_VAULT_KEY_FILE`, `NIMBUS_DEMO`

## Contributions

| Responsable | Apports |
|---|---|
| **Nel** | Architecture et coordination F5–F10, F12, API, console, Chacal. Contrats, IAM, audit, coffre, analyseur, facturation, design system. |
| **Steve** | F1–F4, F11, moteur réel et `hotes`. CIDR maison, IPAM, groupes stateful, isolation, appairage, stratégies, capacités/quotas/priorités, préemption, réconciliation, déploiements, autoscaling, rollout/rollback, événements déterministes. |
| **Jerry** | Membre du groupe ; contribution technique à confirmer, sans attribution fictive. |
| **Assistance IA** | Outils d'aide à l'intégration, à la validation et à la documentation, à déclarer dans le rapport. |

## Conclusion

Nimbus est un système de contrôle pédagogique d'Harmattan Cloud implémentant des ressources entièrement simulées, une exécution locale et une démonstration hors ligne. Aucun hyperviseur, conteneur réel ou service tiers n'est appelé à l'exécution. Le code `b8a3a04` sur `feat/security-console` représente l'état audité final de cette itération, avec des réserves explicites (S10 TSan, F12 écarts) à annoncer lors de la soutenance.

La prochaine étape consiste en l'oral (10 min), la simulation (20 min) et les questions (15 min), avec deux machines ou un secours rejouable hors réseau. Les preuves versionnées (logs, captures Qt hors écran, statuts) sont conservées dans `docs/evidence/final/`.

## Annexes / Sources / Licences

- C++17, `-Wall -Wextra`, compilation sans avertissement
- RAII, const-correctness, erreurs traitées
- Pas de `new/delete` brut applicatif sauf nécessité Qt justifiée
- Argent entier uniquement ; unités, débordements et arrondis contrôlés
- Tout est simulé, local, hors ligne à l'exécution
- Aucun secret, profil ou base personnelle en clair