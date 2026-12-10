# Validation finale — Nimbus

Reprise du 10 décembre 2026 depuis
`940438999605f1a0e0e7e77331ed9ba9333f17fd`, sur `feat/security-console`.
Aucune fusion vers `main` ni de la PR #2. Le cahier source a été relu
intégralement : extraction fraîche du PDF comparée au texte local par `cmp`
(sortie 0). Le PDF n'est pas redistribué.

Code final de ce lot : `233ed3587c92419fd0112c96abdc03d968aa1afd`.
Historique : fonctionnalités `8cc1b3b`, diagnostics/clefs indépendantes `566393f`,
nettoyage OpenSSL `233ed35`.
Publication du code : `git push origin HEAD:feat/security-console`, sortie 0
(`9404389..233ed35`), puis `git ls-remote` confirme `233ed35` sur la branche.
La documentation et les preuves sont livrées par le commit de documentation
suivant, poussé et vérifié séparément. Aucune fusion vers `main` ou la PR #2.

Les matrices distinguent réalisation,
preuves exécutées et limites ; une couverture de tests n'établit pas une
conformité universelle. **Cette livraison ne revendique pas une conformité
universitaire intégrale** : les réserves des scènes et de F12 restent explicites.
**S10 reste bloquant** : la dernière suite TSan complète échoue, sans suppression
des rapports. Les premiers passages ASan verts ne remplacent pas les échecs
ultérieurs ni les vérifications du correctif OpenSSL.

## Matrice F1–F12

| ID | Réalisation et preuve à consulter | Réserve de conformité |
|---|---|---|
| F1 | Ressources polymorphes, SQLite préparé, historique, désiré/observé ; `f1.resources`, `f1.store`, `api.real_engine` | Reprise du monde entier distincte de la reprise journalisée des contrôleurs. |
| F2 | CIDR maison, IPAM, groupes stateful et appairage consenti en bibliothèque ; groupes durables attachés aux VM et trafic réel via TCP, `api.demo_boundaries` et scène 1 | Pas de CRUD d'appairage complet dans l'API/console ; connexions stateful volontairement volatiles après redémarrage. |
| F3 | Deux stratégies, exclusions expliquées, quotas, priorités et préemption ; `f3.scheduler`, `f3.strategies` | La préemption est autorisée explicitement ; aucune capacité inventée. |
| F4 | Réconciliation, hystérésis/refroidissement, vagues et rollback ; `f4.*`, `api.controller_restart`, `api.real_tcp` | Journal des contrôleurs récents uniquement ; effets incertains jamais rejoués automatiquement. |
| F5 | IAM persistant, Deny prioritaire, conditions, bornes, rôles temporaires et simulateur ; `core.iam_*`, `api.console_api` | HMAC n'est pas MFA ; simulations hypothétiques à interpréter avec leurs hypothèses. |
| F6 | Graphe de privilèges, trois familles de chemins, corrections et constats ; `core.privileges` et scène 6 | Traversée hypothétique des étapes renvoyées par l'analyseur, pas d'exploitation opérationnelle ni d'élévation effective de session. |
| F7 | TCP loopback, HMAC canonique, bornes, nonces persistants, débit, idempotence ; `api.protocol`, `api.tcp`, `api.real_tcp` | Pas de TLS ; débit en mémoire ; résultat connu/audit différé distinct d'effet incertain. |
| F8 | Coffre AES-256-GCM, enveloppe par locataire, versions/rotation, IAM et audit ; `core.secrets`, `api.real_tcp` | Clés externes à conserver ; pas d'effacement de version. |
| F9 | Chaîne HMAC et tête authentifiée, anomalies, CSV protégé ; `core.audit`, `api.tcp` | Ancienne copie complète valide indétectable sans ancre externe de fraîcheur. |
| F10 | Mesures persistantes dédupliquées, quotas cumulés, paliers entiers, PDF, recalcul séparé sans `invoice` ; `core.billing`, `api.real_tcp` | Gabarit conservé dans les mesures, mais lignes facturées regroupées par métrique ; pas de transaction distribuée mesure/moteur/audit. |
| F11 | Pannes d'hôte/zone/liaison, perte/latence et charge déterministes ; `f11.chaos_generator`, `hotes.scenes`, `api.real_tcp` | Pas de vraie virtualisation ni de simulation détaillée des paquets. |
| F12 | Console premium, Model/View/proxy, QPainter, éditeur/simulateur, dashboard, services async ; `console.preview`, `console.workflows` | Table de ressources plutôt qu'arbre hiérarchique ; flux réseau non dessinés ; IAM avancé non exhaustif. Branding et animations conservés. |

## Matrice S1–S10

| ID | Preuves disponibles dans les tests | Limite |
|---|---|---|
| S1 | Signatures absentes/fausses/anciennes, rejeu et recul d'horloge refusés (`api.protocol`, `api.tcp`, Chacal) | Jetons opaques transportés sur loopback signé, non chiffré. |
| S2 | Deny/Allow/implicite, jokers, conditions et plafonds (`core.iam_policy`, `core.iam_sessions`) | Pas de preuve formelle pour tout document possible. |
| S3 | Recherche tenant-scopée avant lookup, absent/étranger uniforme, secrets/snapshots réels (`f1.store`, `api.real_tcp`) | Toute nouvelle route doit conserver ces frontières ; les anciens doubles ne prouvent pas le moteur. |
| S4 | Trois chemins sur politiques fautives et corrections (`core.privileges`) | Fixture volontairement vulnérable seulement ; aucune cible tierce. |
| S5 | Expiration, révocation et plafond du rôle assumé (`core.iam_sessions`, `api.tcp`) | Hypothèses d'horloge et configuration locale. |
| S6 | Chiffrement/AAD, altération refusée, isolation, absence de clair dans bases/journal (`core.secrets`, `api.real_tcp`) | Clair nécessaire en mémoire à la lecture autorisée, jamais une garantie d'effacement mémoire absolu. |
| S7 | Quotas cumulés et clients concurrents (`api.real_tcp`), débit/trames bornés (`api.tcp`) | Sérialisation du serveur propriétaire, pas de réservation distribuée multi-hôtes. |
| S8 | JSON/UTF-8/profondeur/taille, politiques et CIDR hostiles (`api.protocol`, `api.tcp`, `f2.cidr`) | Pas de campagne exhaustive de fuzzing revendiquée. |
| S9 | Altérations/localisation, suppression, mauvaise clé, CSV et corrélation (`core.audit`, `api.real_tcp`) | Pas d'immuabilité absolue ni de fraîcheur externe. |
| S10 | Debug, ASan/fuites, concurrence et TSan réellement exécutés : résultats ci-dessous | Non validé : diagnostics TSan non qualifiés ; fuite OpenSSL reproduite puis corrigée sur le périmètre ciblé. |

## Sept scènes et parcours de soutenance

Le CLI et le worker Laboratoire utilisent la même bibliothèque `nimbus-demo`,
les vrais services et un serveur TCP créé sur loopback. Les comptes/locataires
sont provisionnés localement avant écoute ; réseaux, VM, règles, contraintes,
simulation, correction des politiques et factures passent ensuite par
`IApiClient`. Aucune donnée du profil actif n'est effacée.

| Scène | Contrôles réellement exécutés | Réserve |
|---|---|---|
| 1 — Ouverture | Deux locataires, CIDR distincts, IP sans collision, groupes persistants attachés aux VM, refus par défaut, entrée puis retour stateful, snapshots et audit | Provisionnement des locataires hors TCP ; topologie de la fixture montrée en preuve, pas substituée à la page Topologie active. |
| 2 — Premiers clients | Deux clients TCP concurrents, création par locataire, aperçu expliqué et anti-affinité appliquée, refus capacité/quota sans nouvel effet | Effets serveur sérialisés ; gabarit/contrainte prédéfinis, pas sélection interactive du jury. |
| 3 — Panne/réparation | VM prioritaire sans zone imposée, hôte indisponible et replacement, retour de l'hôte puis panne de zone, réparation hors zone morte, désiré préservé | Hôte choisi par la fixture ; les contraintes de zone des autres VM ne sont pas violées pour fabriquer un succès. |
| 4 — Pic de charge | Montée/descente, minimum stable, vague malsaine, rollback automatique vers v1 | Horloge simulée, aucune charge système ou ressource cloud réelle. |
| 5 — Laboratoire local | Refus de rejeu/signature fautive/expiration, absent et étranger uniformes, énumération et alerte corrélée à loopback | Requêtes fixes contre la fixture autorisée, pas de cible externe ; pas d'orchestration offensive générale. |
| 6 — Privilèges | Trois familles distinctes, étapes/politiques/correction renvoyées par le graphe, simulateur avant/après, correction réelle, zéro chemin restant | Simulation hypothétique explicite ; l'exploitation effective décrite dans la scène originale n'est pas revendiquée. |
| 7 — Facture/preuve | Usage réel non nul, égalité recalcul indépendant, copie d'événements réels valide puis ligne 2 falsifiée et localisée, original intact | Copie reconstruite, pas falsification du journal de la session active ; pas d'ancre externe de fraîcheur. |

La chaîne partage une région. Chaque lancement individuel prépare ses propres
prérequis ; une nouvelle invocation est la réinitialisation sûre des seules
données temporaires de démonstration. Les clés/nonces/identités IAM et ports
restent aléatoires : `--summary` compare les résultats des contrôles, pas les
octets des transcripts d'authentification.
L'ordre réel des arrivées concurrentes fait également partie des entrées du
placement ; une égalité des résumés ne démontre pas l'identité de tous les
placements d'une course TCP.

```sh
./build-final-debug/demonstration/nimbus-demonstration --scene 1 --seed 20261209
./build-final-debug/demonstration/nimbus-demonstration --scene all --seed 20261209
./build-final-debug/demonstration/nimbus-demonstration --scene all --seed 20261209 --summary
python3 scripts/verify-host-restart.py --binary build-final-debug/nimbus-api/nimbus-api-server
```

Remplacer `1` par n'importe quelle scène `1..7`. Dans la console, ouvrir
**Laboratoire → Parcours de soutenance** ; choisir scène/graine puis **Lancer**.
Les résultats métier réels déterminent les états « Réussite »/« Échec ».
Les preuves détaillées sont accessibles en infobulle, sans clés ni jetons.

## Commandes et résultats

Environnement : Linux x86_64, GCC 14.2, CMake 3.31.6, Qt 6.8.2,
OpenSSL 3.5.10. Journaux de travail :
`/tmp/opencode/nimbus-final-evidence/`.

```sh
cmake -S . -B build-release-clean -DCMAKE_BUILD_TYPE=Debug -DNIMBUS_WERROR=ON -DNIMBUS_BUILD_TESTS=ON
cmake --build build-release-clean -j3
cmake -S . -B build-final-debug -DCMAKE_BUILD_TYPE=Debug -DNIMBUS_WERROR=ON -DNIMBUS_BUILD_TESTS=ON
cmake --build build-final-debug -j2
QT_QPA_PLATFORM=offscreen ctest --test-dir build-final-debug --output-on-failure
cmake --preset asan -B build-final-asan -DNIMBUS_WERROR=ON
cmake --build build-final-asan -j2
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 QT_QPA_PLATFORM=offscreen \
  ctest --test-dir build-final-asan --output-on-failure
cmake --preset tsan -B build-final-tsan -DNIMBUS_WERROR=ON
cmake --build build-final-tsan -j2
TSAN_OPTIONS=halt_on_error=1 QT_QPA_PLATFORM=offscreen \
  ctest --test-dir build-final-tsan --output-on-failure
```

| Contrôle | Résultat final | Preuve versionnée |
|---|---|---|
| Dossier initialement vierge (`build-release-clean`), puis reconstruction du dernier état | sorties 0, 150 entrées de compilation portant toutes `-Wall -Wextra -Werror`, aucun `warning:`/`error:` | [configuration](evidence/final/clean-config.log), [compilation initiale](evidence/final/clean-build.log), [contrôle des drapeaux](evidence/final/clean-flags-check.txt), [reconstruction](evidence/final/cleanup-clean-build.log) |
| Dernier CTest Debug complet, avant nettoyage OpenSSL | **44/44**, sortie 0, **134,46 s** | [journal complet](evidence/final/debug-ctest.log) |
| Configuration ASan et compilation du dernier état | configuration et build sorties 0, reconstruction incrémentale sans `warning:`/`error:` ; l'unique dossier créé vierge et compilé intégralement (150 commandes) est le Debug ci-dessus | [configuration](evidence/final/asan-config.log), [compilation](evidence/final/asan-build.log) |
| Dernier ASan complet, avant nettoyage OpenSSL | **40/44**, sortie **8**, **569,43 s** ; fuites dans chaîne/scènes 2, 4, 6 | [journal complet](evidence/final/asan-ctest.log) |
| Dernier TSan complet | **31/44**, sortie **8**, **114,17 s**, 13 tests en échec | [journal complet](evidence/final/tsan-ctest.log) |
| Après correctif OpenSSL : périmètre modifié Debug | **10/10**, sortie 0, **86,73 s** | [contrôle ciblé](evidence/final/cleanup-debug-tests.log) |
| Après correctif OpenSSL : périmètre modifié ASan/fuites | **10/10**, sortie 0, **170,80 s**, puis scène 6 répétée trois fois avec piles profondes : sorties 0 | [contrôle ciblé](evidence/final/cleanup-asan-tests.log), [statuts](evidence/final/crypto-cleanup-status.txt) |
| TSan après correctif : scène 1 | **0/1**, sortie **8**, **0,26 s** ; diagnostic de transfert de `port` persistant | [contrôle ciblé](evidence/final/cleanup-tsan-test.log) |
| Sept scènes séparées et chaîne | Après correctif, les huit tests de démonstration passent en Debug et ASan/fuites, avec les deux tests GUI ; les échecs complets précédents restent conservés | Journaux ciblés et complets, sans inventer une nouvelle suite globale |
| GUI | `console.preview` et `console.workflows` inclus et réussis ; widgets/TCP réels, fermeture pendant une chaîne | Journaux CTest et captures |
| Hors Internet + arrêt brutal | Sept scènes puis hôte autonome, **sortie globale 0**, dans un namespace avec seulement loopback | [journal](evidence/final/offline-and-restart.log) |

Les 35 tests préexistants sont conservés. Neuf entrées CTest sont ajoutées :
`api.demo_boundaries`, `demonstration.all` et les sept scènes individuelles.
Les timings comprennent la contention de compilation/validation sur cette
machine ; ce ne sont pas des mesures de performance d'un déploiement cloud.
Qt et OpenSSL sont les bibliothèques système de cette machine : aucune
reconstruction instrumentée complète de ces dépendances n'est revendiquée.

### Diagnostic mémoire et concurrence

La répétition ASan détaillée avec
`detect_leaks=1:halt_on_error=1:fast_unwind_on_malloc=0:malloc_context_size=50`
a reproduit **6 657 octets dans 43 allocations**. La pile remonte à
`EVP_RAND_CTX_new → RAND_bytes_ex → api::randomNonce → Local`, dans le thread
serveur du harnais. Le correctif ajoute un garde RAII
`CryptoThreadScope` appelant `OPENSSL_thread_stop()` dans les threads propriétaires,
après destruction des objets cryptographiques : worker serveur, clients async,
thread CLI et worker GUI. Aucun `OPENSSL_cleanup()` global, aucune suppression
LSan, aucun changement de générateur vers une source prévisible.
Les vérifications ciblées post-correctif sont consignées séparément.
Elles couvrent les huit tests de démonstration et les deux tests console, seuls
consommateurs modifiés. Les 34 autres tests n'ont pas été supprimés ni altérés
par ce correctif. **Les suites complètes Debug/ASan/TSan n'ont pas été relancées
après ce dernier correctif** : les résultats complets précédents et les
résultats ciblés ne sont pas fusionnés artificiellement en un nouveau 44/44.

Commandes post-correctif (compilations sorties 0, sans diagnostic compilateur) :

```sh
cmake --build build-final-debug -j2
QT_QPA_PLATFORM=offscreen ctest --test-dir build-final-debug -R '^(demonstration\.|console\.)' --output-on-failure
cmake --build build-final-asan -j2
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 QT_QPA_PLATFORM=offscreen \
  ctest --test-dir build-final-asan -R '^(demonstration\.|console\.)' --output-on-failure
cmake --build build-final-tsan -j2
TSAN_OPTIONS=halt_on_error=1 QT_QPA_PLATFORM=offscreen \
  ctest --test-dir build-final-tsan -R '^demonstration.scene-1$' --output-on-failure
cmake --build build-release-clean -j2
```

La compilation vierge précédente a été complétée par cette reconstruction des
consommateurs du garde, sortie 0, sans avertissement. Aucun autre fichier de
code n'a changé ensuite.

TSan signale les échanges de champs/captures via
`Qt::BlockingQueuedConnection` dans les fixtures API, GUI et Runner ; le Qt
système est non instrumenté. Il signale aussi allocation/libération dans un
worker QtGui non symbolisé. Cela ne suffit **ni à démontrer des courses réelles
dans tous ces chemins, ni à les déclarer faux positifs**. Les 13 tests concernés
sont `api.tcp`, `api.real_tcp`, `api.console_api`, les huit `demonstration.*`,
`console.preview`, `console.workflows`.

Prochaine étape S10 : qualifier les transferts avec une synchronisation C++
explicitement observable par TSan et analyser QtGui avec symboles/dépendances
instrumentées. Ne pas retirer les tests ni ajouter de suppression globale pour
afficher un succès.

La sonde C++17 `std::thread` compilée avec `-fsanitize=thread -Werror`
a été exécutée avec sortie 0. Ce résultat ne remplace pas les tests Nimbus.
La première construction TSan a été interrompue par le délai d'exécution
(143), pas par un diagnostic du compilateur ; elle n'est pas une validation.
Une panique de l'outil de délégation n'avait pas arrêté les builds effectivement
lancés : leurs résultats ont été récupérés, sans les doubler. Le premier essai
du vérificateur de redémarrage était prématuré (binaire absent), puis une erreur
du script (`Path.open(opener=...)`) a été corrigée. Seule sa réexécution réussie
après correction est retenue comme preuve.

### Incident de rejeu conservé

Après le premier passage 44/44, un `--summary` de graine `20261209` a renvoyé
un échec en scène 7 (67 preuves), puis le suivant a réussi. Ce premier échec
est conservé dans [le résumé original](evidence/final/replay-initial-failure.log) :
il n'est pas annulé par les tests verts. Cinq chaînes détaillées supplémentaires
ont toutes réussi sans reproduire l'incident. Le résumé seul ne permet pas de
distinguer erreur de transport, copie ou vérification ; aucune cause
cryptographique n'a été démontrée.

Le dernier état ajoute une clé indépendante par compte de fixture, contrôle
qu'une seule ligne a réellement été altérée et rapporte séparément le statut
du journal original. Le délai RPC de démonstration reste borné à 30 s, sans
retry ni réponse synthétique ; les tests de chaîne/GUI disposent de 300 s pour
l'instrumentation. Ces délais ne changent aucune assertion métier et ne
constituent pas à eux seuls une preuve de résolution de l'incident. Les trois
configurations et les deux résumés sont rejoués après ces changements.
Sur le dernier état avant nettoyage OpenSSL, les deux résumés sont identiques
(`cmp`, sortie 0), les sept parcours passent également avec la graine `42`.
Le premier incident reste conservé et sa cause exacte n'est pas affirmée.

## Persistance, concurrence et cohérence

- Connexions SQLite confinées à leur thread ; serveur et mutations sérialisés
  dans leur worker propriétaire, clients TCP concurrents indépendants.
- Nonces, clés d'idempotence et résultats persistants. Réutiliser une clé avec
  une autre demande est un conflit ; un retry autorisé ne doit pas doubler l'effet.
- Un effet incertain (`api_commands.state0`) reste en quarantaine. Une erreur
  d'audit après mutation ne signifie pas rollback.
- Rejeu F4 sur horloge et bande d'identifiants privées ; pas de nouvelle mesure
  au seul rejeu, pas de rejeu universel du monde.
- **Aucune atomicité distribuée** moteur/IAM/API/audit/coffre/facturation,
  aucune livraison d'audit « exactement une fois ».

## Hors connexion et captures

Assets embarqués ; sockets d'exécution orientées vers `LocalHost`.
Aucun appel de commande système pour créer les ressources cloud.
L'installation des dépendances est une étape préalable distincte de l'exécution.

`unshare -n true` seul exigeait un privilège absent (sortie 1).
L'alternative non privilégiée **`unshare -Urn` fonctionne** : namespace utilisateur
et réseau neuf, interface `lo` seule activée, aucune route externe.
La chaîne des sept scènes y a réellement réussi. Le contrôle d'hôte autonome
SIGKILL/redémarrage y a également réussi, sortie globale 0.
Le parcours GUI ciblé a ensuite réussi dans un namespace neuf :

```sh
unshare -Urn sh -c 'ip link set lo up &&
  QT_QPA_PLATFORM=offscreen ./build-final-debug/nimbus-console/test-console-workflows laboratoryDemonstrationRunner'
```

Résultat : **3 slots QtTest réussis** (init/parcours/cleanup), zéro échec,
sortie 0, 1,562 s. L'avertissement `propagateSizeHints` provient du plugin
hors écran, pas du compilateur ni d'une erreur métier.
La répétition physique sur la machine
finale reste distincte de cette preuve d'exécution sans accès Internet.

Les captures Qt hors écran ne prouvent ni un écran physique, ni la haute densité,
ni la disponibilité de la seconde machine de secours.

## Exigences transversales et livraison universitaire

- C++17, `-Wall -Wextra -Werror`, RAII ; hiérarchies ressources et stratégies
  avec destructeurs virtuels ; templates maison `Result<T>` et `StrongId`.
- Qt Widgets/Network/Sql, signaux avec contexte, workers, QTimer, QSettings,
  modèles/proxies, QPainter et dialogues personnalisés existants.
- Argent entier ; graine métier reproductible distincte des clés/nonces
  cryptographiques, qui ne doivent pas devenir prévisibles pour une capture.
- Aucun test existant ne doit être retiré pour rendre la suite positive.
- Rapport relié/PDF, PowerPoint, archive reproductible, troisième membre et sa
  contribution réelle, seconde machine et répétition physique : non établis
  par cette livraison de code. Ne pas inventer ces livrables.
- Déclarer l'aide à la programmation/rédaction par IA dans le rapport ; chaque
  membre doit pouvoir défendre l'ensemble de l'architecture.

## Procédure de démonstration

1. Installer et compiler avant la déconnexion ; conserver les clés du profil
   privé et une sauvegarde cohérente, jamais dans Git.
2. Démarrer la console et l'API avec `python3 scripts/run-preview.py`.
3. Présenter la session active, son locataire et ses limites d'autorisation.
4. Ouvrir Laboratoire ; distinguer fixture de soutenance et données persistantes
   de la session. Choisir graine et scène, puis dérouler les sept scènes.
5. Montrer les entrées, décisions, états et preuves, pas seulement une pastille.
   Une limite ou un contrôle en échec est un résultat à expliquer, pas à masquer.
6. Rejouer individuellement les scènes utiles aux questions du jury. Ne jamais
   altérer le journal de la session active pour la preuve d'intégrité.
7. Prévoir 10 min d'oral, 20 min de simulation, 15 min de questions.
