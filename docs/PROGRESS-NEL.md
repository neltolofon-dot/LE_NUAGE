# Progression — TOLOFON Nelkaël

## État courant

- **Branche** : `feat/security-console` exclusivement.
- **Dernier commit métier publié** : `3da6b9836e987ae08af7e2d1bae08dfb90c68b10`
  (`feat(iam): implement tenant-isolated policies and revocable role sessions`).
  Push réussi et SHA vérifié via `git ls-remote origin refs/heads/feat/security-console`.
  La note de livraison est dans le commit documentaire suivant ; `git log -1`
  donne son SHA sans référence circulaire.
- **F5 livré au niveau bibliothèque**, avec les limites explicites ci-dessous.
  Validation finale après revue et corrections : Debug 9/9, ASan 9/9,
  compilations et tests avec codes de sortie 0, aucun avertissement détecté.
- **Responsabilités** : F5, F6, F7, F8, F9, F10, F12, Chacal, architecture, documentation, intégration.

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

Validation finale F5 au commit métier ci-dessus : compilations sans avertissement,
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
- F5 local existe ; les autres modules métier restent non implémentés dans cette
  branche. `hotes`, `chacal` et `nimbus-api-server` sont des placeholders.
- Sessions initiales : provisionnement de confiance seulement ; appeler
  `sealBootstrap()` avant tout client. F7 doit implémenter l'émission après
  authentification signée ; jamais d'identité/MFA déclarée par le client.
- Registre de capacités locales borné à 4096 sessions actives, recyclable par
  purge/LRU ; une éviction impose de résoudre à nouveau le jeton. Origine
  fournie uniquement par le transport.
- Plafond financier non nul : refus conservateur faute de dépense fiable F10.
- Simulateurs hypothétiques, sans MFA et sans origine ; pas de graphe F6.
- Ancien schéma IAM expérimental incompatible : erreur explicite, pas de migration
  destructive. Reprise et migrations à coordonner.
- `FakeCloudEngine` est un **double de test** : il ne prouve pas que le moteur réel fonctionne.

## Prochaine action précise

Arrêt après F5 conformément à la mission. Prochaine étape : F7, protocole signé
HMAC-SHA256, preuve d'identité, anti-rejeu, limites et idempotence. Prévoir une
émission authentifiée et une gestion bornée/recyclable des capacités sans
réactiver le provisionnement. Coordonner quotas pré-placement et outbox/audit
avec Steve selon `INTEGRATION-SECURITY.md`.
