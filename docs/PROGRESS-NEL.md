# Progression — TOLOFON Nelkaël

## État courant

- **Branche** : `feat/security-console` exclusivement.
- **Dernier commit métier publié** : `5217ede39ded443f7ed247214a6bd3a4345363d4`
  (`feat(api): secure loopback TCP with IAM authentication and durable replay protection`).
  Push réussi et SHA vérifié via `git ls-remote origin refs/heads/feat/security-console`.
  La note de livraison est dans le commit documentaire suivant ; `git log -1`
  donne son SHA sans référence circulaire.
- **F5 livré au niveau bibliothèque**, avec les limites explicites ci-dessous.
  Validation finale après revue et corrections : Debug 9/9, ASan 9/9,
  compilations et tests avec codes de sortie 0, aucun avertissement détecté.
- **Responsabilités** : F5, F6, F7, F8, F9, F10, F12, Chacal, architecture, documentation, intégration.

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
`/tmp/opencode/iam-recycle-{build,ctest}.log`. Les autres tests et ASan du lot F7
réseau restent à exécuter après stabilisation des sources.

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
- F5/F7 existent. `hotes`, `chacal` et la console restent des placeholders dans
  cette branche ; le moteur de Steve n'est pas intégré.
- L'hôte API autonome n'injecte ni moteur réel ni audit F9 : il écoute réellement
  mais refuse les opérations correspondantes (503), y compris la connexion
  tant que l'audit est absent. Les tests injectent leurs adaptateurs.
- Sessions initiales hors réseau : provisionnement de confiance seulement ;
  `sealBootstrap()` avant tout client. L'émission TCP F7 est distincte et exige
  la signature de la clé configurée pour le compte ; elle ne prouve pas MFA.
- Registre de capacités locales borné à 4096 sessions actives, recyclable par
  purge/LRU ; une éviction impose de résoudre à nouveau le jeton. Origine
  fournie uniquement par le transport.
- Plafond financier non nul : refus conservateur faute de dépense fiable F10.
- Simulateurs hypothétiques, sans MFA et sans origine ; pas de graphe F6.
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

## Prochaine action précise

Arrêt après F7 conformément à la mission. Prochaine étape : F9, journal chaîné
persistant, détection d'anomalies et CSV sûr. Injecter le véritable adaptateur
`IAuditLog`, enrichir la corrélation des intentions/résultats et la politique
appliquée sans journaliser de secret. Coordonner l'outbox moteur et les quotas
pré-placement avec Steve selon `INTEGRATION-SECURITY.md`. Ne pas fusionner main.
