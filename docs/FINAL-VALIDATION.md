# Validation finale — Nimbus

> **Livraison finale (PR #3)** : le freeze ci-dessous (`b8a3a04`, sur
> `feat/security-console`) a été fusionné dans `main` par la PR #3
> (merge `62b091c`, 43 commits, aucun conflit). Le code audité reste
> `b8a3a04`; la tête `62b091c` ajoute six commits documentaires de
> correction. Les mentions « `main` distant reste à `1e555e9` » ci-dessous
> datent du freeze et sont conservées comme historique.

**Release freeze du 10 décembre 2026**, sur `feat/security-console`.
La PR #2 de Steve (support Windows/MinGW + dossier de défense
`docs/soutenance/`) est **fusionnée** dans cette branche au commit de merge
`46247b0` (via `7671aa2`), puis les documents de soutenance `2a59f24`.
Le code du freeze est `b8a3a04ff27299ff5580312af51f4bcc7aca9b6f`
(par-dessus `46247b0`/`2a59f24`) ; ce commit de documentation le suit.
`main` distant reste à `1e555e9` : aucune fusion vers `main` dans ce lot.
Le cahier source a été relu intégralement : extraction fraîche du PDF
comparée au texte local par `cmp` (sortie 0). Le PDF n'est pas redistribué.

Les matrices distinguent réalisation, preuves exécutées et limites ; une
couverture de tests n'établit pas une conformité universelle. **Cette
livraison ne revendique pas une conformité universitaire intégrale.**
**S10 reste bloquant** : la suite TSan complète du freeze échoue sur
6 tests (38/44), sans suppression des rapports et **sans qualifier ces
diagnostics de faux positifs** (voir « Diagnostic mémoire et concurrence »).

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
| F10 | Mesures persistantes dédupliquées, quotas cumulés, paliers entiers **par gabarit** (seuils globaux, unités entières revendiquées par gabarit en ordre lexicographique déterministe), PDF, recalcul séparé sans `invoice` ; `core.billing` (`invoiceGroupsByTemplateWithoutChangingTotals`), `api.real_tcp` | Pas de transaction distribuée mesure/moteur/audit ; le détail par gabarit est une ventilation de présentation, les totaux `subtotal`/`tax`/`total` sont inchangés. |
| F11 | Pannes d'hôte/zone/liaison, perte/latence et charge déterministes ; `f11.chaos_generator`, `hotes.scenes`, `api.real_tcp` | Pas de vraie virtualisation ni de simulation détaillée des paquets. |
| F12 | Console premium, Model/View/proxy, QPainter, éditeur/simulateur, dashboard, services async ; **arbre Locataire→Projet→Type→Ressource** (`PagesResources::rebuildTree`, filtré par `ResourceFilter::accepts`) basculable avec le tableau ; **topologie zones/hôtes/réseaux/groupes/liens VM→hôte, VM→groupe, réseau→VM et flux évalués persistés** (`api_flows`, `/snapshot` `nodes`/`links`/`flows`) ; animation `pulse` des réparations ; assistant de règle structurée IAM ; `console.preview`, `console.workflows` | L'arbre est un `QStandardItemModel` reconstruit côté page (pas un proxy sur le modèle tableau) ; l'éditeur IAM reste un document JSON validé, l'assistant y insère une règle sans l'écraser ; branding/design system conservés. |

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
| S10 | Debug et ASan/fuites complets du freeze réussis ; TSan complet exécuté : **38/44**, 6 échecs (`contracts.clock`, `api.tcp`, `api.real_tcp`, `api.console_api`, `console.preview`, `console.workflows`), sortie 8 | **Non validé** : diagnostics non qualifiés (ni courses démontrées dans le code projet, ni faux positifs démontrés) ; fuite OpenSSL antérieure corrigée par `CryptoThreadScope` (`233ed35`) et non reproduite sous ASan au freeze. |

## Sept scènes et parcours de soutenance

Le CLI et le worker Laboratoire utilisent la même bibliothèque `nimbus-demo`,
les vrais services et un serveur TCP créé sur loopback. Les comptes/locataires
sont provisionnés localement avant écoute ; réseaux, VM, règles, contraintes,
simulation, correction des politiques et factures passent ensuite par
`IApiClient`. Aucune donnée du profil actif n'est effacée.

| Scène | Contrôles réellement exécutés | Réserve |
|---|---|---|
| 1 — Ouverture | Deux locataires, CIDR distincts, IP sans collision, groupes persistants attachés aux VM, refus par défaut, entrée puis retour stateful, snapshots et audit | Provisionnement des locataires hors TCP ; topologie de la fixture montrée en preuve, pas substituée à la page Topologie active. |
| 2 — Premiers clients | Deux clients TCP concurrents, création par locataire, aperçu expliqué et anti-affinité appliquée, refus capacité/quota sans nouvel effet ; gabarit jury via `--flavor`/champ Laboratoire appliqué aux créations (`evidence` « Jury-selected flavor ») | Effets serveur sérialisés ; la contrainte d'anti-affinité reste fixée par la fixture. |
| 3 — Panne/réparation | VM prioritaire sans zone imposée, hôte indisponible et replacement, retour de l'hôte puis panne de zone, réparation hors zone morte, désiré préservé ; hôte jury via `--fault-host`/champ Laboratoire : l'évidence « Jury-selected fault host » exige `requested == hôte réel de la VM`, sinon la scène échoue explicitement (aucune cible automatique substituée en silence) | Sans paramètre, l'hôte est choisi automatiquement ; les contraintes de zone des autres VM ne sont pas violées pour fabriquer un succès. |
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
./build-freeze-debug/demonstration/nimbus-demonstration --scene 1 --seed 20261209
./build-freeze-debug/demonstration/nimbus-demonstration --scene 1 --seed 20261209 --flavor jury-100m-128MiB
./build-freeze-debug/demonstration/nimbus-demonstration --scene 3 --seed 20261209 --fault-host <hôte-réel-de-la-vm>
./build-freeze-debug/demonstration/nimbus-demonstration --scene all --seed 20261209 --summary
python3 scripts/verify-host-restart.py --binary build-freeze-debug/nimbus-api/nimbus-api-server
```

Remplacer `1` par n'importe quelle scène `1..7`. Dans la console, ouvrir
**Laboratoire → Parcours de soutenance** ; choisir scène/graine puis **Lancer**.
Les résultats métier réels déterminent les états « Réussite »/« Échec ».
Les preuves détaillées sont accessibles en infobulle, sans clés ni jetons.

## Commandes et résultats

Environnement du freeze : Linux x86_64, GCC 14.2, CMake 3.31.6, Qt 6.8.2, OpenSSL 3.5.10 (bibliothèques système, non reconstruites avec instrumentation).

```sh
# Dossiers vierges du freeze (mêmes drapeaux que les presets asan/tsan)
cmake -S . -B build-freeze-debug -DCMAKE_BUILD_TYPE=Debug -DNIMBUS_WERROR=ON -DNIMBUS_BUILD_TESTS=ON
cmake --build build-freeze-debug -j"$(nproc)"
QT_QPA_PLATFORM=offscreen ctest --test-dir build-freeze-debug --output-on-failure
cmake -S . -B build-freeze-asan -DCMAKE_BUILD_TYPE=Debug -DNIMBUS_WERROR=ON -DNIMBUS_BUILD_TESTS=ON \
  -DCMAKE_CXX_FLAGS="-fsanitize=address -fno-omit-frame-pointer -fno-sanitize-recover=all" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address"
cmake --build build-freeze-asan -j"$(nproc)"
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 QT_QPA_PLATFORM=offscreen \
  ctest --test-dir build-freeze-asan --output-on-failure
cmake -S . -B build-freeze-tsan -DCMAKE_BUILD_TYPE=Debug -DNIMBUS_WERROR=ON -DNIMBUS_BUILD_TESTS=ON \
  -DCMAKE_CXX_FLAGS="-fsanitize=thread -fno-omit-frame-pointer" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=thread"
cmake --build build-freeze-tsan -j"$(nproc)"
QT_QPA_PLATFORM=offscreen ctest --test-dir build-freeze-tsan --output-on-failure
# Sept scènes + hôte autonome, séparément puis enchaînées
./build-freeze-debug/demonstration/nimbus-demonstration --scene all --seed 20261209 --summary
./build-freeze-debug/hotes/hotes --scene all --seed 20261209
python3 scripts/verify-host-restart.py --binary build-freeze-debug/nimbus-api/nimbus-api-server
# Hors connexion : namespace réseau, seul loopback relevé
unshare -Urn sh -c 'ip link set lo up; ./build-freeze-debug/demonstration/nimbus-demonstration --scene all --seed 20261209 --summary'
```

| Contrôle | Résultat du freeze (code `b8a3a04` sur `46247b0`) |
|---|---|
| Build Debug vierge (`build-freeze-debug`) | sortie 0, aucun `warning:`/`error:` sous `-Wall -Wextra -Werror` |
| CTest Debug complet | **44/44**, sortie 0 |
| Build ASan vierge (`build-freeze-asan`) | sortie 0, aucun `warning:`/`error:` |
| CTest ASan complet (`detect_leaks=1:halt_on_error=1`) | **44/44**, sortie 0 |
| Ensemble découvert | **44 tests dans les trois configurations**, même liste (`ctest -N`) |
| Build TSan vierge (`build-freeze-tsan`) | sortie 0, aucun `warning:`/`error:` |
| CTest TSan complet | **38/44**, sortie **8**, **6 échecs** : `contracts.clock`, `api.tcp`, `api.real_tcp`, `api.console_api`, `console.preview`, `console.workflows` |
| Sept scènes séparées `--scene 1..7` et chaîne `--scene all` (graine 20261209) | toutes sortie 0 ; chaîne : 54+25+24+47+33+16+72 contrôles, 0 limitation |
| `hotes --scene all` | sortie 0 |
| Hors Internet (`unshare -Urn`, `ip link set lo up`) | chaîne des sept scènes sortie 0, loopback seul |
| SIGKILL/redémarrage hôte autonome | sortie 0 : mutation acquittée, mêmes identifiants/tick/facture, retry sans double effet |
| Console graphique | lancement hors écran maintenu en vie jusqu'au timeout de contrôle ; `console.preview` vert en Debug/ASan (rouge en TSan, voir S10) |

Historique conservé (avant le freeze, ne pas confondre avec les résultats
ci-dessus) : Debug 44/44 (134,46 s), ASan 40/44 puis correctif OpenSSL ciblé
10/10, TSan 31/44/13 échecs — journaux dans `evidence/final/`.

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
**État au freeze.** Depuis ce correctif, les transferts de fixtures ont été
rendus observables par TSan (`std::promise`/`std::future` + mailbox protégée
par mutex dans le Runner et les fixtures TCP/console ; suppression différée
du thread d'authentification de la console). Les suites complètes du freeze
ont été **relancées depuis des dossiers vierges** : Debug 44/44 et ASan
44/44 (sortie 0), TSan 38/44 (sortie 8, 6 échecs). Les huit tests
`demonstration.*` passent désormais sous TSan ; ils faisaient partie des
13 échecs de l'historique.

Au freeze, aucun `SUMMARY` TSan ne pointe dans un fichier source du projet :
les résumés se situent dans `libglib` (eventfd/close), `libQt6Core`
(`QWaitCondition`, `QArrayData::reallocateUnaligned`) et l'intercepteur
`operator delete`. **Cela ne suffit pas à les déclarer faux positifs** :
les piles traversent le cycle de vie des threads déclenché par le code du
projet et les harnais (`QThread::create`, threads poolés de la console, thread
« QtTest Watchdog » pour `contracts.clock`). Ni courses réelles dans le code
projet ni faux positifs ne sont démontrés ; S10 reste bloquant et aucun
diagnostic n'est masqué par une suppression.

Prochaine étape S10 : analyser ces cycles de vie avec des symboles Qt et/ou
des dépendances instrumentées, sans retirer les tests ni ajouter de
suppression globale pour afficher un succès.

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
