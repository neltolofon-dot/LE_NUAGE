# Progression — TOLOFON Nelkaël

## État courant

La section **Livraison finale et préparation de soutenance — 10/12/2026**,
en fin de fichier, et `FINAL-VALIDATION.md` font autorité pour la reprise.
Les sections précédentes conservent les preuves
historiques de chaque livraison, pas l'état courant de tous les raccordements.

- **Branche** : `feat/security-console` exclusivement.
- **Code du lot final** : `233ed3587c92419fd0112c96abdc03d968aa1afd`.
  Publication et référence distante : voir la dernière section.
- **Dernières suites complètes** : Debug 44/44 (sortie 0), ASan/fuites 40/44
  et TSan 31/44 (sorties 8). Après nettoyage OpenSSL : 10/10 ciblés Debug et
  ASan/fuites, mais TSan ciblé 0/1. S10 non validé : `FINAL-VALIDATION.md`.
- **Responsabilités** : F5, F6, F7, F8, F9, F10, F12, Chacal, architecture, documentation, intégration.

## F8 — coffre de secrets livré en bibliothèque

Fichiers : `nimbus-core/include/nimbus/core/secretvault/SecretVault.hpp`,
`src/secretvault/SecretVault.cpp`, `tests/test_secrets.cpp`,
`database/schema/secrets_001.sql`, `docs/SECRETS.md`. Contrats inchangés.
Clé maîtresse externe, clé par locataire enveloppée, AES-256-GCM avec AAD
locataire/identifiant/version, nonces CSPRNG, rotation versionnée et anciennes
versions déchiffrables. Autorisation réelle IAM via capacité issue de F5 ;
propriété du locataire vérifiée avant l'autorisation fine pour un `NotFound`
uniforme. Audit expurgé optionnel ; échec de livraison d'audit fait échouer
l'opération. Aucun secret, mot de passe ni empreinte de valeur dans le code,
les bases, les erreurs ou les événements.

Tests `core.secrets` 7/7 : aller-retour binaire/NUL/Unicode, rotation et
anciennes versions, isolation inter-locataires, altération ciphertext/AAD
refusée, persistance après réouverture, bornes et erreurs. Validation commune
finale : **27/27 Debug** (38,83 s) et **27/27 ASan** (73,42 s), sorties 0.
Logs `/tmp/opencode/f8-{build,asan-build,full-build,full-ctest,asan-ctest}.log`.
Commit publié `b49c79e3ff1e5e54c6604075f963357513744a06`, SHA distant vérifié.

Limites : pas de routes TCP `/secrets`, pas d'effacement de version, clé
maîtresse de démonstration fournie localement ; l'intégration API doit
fournir le journal réel F9. `ISecretEnvelope::encrypt/decrypt` générique
utilise un identifiant factice, le coffre emploie les AAD réels.

## Intégration moteur validée

Point sauvegardé et publié avant merge : `8fb95f5`.
`git merge --no-ff origin/main` a intégré
`1e555e98648ddb5e5669c4af78e086a9db3f0481` sans conflit textuel.
`nimbus-core/CMakeLists.txt` conserve les cinq modules de Steve et IAM/audit/tests.
Aucune suppression de module ou test ; contrats inchangés.

Première compilation vierge : configuration 0, compilation 2. Défaut identifié :
18 conversions implicites `int64_t`/`Tick` vers `QVariant` ambiguës sous Linux
dans `ResourceStore.cpp`. Correction mécanique explicite en `qlonglong`, plus
trois bindings d'horloge simplifiés, sans changement de logique métier.
Régression ajoutée dans `f1.store` : capacités et timestamps/historique impairs
au-delà de 2^53, persistés exactement. F1 ciblé : 2/2, sortie 0.
Logs initiaux conservés : `/tmp/opencode/merge-debug-{config,build}.log`,
`/tmp/opencode/f1-focused-{build,ctest}.log`.

### Validation finale après réconciliation

```sh
cmake -S . -B build-integration-debug -DCMAKE_BUILD_TYPE=Debug -DNIMBUS_WERROR=ON
cmake --build build-integration-debug -j4
QT_QPA_PLATFORM=offscreen ctest --test-dir build-integration-debug --output-on-failure
cmake --preset asan -B build-integration-asan -DNIMBUS_WERROR=ON
cmake --build build-integration-asan -j4
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 QT_QPA_PLATFORM=offscreen ctest --test-dir build-integration-asan --output-on-failure
./build-integration-debug/hotes/hotes --scene all --seed 20261209
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 ./build-integration-asan/hotes/hotes --scene all --seed 20261209
```

Les deux dossiers étaient vierges à la configuration finale.
Configurations et compilations : sorties 0, aucun avertissement.
**26/26 Debug** (43,16 s), **26/26 ASan** (87,93 s), sorties 0.
Les quatre scènes passent en CLI Debug et ASan : **34/34, 27/27, 23/23,
14/14 contrôles**, zéro échec, sorties 0. Deux transcripts Debug de même
graine sont identiques (`cmp -s`, sortie 0).

Logs `/tmp/opencode/integration-debug-{config,build,ctest}.log`,
`/tmp/opencode/integration-asan-{config,build,ctest,scenes}.log`,
`/tmp/opencode/integration-scenes-{all,replay}.log`.
La commande ASan a dépassé le délai initial du terminal puis s'est achevée
en arrière-plan ; son résultat réel est bien 0 et 26/26, pas un succès supposé.

### Périmètre et limites après fusion

Les sources et tests F1–F4/F11 et `hotes` sont désormais présents et compilés
avec F5/F7/F9 et l'aperçu. Les seuls changements dans les fichiers métier de
Steve sont la portabilité QtSql ci-dessus et sa régression.
Toutes les sources sécurité/API/console et les contrats sont identiques au
point sauvegardé avant merge.

Les scènes 1–4 passent par les vrais composants moteur, pas par un double ;
elles ne passent pas encore par IAM/API/console. `ICloudEngine` reste à relier
à `ResourceStore`/contrôleurs/snapshots. Le quota local de la scène 2 n'est pas
la facturation F10. TSan, Windows intégré et les sept scènes finales restent
à vérifier. Voir `INTEGRATION-ENGINE.md`.

## F9 livré et premier aperçu graphique

### Commits publiés et vérifiés

- `c2ceb7c405bac1d302f510ddb0974e839be3ae3a` : journal SQLite chaîné réel,
  anomalies et CSV.
- `e958e2f38a1c7170b0bfdc022ad48678593957e8` : audit réel dans l'API autonome,
  corrélation et routes locataire, reprise de livraison immuable.
- `a2e2a847bd655ca2379f6d7c486f8c1650779b07` : aperçu console relié à l'API
  et lanceur privé. F12 complet n'est pas terminé.

### Réalisé

Journal HMAC-SHA256 avec clé indépendante externe, encodage non ambigu des
champs, tête authentifiée incluant les alertes. Modification/suppression
localisée, clé incorrecte et stockage corrompu refusés sans remise à zéro.
Une date d'événement ancienne est acceptée pour livrer une preuve différée ;
l'ordre de chaîne est la séquence. Dates négatives/futures refusées.

Détection locataire/origine multi-comptes : rafales, énumération, refus,
origine inhabituelle et rejeu ; alertes persistantes et dédupliquées par fenêtre.
CSV protégé même contre préfixes d'espaces/Unicode ; sorties bornées.
Routes GET `/audit`, `/audit/anomalies`, `/audit.csv` avec IAM
`nimbus:audit:read`, sans locataire déclaré par le client.

L'hôte fournit le vrai journal, accepte la connexion réelle et provisionne
localement un lecteur d'audit limité à son locataire. Le moteur cloud est
toujours absent de l'hôte (503), jamais remplacé par un faux moteur.
Le journal réel est aussi utilisé dans les tests TCP ; la panne d'audit est
injectée par une enveloppe de test explicite.

Console : connexion HMAC et journal/anomalies via `IApiClient`, traitement réseau
hors fil GUI, import privé de profil et statut honnête de F12. Aucun accès DB
de la console. Secret masqué, ni clé ni jeton dans les préférences.

### Fichiers

`nimbus-core/{include/nimbus/core/audit,src/audit}/`, `test_audit.cpp`,
`nimbus-core/CMakeLists.txt`, `database/schema/{audit_001,api_001}.sql`,
`nimbus-api/{src/Server.cpp,src/main.cpp,tests/test_tcp.cpp}`,
`nimbus-console/**`, `scripts/run-preview.py`, documentation.
Contrats communs et fichiers de Steve inchangés.

### Vérifications finales réellement exécutées

```sh
cmake -S . -B build-f9-debug -DCMAKE_BUILD_TYPE=Debug -DNIMBUS_WERROR=ON
cmake --build build-f9-debug -j4
QT_QPA_PLATFORM=offscreen ctest --test-dir build-f9-debug --output-on-failure
cmake --preset asan
cmake --build --preset asan -j4
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 QT_QPA_PLATFORM=offscreen ctest --preset asan --output-on-failure
```

Configuration/compilations sorties 0, aucun avertissement détecté.
**13/13 Debug** (37,65 s), **13/13 ASan** (72,98 s), sorties 0.
Logs : `/tmp/opencode/f9-final-{config,build,ctest,asan-config,asan-build,asan-test}.log`.
Tests ciblés préalables : `core.audit` 1/1, API 3/3 et console 1/1.
Les premières erreurs d'intégration et de sélecteurs de tests ont été corrigées,
pas présentées comme des succès.

Couverture supplémentaire : coercitions/types SQLite et port altérés, tête ou
tables supprimées, alertes altérées, clés incorrectes, origine inhabituelle,
fenêtres/seuils multi-comptes, requêtes/CSV trop grands, formules CSV, livraison
différée après événement plus récent, preuve sauvegardée avec acteur corrompu
refusée sans nouvel effet moteur. Corrélation, politique et origine TCP réelle
vérifiées ; aucune clé/jeton ou leur empreinte brute dans les bases d'audit/API.

Test autonome réel : provisionnement sortie 0, connexion 201, audit corrélé et
CSV 200, ressources 503 sans moteur. Clés temporaires supprimées.
Lanceur `python3 scripts/run-preview.py` démarré dans la session graphique ;
son API a également répondu 201 à une connexion signée de vérification.
Le profil réel de l'aperçu reste hors dépôt dans le dossier privé
`$XDG_STATE_HOME/nimbus-preview` ou `~/.local/state/nimbus-preview`.
Fermer la console arrête le serveur de ce lanceur.

### Limites

Une ancienne copie complète valide reste indétectable sans ancre externe de
fraîcheur ; aucune immuabilité absolue n'est revendiquée. Aucune atomicité
inter-bases, aucune livraison d'audit exactement une fois : les doublons
conservent la corrélation. L'effet d'état 0 reste en quarantaine ; un ancien
état 2 F7 dépourvu de preuve sauvegardée ne peut être reconstitué arbitrairement.
Seuils par défaut : fenêtre 60 s, rafale 100 événements, énumération/refus 10,
rejeu 1 ; plafond journal 100000, alertes 10000. Ce sont des règles de détection,
pas une preuve d'attaque. Les compteurs portent sur les événements d'audit, qui peuvent
inclure intention et résultat d'un même appel.
Import de profil/lanceur validés Linux/POSIX ; Windows et TSan non exécutés.

### Coordination distante constatée en fin de lot

`git ls-remote` puis `git fetch origin main` ont constaté que `main` distant
avait avancé à `1e555e98648ddb5e5669c4af78e086a9db3f0481`
(`Merge PR #1: Nimbus cloud engine (F1–F4, F11)`).
Les sources de Steve sont maintenant disponibles sur ce commit ; elles n'ont
pas été fusionnées ni revalidées dans cette branche. Le diff des contrats
distants depuis le socle est vide. L'intégration de ce moteur reste une étape
distincte : ne pas confondre disponibilité distante et moteur branché à l'API.

## F7 livré — bibliothèque et transport, intégrations encore explicites

- Serveur réel QTcpServer/QTcpSocket sur loopback et client `IApiClient`.
- Cadrage big-endian, JSON borné strict/int64, UTF-8 et doublons validés ;
  canonisation déterministe, HMAC-SHA256 OpenSSL liant `keyId` et les paramètres.
- Émission de session après signature valide, véritable IAM, MFA faux ;
  sessions expirables/révocables et rôles assumés, identité client jamais adoptée.
- Anti-rejeu SQLite persistant avec seuil anti-recul et rétention des dates
  futures admissibles ; limitation globale et par locataire, connexion comprise.
- Idempotence persistante des créations de ressources, empreinte métier liée à
  l'acteur ; revalidation IAM sur retry, reprise d'audit sans réexécuter le moteur.
- `IAuditLog` injecté, refus fermé en cas d'échec ; état incertain durable.
  Aucun secret/jeton ni son empreinte brute dans l'audit.
- Fichiers : `nimbus-api/**`, `database/schema/api_001.sql`, correctif IAM et
  documentation de protocole/cohérence. Contrats communs et fichiers de Steve
  inchangés.

### Commits publiés

- `696dd7b471ca6dbb0d9039cce2ab363d399fb36f` : recyclage IAM et pont privé d'émission.
- `5217ede39ded443f7ed247214a6bd3a4345363d4` : API et tests F7.
- Documentation de livraison : commit suivant ; consulter `git log -1`.

### Validation finale réellement exécutée

```sh
cmake -S . -B build-f7-debug -DCMAKE_BUILD_TYPE=Debug -DNIMBUS_WERROR=ON
cmake --build build-f7-debug -j4
QT_QPA_PLATFORM=offscreen ctest --test-dir build-f7-debug --output-on-failure
cmake --preset asan
cmake --build --preset asan -j4
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 QT_QPA_PLATFORM=offscreen ctest --preset asan --output-on-failure
```

Configuration et compilations : sorties 0, aucun avertissement détecté.
Debug depuis dossier vierge : **11/11**, 36,59 s, sortie 0.
ASan : **11/11**, 69,03 s, sortie 0. La seule modification suivant ces tests
était `err.flush()` dans l'hôte autonome avant sa boucle d'événements : les
bibliothèques et tests sont inchangés. Cet exécutable a été recompilé en
Debug/ASan (sorties 0) et vérifié par une connexion TCP autonome réelle :
bootstrap 0, écoute loopback effective, requête sans adaptateur d'audit → 503.

Logs : `/tmp/opencode/f7-final-{config,build,ctest,asan-config,asan-build,asan-test}.log`,
`/tmp/opencode/f7-final-{host-build,asan-host-build}.log`,
`/tmp/opencode/f7-standalone.log`. La clé temporaire du test autonome a été supprimée.

Couverture API : HMAC connu, canonisation int64, signatures invalides, rejeu
persistant et date future, rollback d'horloge, révocation/expiration, isolation,
droits exacts sans droit global, refus après modification de politique sur un
résultat déjà caché, rôle assumé restreint, débits global/locataire, erreur moteur
503, fragmentation/coalescence, messages invalides, livraison d'audit échouée
puis reprise et réservation incertaine non réexécutée.
Le moteur et l'audit utilisés dans ces tests sont des doubles explicitement
étiquetés ; aucune preuve du moteur réel ni de la chaîne F9 n'est revendiquée.

### F7 — lot IAM préparatoire

Registre de capacités corrigé : réutilisation par session, purge et éviction LRU
bornée à 4096 ; ancien handle évincé refusé même après nouvelle résolution du
jeton. Pont privé d'émission authentifiée, identités lues en base, MFA faux ;
le provisionnement public reste fermé après `sealBootstrap()`.

Régression réellement exécutée :
`cmake --build build-debug --target test-core-iam_sessions -j4` (sortie 0),
`QT_QPA_PLATFORM=offscreen ctest --test-dir build-debug -R '^core\.iam_sessions$' --output-on-failure`
(sortie 0, 1/1, 36,34 s). Plus de 5000 résolutions et plus de 5000 sessions,
révocation et non-réactivation des handles évincés. Logs
`/tmp/opencode/iam-recycle-{build,ctest}.log`. Ces vérifications préparatoires
ont été complétées ensuite par les validations finales F7 puis F9 ci-dessus.

## Tâches terminées (socle, Phase A)

| Tâche | État |
|---|---|
| Lecture intégrale du PDF source de vérité | fait (extraction `nimbus_pdf_text.txt` hors dépôt) |
| Inspection environnement (Parrot, g++ 14.2, Qt 6.8.2, OpenSSL) | fait |
| Dépendances | Installation système durable constatée : CMake 3.31.6, Qt 6.8.2, GCC 14.2, OpenSSL 3.5.10 ; aucune modification privilégiée effectuée |
| Clonage du dépôt distant (initialement vide) | fait |
| Contrats communs C++17 (IDs forts, états, capacités, quotas, placement, événements, AuthContext, Result/erreurs, ICloudEngine, snapshots, facturation, audit, horloge/RNG injectables, test doubles) | fait |
| Architecture modulaire + CMake par module + presets Debug/Release/asan/tsan | fait |
| Schéma SQLite initial + scripts + scénarios 1–7 (spécifications) | fait |
| Premiers tests (contrats, core, api, intégration) | fait — 6/6 réussis |

## Fichiers concernés

Lot F5 : `nimbus-core/include/nimbus/core/iam/**`, `nimbus-core/src/iam/**`,
`nimbus-core/tests/iam_fixture.hpp`, `nimbus-core/tests/test_iam_*.cpp`,
`nimbus-core/CMakeLists.txt`, `database/schema/iam_001.sql`, `README.md`,
`AGENTS.md`, `scripts/env.sh`, `docs/{IAM,INTEGRATION-SECURITY,DATABASE,REQUIREMENTS,CONTRIBUTIONS,PROGRESS-NEL}.md`.
Contrats communs : identiques au socle (`git diff --exit-code -- contracts` : 0).
Fichiers de Steve : non modifiés.

## Tests réellement exécutés

```
cmake --build build-debug -j4
QT_QPA_PLATFORM=offscreen ctest --test-dir build-debug --output-on-failure
cmake --preset asan
cmake --build --preset asan -j4
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 QT_QPA_PLATFORM=offscreen ctest --preset asan --output-on-failure
```

Validation historique F5 au commit `3da6b9836e987ae08af7e2d1bae08dfb90c68b10` : compilations sans avertissement,
9/9 Debug (0,72 s), 9/9 ASan (1,90 s), sorties 0. Inclut les régressions finales :
joker vide rejeté sans accès invalide, CIDR non canonique rejeté et suspension de
locataire appliquée immédiatement aux contextes déjà émis.
Logs : `/tmp/opencode/f5-final-{build,ctest,asan-config,asan-build,asan-test}.log`.
TSan et Windows non exécutés ; aucune preuve S10 globale revendiquée.

Couverture IAM : refus/allow/priorité Deny, jokers, origine/temps/étiquettes/MFA,
plafonds utilisateur/rôle et CPU/RAM/stockage, expiration/révocation des sessions
et rôles assumés, contextes falsifiés, associations inter-locataires, reprise
SQLite, empreintes de jetons au repos, entrées invalides et corruption de
politiques refusée par défaut.

## Problèmes connus

- Le push du socle a réussi ; l'authentification GitHub CLI était disponible
  lors de la publication.
- F1–F5/F7/F9/F11 existent. `hotes` exécute les scènes 1–4 réelles ;
  `chacal` reste un placeholder et l'aperçu console ne termine pas F12.
  Le moteur est intégré aux sources, pas encore relié à l'hôte API.
- L'hôte API autonome injecte le journal F9 réel et permet la connexion/lecture
  d'audit ; les routes de ressources restent indisponibles sans moteur.
- Sessions initiales hors réseau : provisionnement de confiance seulement ;
  `sealBootstrap()` avant tout client. L'émission TCP F7 est distincte et exige
  la signature de la clé configurée pour le compte ; elle ne prouve pas MFA.
- Registre de capacités locales borné à 4096 sessions actives, recyclable par
  purge/LRU ; une éviction impose de résoudre à nouveau le jeton. Origine
  fournie uniquement par le transport.
- Plafond financier non nul : refus conservateur dans IAM en attendant le raccordement complet aux dépenses F10 via l'API.
- Simulateurs hypothétiques, sans MFA et sans origine. F6 est un graphe statique : aucune simulation dynamique de chaîne d'appels.
- Ancien schéma IAM expérimental incompatible : erreur explicite, pas de migration
  destructive. Reprise et migrations à coordonner.
- `FakeCloudEngine` est un **double de test** : il ne prouve pas que le moteur réel fonctionne.
- Idempotence réservée aux créations de ressources exposées ; autres routes
  (dont émission de jeton) ne partagent pas ce cache. Une réservation d'effet
  incertain nécessite réconciliation manuelle, jamais réexécution automatique.
- Pas de transaction atomique entre moteur, IAM, API et audit ; une erreur
  après mutation ne garantit aucun rollback. L'audit peut être livré plusieurs
  fois lors d'une reprise ; déduplication/corrélation à compléter avec F9.
- Débit conservé en mémoire et renouvelé au redémarrage ; nonces et commandes
  restent persistants/bornés. Un recul d'horloge est refusé.
- Client synchrone à utiliser hors fil GUI. Transport loopback signé, sans TLS.
- Route de changement d'état désiré non exposée (400). TSan et Windows non testés.

## État livré le 09/12/2026 (branche `feat/security-console`)

F5, F7, F8, F9, F10, F6 et le moteur intégré sont livrés et testés. Chacal est
opérationnel avec ses scénarios locaux signés. La console affiche le journal,
les anomalies, un modèle de ressources filtrable et une topologie dessinée via
l'API ; F12 complet n'est pas encore livré.

Validation commune finale : **30/30 Debug** (45,07 s) et **30/30 ASan** (90,47 s),
codes de sortie 0, compilation `-Werror` sans avertissement. Logs
`/tmp/opencode/f12-full-{build,ctest}.log` et `/tmp/opencode/f12-asan-{config,build,ctest}.log`.
Dernier commit publié : `8e9030223aca3414971ce163f444b221e91cae19` ; SHA distant
vérifié. `main` reste à `1e555e98648ddb5e5669c4af78e086a9db3f0481`.
Test Chacal réel documenté dans `docs/CHACAL.md`.

## Prochaine action historique (09/12)

Compléter F12 : éditeur de politiques avec validation et simulateur, tableau de
bord complet et dialogues dédiés. Puis intégrer le moteur de Steve à `ICloudEngine`
côté API/console pour exécuter les sept scènes demandées par le PDF. Ne pas
fusionner cette branche vers `main` sans coordination.

## Intégration fonctionnelle du 10/12/2026

Priorité utilisateur : moteur réel, pas de finition/design F12.
Départ vérifié : `8d670be6e129fa401748e1cf2cfb093da38b66a4`, identique au
SHA distant `feat/security-console`. Deux fichiers RealCloudEngine non suivis
préexistants ont été conservés et complétés. Aucun reset ni fusion vers `main`.

### Changements

- `nimbus-api/{include/nimbus/api,src}/RealCloudEngine.*` : adaptateur réel F1/F2/
  F3/F4/F11 et flotte `hotes`, placements, CIDR/IPAM, contrôleurs, topologie
  locataire, démo idempotente, temps simulé persistant et mesures entières.
- `Server.hpp`, `Server.cpp` : services injectés F6/F8/F10, snapshots et état
  désiré, réseaux/déploiements/simulation, politiques et analyse autorisées ;
  réservation/résultat/livraison d'audit durables partagés par les nouvelles mutations.
  Opérateur global de simulation configuré localement **et** vérifié IAM.
- `main.cpp`, CMake, `scripts/run-preview.py` : hôte avec moteur réel et services
  réels, clé externe indépendante du coffre, profil privé conservé, horloges
  anti-rejeu et simulation séparées. Le 503 « moteur absent » n'est plus le
  fonctionnement normal ; les vraies indisponibilités restent des erreurs.
- `Metering.hpp/.cpp`, `test_billing.cpp` : admission complète projetée
  (comptes/capacités/dépense), erreurs SQL fermées, `recordOnce` transactionnel
  avec déduplication durable, contrôles d'entiers et périodes non alignées
  refusées. Aucune minute ni aucun trafic factice facturés à la création.
- `PolicyJson.cpp` : actions applicatives connues `resource:update`,
  `iam:analyze`, `simulation:inject`. Aucun changement d'interface des contrats.
- `Protocol.hpp/.cpp`, `test_protocol.cpp` : budget borné de réponse distinct
  pour les listes (16 384 membres), sans élargir les requêtes (128 membres).
- `MainWindow.cpp` : données réelles via `/snapshot`/IApiClient dans le worker,
  rafraîchissement chaîné avec audit, effacement à la déconnexion/erreur.
  Aucun travail de disposition, style, animation ou direction artistique.
- Nouveaux `test_real_engine.cpp`, `test_real_tcp.cpp` : composants réels,
  TCP loopback signé, pas de double moteur présenté comme preuve.
- Documentation réconciliée : README, ROADMAP, DEMONSTRATION,
  INTEGRATION-ENGINE, BILLING, SECRETS, PROTOCOL et présente note.

### Preuves et portée

Vérifications préalables : compilation ciblée `-Werror` de l'hôte/console et
`core.billing` (1/1, sortie 0). Hôte autonome réellement lancé avec clés
temporaires privées : bootstrap, connexion, trois ressources réelles,
avance simulée de 60000 ms sans dérégler la signature murale, facture non nulle,
redémarrage sans duplication et tick restauré ; sortie 0.
Les clés et données temporaires de ce contrôle ont été supprimées.
Logs `/tmp/opencode/engine-host-{final-build,smoke}.log`,
`/tmp/opencode/engine-billing-{build,test}.log`.

Validation finale après arrêt et réconciliation de tous les écrivains :
**32/32 Debug** (44,22 s), **32/32 ASan** (70,59 s), sorties 0.
Configurations et compilations `-Werror` sorties 0 ; aucun diagnostic
`warning:`/`error:` dans leurs quatre logs. Les quatre scènes `hotes` passent
en Debug et ASan : **34/34, 27/27, 23/23, 14/14**, soit **98/98** contrôles,
sorties 0. L'hôte autonome a été revérifié après les derniers changements,
sortie 0. `git diff --check` et syntaxe Python : sorties 0.
Logs `/tmp/opencode/engine-final-{config-debug,build-debug,ctest-debug,scenes-debug,config-asan,build-asan,ctest-asan,scenes-asan,host-check,hygiene}.log`.

Commandes de validation finale du lot :

```sh
cmake -S . -B build-engine-debug -DCMAKE_BUILD_TYPE=Debug -DNIMBUS_WERROR=ON
cmake --build build-engine-debug -j4
QT_QPA_PLATFORM=offscreen ctest --test-dir build-engine-debug --output-on-failure
./build-engine-debug/hotes/hotes --scene all --seed 20261209
cmake --preset asan -B build-engine-asan -DNIMBUS_WERROR=ON
cmake --build build-engine-asan -j4
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 QT_QPA_PLATFORM=offscreen ctest --test-dir build-engine-asan --output-on-failure
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 ./build-engine-asan/hotes/hotes --scene all --seed 20261209
python3 /tmp/opencode/nimbus-host-check.py
git diff --check
python3 -c 'import ast,pathlib; ast.parse(pathlib.Path("scripts/run-preview.py").read_text())'
```

Le script temporaire d'hôte vérifie le vrai exécutable avec clés privées
éphémères ; les tests versionnés restent `api.real_engine` et `api.real_tcp`.
Les premiers essais ciblés ont échoué (compilation de l'adaptateur préexistant,
actions IAM non déclarées, fixture saturée/sans CIDR, budget de réponse JSON,
état `Present` au lieu de `Running` dans la scène panne). Ces échecs ne sont
pas des validations : les sources/fixtures ont été corrigées puis les contrôles
ciblés relancés. Dernier TCP ciblé : 1/1, sortie 0, 2,22 s ; sept slots métier
avec services réels, logs `/tmp/opencode/real-tcp-final-{build,test}.log`.

### Publication

Code publié : `041074092a731f21a3e00cff76940ef2db158e15`.
`git push origin HEAD:feat/security-console` : sortie 0 ;
`git ls-remote origin refs/heads/feat/security-console` confirme ce SHA.
Documentation de livraison dans le commit suivant. Contrats et fichiers métier
de Steve inchangés ; aucune fusion vers `main`.

### Limites et prochaine étape

Voir `INTEGRATION-ENGINE.md` pour les routes, permissions, bornes et états 0/1/2.
Pas d'atomicité distribuée ni de rollback implicite après erreur d'audit.
Les clés de mutation des secrets sont à usage unique, sans empreinte de clair.
Les contrôleurs sont explicitement indisponibles après redémarrage de l'hôte :
leur reprise durable reste à coordonner avec Steve, sans inventer de convergence.
Simulation pilotée par ticks, admission bornée à moins de 1000 ressources,
mesures bornées à 10000 par période ; pas de preuve des sept scènes intégrales,
du CRUD stateful/appairage ou de toutes les contraintes interactives du jury.
F12 complet, direction artistique, Windows et TSan non réalisés dans ce lot.
Ne pas fusionner vers `main` sans coordination. La prochaine décision
fonctionnelle concerne la reprise des contrôleurs, pas la création d'un moteur
factice ou l'effacement des états incertains.

## Reprise F12 et contrôleurs du 10/12 (en cours)

Section ouverte à partir de `ebe10d76215002bf52d1978ab277b7135f84ba62`.
Objectif : parcours F12 fonctionnels sans refonte visuelle, reprise des
contrôleurs, séparation des vues de la logique et préparation de futurs styles.
Aucune fusion vers `main`.

### Changements

- `RealCloudEngine.cpp/.hpp` : journal de reprise F4 horodaté avec bande
  d'identifiants exacte et configuration sérialisée dans l'entrée `construct`.
  Le défaut de délai de création provoquait un lifecycle divergent au rejeu.
  Rejeu F4 pur sur horloge/générateurs privés, mappings durables, projection
  idempotente et quarantaine ciblée ; `quotaUsage` fournit la consommation
  réelle cumulée au backend.
- `Server.cpp/.hpp` et IAM : dashboard, usage, quotas, identités, politiques
  avec associations, simulateur, secrets, facture et simulation. Métriques
  plateforme réservées à l'opérateur local avec `platform:read`.
- `Metering.*` : `getQuota`, `usageEvents` et refus explicite des erreurs SQL
  ou des périodes coupant un intervalle mesuré.
- `nimbus-console/**` : service asynchrone `ApiSession`, logique séparée des
  vues, suppression de QtSql, éditeur JSON coloré, tableau de bord, topologie,
  ressources filtrables et tests Qt pilotés par widgets.
- Nouveaux tests `api.console_api`, `api.controller_restart`, `console.workflows`.

### Preuves intermédiaires

Build Debug `-Werror` ciblé moteur/API/console : sortie 0, aucun avertissement.
`api.real_engine` **4/4** et `api.controller_restart` **4/4** après correction
du journal : `/tmp/opencode/f12-replay-fix2-real.log` et
`f12-replay-fix2-restart.log`. Validation GUI et captures en cours ; ne pas
présenter les parcours comme terminés avant les logs finaux.

### Limites

Pas d'atomicité distribuée moteur/IAM/audit/coffre/facturation. L'état
incertain `api_commands.state0` n'est jamais réexécuté automatiquement. Le
rejeu F4 ne rejoue ni le monde ni la facturation. Le style visuel reste
volontairement inchangé, sans branding définitif.


### Validation finale du lot F12

Builds Debug et ASan depuis dossiers dédiés, `-Werror` : codes 0, aucun
`warning:`/`error:` dans les journaux de configuration/compilation.

```sh
cmake -S . -B build-f12-debug -DCMAKE_BUILD_TYPE=Debug -DNIMBUS_WERROR=ON
cmake --build build-f12-debug -j4
QT_QPA_PLATFORM=offscreen ctest --test-dir build-f12-debug --output-on-failure
cmake --preset asan -B build-f12-asan -DNIMBUS_WERROR=ON
cmake --build build-f12-asan -j4
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 QT_QPA_PLATFORM=offscreen ctest --test-dir build-f12-asan --output-on-failure
```

Debug : **35/35** (48,26 s), sortie 0. Derniers slots : `api.real_engine`,
`api.real_tcp`, `api.console_api`, `api.controller_restart`,
`console.preview`, `console.workflows`, `chacal.scenarios`, `integration.smoke`.
ASan : **35/35** (86,82 s), sortie 0. Les parcours Qt
pilotent de vrais widgets sur un serveur TCP réel : connexion signée,
tableau de bord, ressources/audit/filtres, éditeur de politiques et actions
IAM. Neuf captures fonctionnelles ont été produites dans
`/tmp/opencode/f12-captures` aux trois dimensions demandées.

### Périmètre F12 réellement couvert et limites

Couvert : QMainWindow à onglets, Model/View avec proxy, QPainter, souris et
clavier, QTimer de rafraîchissement et de validation, QSettings sans secret,
dialogues standard et confirmation des changements d'état, service asynchrone
`ApiSession` hors fil GUI, zéro SQL dans la console, données toutes issues
d'`IApiClient`. Screens séparés : service de session/API, modèles, widgets et
vues, ce qui permet une future refonte sans réécrire la logique métier.

Non terminé / honnêtement limité : certaines opérations avancées restent
présentées par une grille d'actions paramétrables (JSON) plutôt que par des
dialogues dédiés pour chaque sous-ressource IAM, et l'édition/suppression
d'utilisateurs, groupes, rôles ou politiques n'est pas exposée au-delà de la
création/association et de l'installation. Le tableau de bord affiche des
mesures réelles, avec remplissage/fragmentation réservés à l'opérateur local ;
une valeur nulle observée peut traduire l'absence de placement mesuré, pas un
chiffre décoratif. Aucune nouvelle direction artistique n'a été choisie.

La reprise des contrôleurs est désormais effective pour les journaux créés par
cette version, y compris pendant mise à l'échelle, vague de rollout et
rollback, sans duplication de ressources ni nouvelle mesure au seul rejeu.
Les anciens déploiements sans journal restent refusés de manière ciblée. Le
rejeu ne couvre ni le monde entier ni la facturation, et `api_commands.state0`
reste en quarantaine. Pas d'atomicité distribuée ; Windows et TSan non
exécutés ; les sept scènes intégrales du PDF ne sont pas déclarées terminées.

Publication du lot : `d0623e00bc15f1148a385c112b76299a76a6e580`.
`git push origin HEAD:feat/security-console` : sortie 0 ;
`git ls-remote origin refs/heads/feat/security-console` confirme ce SHA.
Aucune fusion vers `main`.

## Base UI « clarté professionnelle » (direction choisie le 10/12/2026)

Suite à la direction artistique communiquée après le lot F12, la console reçoit
une base visuelle cohérente, sans prétendre terminer le design final ni bloquer
les parcours fonctionnels. Fond très clair `#f4f7fb`, cartes blanches à bordures
`#dde4ed`, accent bleu professionnel `#2563eb`, typographie sobre, espacements
généreux, animations absentes et hiérarchie nette. Aucun néon, aucun effet
« gaming », aucune surcharge.

### Changements

- `nimbus-console/include/nimbus/console/Style.hpp` et `src/Style.cpp` :
  feuille de style unique et réutilisable (`professionalStyleSheet()`), helpers
  `applyStatusBadge()` (états running/healthy/degraded/pending/failed/stopped)
  et `setConnectionBadge()`. Logique et styles séparés : les vues ne gardent
  que des `objectName` sémantiques.
- `MainWindow.cpp` : suppression des styles sombres en dur, utilisation de la
  feuille partagée, badges d'état sur les cartes de métriques, libellés et
  éditeur JSON aux nouvelles couleurs. Sidebar claire (`QGroupBox#sidebar`),
  en-tête sobre, tableaux lisibles, topologie et cartes pilotés par le QSS.
  Aucun changement de comportement, de routes ou de logique réseau.
- `main.cpp` : application de la feuille au `QApplication`.
- `nimbus-console/CMakeLists.txt` : ajout de `Style.cpp/.hpp` à la bibliothèque
  d'UI.

### Validation réellement exécutée

```sh
cmake -S . -B /tmp/opencode/ui-base-debug -DCMAKE_BUILD_TYPE=Debug -DNIMBUS_WERROR=ON
cmake --build /tmp/opencode/ui-base-debug --target nimbus-console-ui nimbus-console test-console test-console-workflows -j4
QT_QPA_PLATFORM=offscreen ctest --test-dir /tmp/opencode/ui-base-debug -R '^console\.' --output-on-failure
cmake --build /tmp/opencode/ui-base-debug -j4
QT_QPA_PLATFORM=offscreen ctest --test-dir /tmp/opencode/ui-base-debug --output-on-failure
cmake --preset asan -B /tmp/opencode/ui-base-asan -DNIMBUS_WERROR=ON
cmake --build /tmp/opencode/ui-base-asan -j4
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 QT_QPA_PLATFORM=offscreen ctest --test-dir /tmp/opencode/ui-base-asan --output-on-failure
```

Compilations `-Werror` depuis dossiers vierges : sorties 0, aucun
`warning:`/`error:`. Console ciblée : **2/2** Debug. Suite complète :
**35/35 Debug** (44,49 s) et **35/35 ASan** (86,41 s), sorties 0.
Logs `/tmp/opencode/ui-base-{config,build,ctest}.log`,
`ui-full-{build,ctest}.log`, `ui-asan-{config,build,ctest}.log`.
La première exécution a échoué (objectName du message remplacé par erreur) ;
la cause a été corrigée puis revalidée, sans masquer l'échec initial.

### Limites

Le @designer dédié n'a pas pu être utilisé : limite d'usage du fournisseur de
modèle a été atteinte dans sa session. La base ci-dessus a donc été réalisée
directement, avec un périmètre volontairement limité. Ce n'est pas une refonte
complète : pas de nouvelle sidebar structurelle, pas de dialogues dédiés
supplémentaires, pas de captures de direction artistique validées avec le jury.
Aucune fusion vers `main`. Publication : voir `git log -1`.

## Refonte premium de la console — 10/12/2026

Reprise de la direction « clarté professionnelle » pour livrer la refonte
complète demandée, sans modifier les contrats, `nimbus-api`, `nimbus-core` ni
les travaux de Steve. Base : `67c7675`. Commit de code publié :
`d6870ee63ecfeca08554a0e91c366f1521b3f0bf` ; la présente note est publiée
par le commit de documentation suivant.

### Livré

- **Design system centralisé** : `DesignTokens` (palette, espacements, rayons,
  polices), `Theme` (QSS généré, QPalette, Fusion, préférence de mouvement
  persistée, repolish des propriétés dynamiques), `Components` (sidebar,
  topbar, cartes, pastilles, jauges, dialogues), `PagesCommon`, et neuf pages
  séparées dans `QStackedWidget`.
- **Marque Nimbus** : signature « Cloud Control Platform », slogan « Complex
  infrastructure. Simple control. », logotype, icône d’application,
  illustration de connexion, **46 SVG** embarqués dans `resources.qrc`
  (3 marque + 43 icônes). Aucun emoji-icône, aucun asset tiers, aucun réseau.
- **Shell** : sidebar réductible 248 ↔ 84 px avec 9 entrées, fil d’Ariane,
  recherche, locataire, pastille de session, menu utilisateur, raccourcis
  `Ctrl+1..9`, `Ctrl+R`, `Ctrl+K`, `Ctrl+,`, états chargement/vide/erreur.
- **Pages** : connexion brandée ; vue d’ensemble pilotée par `/dashboard` ;
  ressources (table, filtres, détail, création) ; topologie QPainter
  (zones, nœuds, zoom, pan, sélection, recentrage, pulsation) ; identités
  (répertoire, associations, éditeur JSON coloré, validation serveur,
  installation idempotente, simulateur) ; sécurité (audit, anomalies, CSV,
  analyse de privilèges) ; secrets (liste, révélation temporaire, versions,
  rotation) ; facturation (quotas/usage, facture vérifiable, PDF) ;
  laboratoire (horloge, injection, chronologie, déploiement) ; paramètres.
- **Dialogues dédiés** : création de ressource, création de secret,
  confirmation, changement d’état désiré. Aucun bouton décoratif.
- **Mise en page** : chaque page dans un `QScrollArea`, largeur minimale
  contrôlée par test aux trois tailles ; aucune donnée fictive présentée comme
  réelle ; la mention « Données de démonstration » apparaît quand le jeu
  `reseau-alpha` / `vm-demo-*` est détecté.
- **Nettoyage** : l’ancienne base `Style.cpp/.hpp` (feuille morte) est supprimée ;
  la pastille de session rejoint `Theme`. `ApiSession` n’injecte plus de clé
  d’idempotence dans `/policies/validate`, qui est une vérification pure.

### Tests et captures

`test_workflows.cpp` conserve tous les parcours existants et ajoute
`premiumNavigationAndScreens` : navigation réelle des 9 pages, filtre démo,
ouverture/annulation des dialogues, création d’un secret fictif, réduction de
la sidebar, `Ctrl+3`, `Ctrl+K`, confirmation modale, et captures aux tailles
1280×720, 1366×768, 1920×1080 avec contrôle de non-débordement horizontal.
Le premier passage a échoué sur la page identités (contenu 1092 px pour un
viewport de 1032 px) ; les textes d’aide et les sélecteurs ont été contraints,
puis le test est repassé.

**38 captures** dans `/tmp/opencode/f12-captures/` : 10 pages × 3 tailles,
`dashboard-*` et `policies-*` issus des parcours existants, et les deux
dialogues. Le secret de test est fictif et masqué ; aucune valeur réelle.

### Validation exécutée

```sh
cmake -S . -B build-premium-debug -DCMAKE_BUILD_TYPE=Debug -DNIMBUS_WERROR=ON -DBUILD_TESTING=ON
cmake --build build-premium-debug -j$(nproc)
QT_QPA_PLATFORM=offscreen ctest --test-dir build-premium-debug --output-on-failure
cmake -S . -B build-premium-asan -DCMAKE_BUILD_TYPE=Debug -DNIMBUS_WERROR=ON -DBUILD_TESTING=ON \
  -DCMAKE_CXX_FLAGS='-fsanitize=address -fno-omit-frame-pointer -fno-sanitize-recover=all'
cmake --build build-premium-asan -j$(nproc)
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 QT_QPA_PLATFORM=offscreen \
  ctest --test-dir build-premium-asan --output-on-failure
```

- Compilations Debug et ASan : sorties 0, aucun `warning:`/`error:`.
- **Debug : 35/35** (59,76 s), **ASan : 35/35** (101,79 s), sorties 0.
- Console seule : `test-console` 6/6 ; `test-console-workflows` 6/6
  (4 parcours + init/cleanup, 18,32 s).
- Deux parcours ciblés ont été exécutés avant la suite complète ;
  logs : `/tmp/opencode/premium-asan-{configure,build,ctest}.log`,
  `/tmp/opencode/premium-debug-ctest.log`.

### Limites

Pas de thème sombre ni de sélecteur de densité. JetBrains Mono absente :
repli monospace documenté, Inter utilisée. Captures produites par
`QWidget::grab()` sous `QT_QPA_PLATFORM=offscreen` : elles valident la mise en
page Qt, pas un écran physique ni la haute densité. Le sous-agent designer
n’ayant pas pu être utilisé (limite fournisseur), la direction a été appliquée
directement. Les limites fonctionnelles F12 restent : pas de suppression
d’utilisateurs/groupes/rôles/politiques au-delà de la création, des
associations et de l’installation ; certaines opérations avancées passent par
des formulaires/JSON ciblés. Le rejeu F4 reste limité au monde moteur, sans
facturation ; `api_commands.state0` reste en quarantaine ; pas de TSan, pas de
Windows, sept scènes PDF non déclarées terminées. Aucune fusion vers `main`.

## Livraison finale et préparation de soutenance — 10/12/2026

Départ vérifié : `940438999605f1a0e0e7e77331ed9ba9333f17fd`,
branche `feat/security-console`, arbre propre et tête distante alignée.
Lecture intégrale du PDF via extraction fraîche, identique au texte local
(`pdftotext -layout`, puis `cmp`, sortie 0), de DEMONSTRATION, REQUIREMENTS,
ROADMAP, des suivis Nel/Steve et des contrats.

### Travaux et propriétaires

- `demonstration/**`, CMake racine : bibliothèque `nimbus-demo`, CLI,
  sept scènes individuelles et chaîne sur une même fixture privée réelle.
  IAM/audit/coffre/mesure/analyseur/moteur réels ; clients `IApiClient` et TCP,
  pas de `FakeCloudEngine`. Secrets de fixture générés et jamais imprimés.
  Entrées expurgées, décisions, états, audit et résumés rejouables.
- `nimbus-api/{src,include}/RealCloudEngine.*`, `Server.cpp`,
  `test_demo_boundaries.cpp`, CMake : contraintes F3 sur TCP, aperçu de
  placement, règles F2 durables et trafic stateful attaché à une VM.
  Accord Nel/Steve pour la table existante et le tag `nimbus/securityGroup`
  confirmé explicitement par l'utilisateur. Aucun contrat partagé ni fichier
  métier/schéma de Steve modifié. SQL préparé tenant-scopé, configuration
  transactionnelle locale, trackers propres aux VM, connexions volatiles,
  corruption des règles refusée avant évaluation.
- `nimbus-api/tests/test_real_tcp.cpp` : huit clients simultanés, un seul effet
  pour la même clé ; admissions distinctes cumulées sous quota, reprise sans
  duplication ; réactivation depuis `Absent` contrôlée en CPU et nombre de VM.
- `nimbus-core/{src,include}/billing/Metering.*`, `test_billing.cpp` :
  recalcul sans `invoice`, formule indépendante, produits/sommes/taxe/total
  vérifiés, corruption des quotas refusée, tests maximaux et frontières.
- `nimbus-console/{src/PagesLab.cpp,include/nimbus/console/Pages.hpp}`,
  CMake et `test_workflows.cpp` : carte de soutenance avec composants existants,
  worker Qt, résultats réels et captures, fermeture de page sans blocage,
  workers joints à l'arrêt. Branding, design system, assets et animations
  existants préservés.
- `scripts/verify-host-restart.py` : hôte autonome privé, SIGKILL après mutation
  acquittée, redémarrage, mêmes ressources/tick/facture et retry sans double effet.
- README, REQUIREMENTS, DEMONSTRATION, BILLING, PROTOCOL et
  `FINAL-VALIDATION.md` : état réconcilié, procédures et limites explicites.

Les corrections ont été déléguées par scopes disjoints, relues et réconciliées
par l'orchestrateur avant les contrôles finaux. Le sous-agent des scènes ayant
été interrompu, la reprise du harnais a été assurée par l'orchestrateur.

### Preuves ciblées avant stabilisation

- `core.billing` : 1/1, sortie 0, compilation `-Wall -Wextra -Werror`,
  `/tmp/opencode/final-billing-{configure,build,ctest}.log`.
- `api.demo_boundaries` : 1/1, sortie 0 (0,10 s), règles persistantes,
  trackers isolés/reconfiguration/corruption ; logs
  `/tmp/opencode/final-boundaries-persistent-{build,test}.log`.
- `api.real_tcp` : 1/1, sortie 0 (4,74 s), concurrency et quotas ;
  `/tmp/opencode/nimbus-final-evidence/concurrency-{build,test}.log`.
- `console.workflows` ciblé : 1/1, sortie 0 ; dernier petit changement
  « connexion finished avec contexte » réservé aux vérifications finales.
- Chaîne réelle : sortie 0, graine `20261209`, sept rapports réussis,
  269 enregistrements de preuves au total. Ce nombre inclut requêtes et
  observations, ce n'est pas 269 propriétés indépendantes prouvées.
  Log `/tmp/opencode/nimbus-final-evidence/demo-reconcile3-all.log`.

Des essais intermédiaires ont échoué : limite serveur de fixture invalide,
parseur de requête utilisé pour de grandes réponses, host/zone simultanément
indisponibles sans cible de réparation et absence d'usage facturable en scène
7 isolée. Ils ont été inspectés puis corrigés, pas déclarés positifs. L'audit
initial d'une prétendue faille de réactivation a été réfuté par lecture du
booléen d'admission et les régressions réelles ; aucun correctif injustifié
n'a été appliqué à ce calcul.

### Validation finale et publication

Code final : `233ed3587c92419fd0112c96abdc03d968aa1afd`
(fonctionnalités `8cc1b3b`, diagnostics/clefs `566393f`, nettoyage `233ed35`).
Configuration/build Debug et ASan : sorties 0. Le dossier Debug créé vierge
(`build-release-clean`) a compilé 150 commandes avec
`-Wall -Wextra -Werror` ; la configuration ASan et ses reconstructions
incrémentales n'émettent ni `warning:` ni `error:`. Un dossier ASan vierge
complet n'est pas revendiqué dans ce lot.
Premiers passages : Debug **44/44** (295,65 s), ASan/fuites **44/44**
(308,59 s), sorties 0. Ces résultats ont été suivis de vérifications négatives
et ne constituent pas le dernier état de qualification.
Après durcissement des diagnostics/clefs : Debug **44/44** (134,46 s), sortie 0 ;
ASan **40/44** (569,43 s) et TSan **31/44** (114,17 s), sorties 8.
Les quatre échecs ASan surviennent après réussite métier, à la détection de fuites
OpenSSL. Une pile détaillée reproduit 6 657 octets/43 allocations et remonte au
DRBG créé par `randomNonce()` dans le worker du harnais. Un garde RAII de
nettoyage par thread a été ajouté après ce diagnostic ; ses contrôles ciblés
restent distincts de la dernière suite complète. Après correctif : compilation
Debug/ASan/TSan et reconstruction du dossier initialement vierge, sorties 0 et
aucun avertissement ; 10/10 ciblés Debug (86,73 s), 10/10 ASan/fuites (170,80 s),
trois répétitions profondes de scène 6 réussies, sorties 0. TSan ciblé scène 1 :
0/1, sortie 8, 0,26 s. Les trois suites complètes n'ont pas été répétées après
ce dernier changement ; aucun nouveau « 44/44 complet » n'est inventé.
Les treize échecs TSan concernent transferts Qt et un worker QtGui ; ni
suppression, ni classement global en faux positifs n'ont été appliqués.
Les journaux complets et captures réelles sont versionnés dans
`docs/evidence/final/`. L'exécution hors Internet (namespace `unshare -Urn`,
loopback seul, aucune route externe) passe la chaîne puis SIGKILL/redémarrage
de l'hôte autonome, facture persistante et retry sans duplication : sortie 0.

Commandes, résultats TSan, contrôles non exécutés et limites :
`FINAL-VALIDATION.md`. Le code `233ed35` a été poussé ce jour
(`git push origin HEAD:feat/security-console`, sortie 0,
`9404389..233ed35`) et `git ls-remote` confirme ce SHA. Le commit de
documentation et de preuves est poussé ensuite et vérifié de la même manière.
Même après publication, il s'agit d'un état audité avec blocages, pas d'une
release finale validée.

### Réserves pour la soutenance

Les tests du harnais ne signifient pas conformité universitaire totale.
Le graphe F6 et son simulateur sont réels, mais la traversée d'un chemin reste
hypothétique, sans exploitation opérationnelle ni élévation effective d'une
session. Le parcours utilise sa propre région, pas les pages de données de la
session active. Le choix du gabarit/hôte par le jury n'est pas encore
paramétrable dans ce parcours automatique. L'arbre de ressources et les flux
réseau dessinés restent des écarts F12 ; les lignes de facture ne sont pas
ventilées par gabarit. Aucune atomicité distribuée, aucun rollback global après
erreur d'audit, aucun replay automatique d'un effet incertain.
Rapport papier, PowerPoint, troisième membre, deuxième machine et répétition
physique hors réseau restent à établir par le groupe, sans attribution fictive.


## Release freeze — 10/12/2026 (suite)

État distant vérifié avant freeze : `feat/security-console` à `2a59f24`
(`git ls-remote` concordant), `main` distant inchangé à `1e555e9`.
Intégration PR #2 confirmée dans l'historique : merge `46247b0`
(Steve : support Windows/MinGW `ab9b0f7`, dossier `docs/soutenance/`,
`docs/INSTALL-WINDOWS.md`) résolvant `7671aa2`, puis documents `2a59f24`.

Code du freeze : `b8a3a04ff27299ff5580312af51f4bcc7aca9b6f` — sprint intégré
(facturation par gabarit à totaux inchangés, arbre hiérarchique + topologie
liens/flux persistés, options `--flavor`/`--fault-host`, assistant IAM
structuré, fixtures synchronisées de façon observable par TSan), 19 fichiers.

Validations du freeze, dossiers vierges (`build-freeze-debug|asan|tsan`),
`-Wall -Wextra -Werror`, zéro `warning:`/`error:` en build :

- Debug : **44/44**, sortie 0 ; liste CTest = 44.
- ASan (`detect_leaks=1:halt_on_error=1`) : **44/44**, sortie 0 ; liste = 44.
- TSan : **38/44**, sortie 8 ; échecs exacts : `contracts.clock`, `api.tcp`,
  `api.real_tcp`, `api.console_api`, `console.preview`, `console.workflows`.
  Aucun résumé dans les sources du projet ; piles dans glib/Qt traversant le
  cycle de vie des threads du projet. Ni faux positifs ni courses projet
  démontrés — S10 bloquant, aucune suppression.
- Scènes 1–7 séparées et chaîne (`--seed 20261209 --summary`) : sorties 0
  (54+25+24+47+33+16+72 contrôles) ; `hotes --scene all` : 0.
- Hors connexion : `unshare -Urn` + `ip link set lo up` (sans relever loopback,
  les scènes échouent : vérifié), chaîne sortie 0.
- SIGKILL/redémarrage : sortie 0 (retry sans double effet).
- Console : lancement hors écran maintenu jusqu'au timeout de contrôle.

Documents réconciliés avec ces journaux : `FINAL-VALIDATION.md`, `README.md`,
`DEMO-JURY.md`, `INSTALLATION-JURY.md`, `CONFORMITE-FINALE.md`,
`RAPPORT-PROJET.md`, `SOUTENANCE.md` (SHA, PR #2 fusionnée, TSan 6 échecs,
F10 par gabarit, F12 arbre/flux, contributions TOLOFON Nelkaël / EDJROSSE
Steve, troisième membre non nommé localement). Aucune fusion vers `main`.
