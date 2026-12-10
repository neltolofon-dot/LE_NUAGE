# Feuille de route

## Phase A — faite : socle

Contrats partagés, CMake/presets, tests de contrats et placeholders. Socle publié
sur `main` (`1ba85bd`), branche `feat/security-console` créée et publiée.
F5 livré au niveau bibliothèque (`3da6b98`), validation Debug/ASan : 9/9.
Cela ne valide ni le moteur cloud de Steve ni les scènes finales.

## Phase B — F5–F10, Chacal et F12 partiel

F7 : correctif IAM `696dd7b`, API `5217ede`. Validation finale Debug/ASan :
11/11 dans chaque configuration ; limites d'intégration dans `PROGRESS-NEL.md`.
Le moteur réel et le journal F9 ne sont pas remplacés par les doubles des tests.

F8 : coffre `b49c79e`, 27/27. F6 : analyseur, 28/28. F10 : facturation entière, 29/29. Chacal et F12 partiel : 30/30 Debug (preuves historiques).

Priorité du 10/12 : adaptateur moteur réel et parcours API/console, sans
finition visuelle F12. Raccordements et limites dans `INTEGRATION-ENGINE.md`,
validation/publication dans la dernière section de `PROGRESS-NEL.md`.
La reprise durable des contrôleurs et les sept scènes intégrales restent
distinctes du simple branchement de l'adaptateur.

F9 : journal réel `c2ceb7c`, intégration API `e958e2f`. Premier aperçu graphique
connecté `a2e2a84` ; F12 complet reste à réaliser. Validation finale commune :
13/13 Debug et 13/13 ASan. Le journal est réel dans l'hôte autonome et dans les
tests TCP ; seul le moteur d'infrastructure y reste un double de test.

| Ordre / priorité | Nel : `feat/security-console` | Dépendances et preuve attendue |
|---|---|---|
| 1 / P0 | IAM et politiques JSON, F5 | Migrations IAM, validation, refus prioritaire, plafonds, jetons ; tests S2/S5 |
| 2 / P0 | Authentification + TCP, F7 | F5, canonisation et vecteurs HMAC ; cadrage, anti-rejeu, débit, idempotence, S1/S3/S7/S8 |
| 3 / P0 | Audit, F9 | Identités et requêtes ; chaîne durable, détection, CSV, stratégie inter-bases fail-closed ; S9 |
| 4 / P0 | Secrets, F8 | F5, audit, OpenSSL, clés enveloppées ; rotation et S6 |
| 5 / P1 | Analyseur, F6 | Graphe issu de F5 ; trois chemins fautifs et corrections, S4 |
| 6 / P1 | Facturation, F10 | Usage moteur, horloge, quotas coordonnés ; entiers/paliers/PDF/recalcul indépendant |
| 7 / P1 | Console, F12 | IApiClient, snapshots, décisions et métriques ; déléguer le ressenti visuel à @designer |
| 8 / P1 | Chacal et tests | API réelle, fixtures contrôlées, scénarios hostiles locaux ; jamais cible tierce |
| 9 / P0 intégration finale | Sept scènes | Moteur Steve + services Nel, preuves S1–S10, ASan/TSan, reprise hors ligne |

Les doubles permettent de développer les consommateurs, pas de clôturer les preuves métier. Les priorités P0 sont bloquantes pour l’intégration sûre, même quand leur validation finale vient après des tâches P1.

## Steve en parallèle : `feat/cloud-engine`

1. F1 : modèle polymorphe et persistance `engine.sqlite`, hiérarchie désiré/observé.
2. F2 : CIDR maison, IPAM, groupes stateful, isolation et appairage consenti.
3. F3 : stratégies interchangeables, capacités/quotas/priorités, explications et préemption autorisée.
4. F4 : réconciliation, déploiements N, autoscaling, rollout et rollback.
5. F11 + `hotes` : événements déterministes, hôte/zone/liaison, latence/perte, réparation prioritaire.

Coordonner tôt F3/F10 (quotas), F1/F7 (AuthContext/idempotence), F4/F12 (snapshots), F11/Chacal (événements) et toutes les mutations/F9 (audit durable). Intégrer progressivement avec tests réels, puis répéter les sept scènes séparément et enchaînées.
