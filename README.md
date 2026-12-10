# Nimbus — Le Nuage de Calavi

Plan de contrôle pédagogique d’Harmattan Cloud : ressources entièrement simulées, exécution locale et démonstration hors ligne. Aucun hyperviseur, conteneur réel ou service tiers n’est appelé.

> **Moteur réel relié à l'API locale, IAM, audit, coffre, analyseur et facturation.** Console premium, marque et animations intégralement locales ; échanges via `IApiClient` et TCP signé. La reprise journalisée des contrôleurs est implémentée, sans transaction distribuée ni reprise automatique des effets incertains. État de livraison, preuves et limites : [validation finale](docs/FINAL-VALIDATION.md), [intégration](docs/INTEGRATION-ENGINE.md) et [progression](docs/PROGRESS-NEL.md).

**Release universitaire non certifiée : S10 reste bloquant.** Le freeze
(`b8a3a04`, sur le merge de la PR #2 `46247b0`) a été fusionné dans `main`
par la PR #3 (merge `62b091c`). Au freeze :
Debug 44/44 et ASan 44/44 depuis des dossiers vierges, TSan 38/44 (6 échecs
conservés, ni courses projet ni faux positifs démontrés). Les parcours métier
et le build strict ne remplacent pas une validation mémoire/concurrence
complète ; les diagnostics et résultats négatifs restent publiés dans le rapport.

## Démarrage rapide — soutenance

Membres du groupe : EDRJOSSE Steve, DOVENON Jerry et TOLOFON Nelkaël (noms fournis par le groupe).
Les contributions techniques attestées et les limites sont décrites dans [CONTRIBUTIONS](docs/CONTRIBUTIONS.md).

Sur Linux, après installation des dépendances ci-dessous, depuis une session graphique :

```sh
git clone https://github.com/neltolofon-dot/LE_NUAGE.git
cd LE_NUAGE
cmake --preset debug -DNIMBUS_WERROR=ON
cmake --build --preset debug -j2
QT_QPA_PLATFORM=offscreen ctest --preset debug
python3 scripts/run-preview.py
```

Le lanceur démarre le serveur local et la console avec un profil privé de démonstration. Cliquer sur « Se connecter » puis ouvrir **Laboratoire → Parcours de soutenance**. Aucun service cloud externe n'est nécessaire après installation des dépendances.

- [Installation et secours hors ligne](docs/INSTALLATION-JURY.md)
- [Guide des sept scènes](docs/DEMO-JURY.md)
- [Validation finale et réserves](docs/FINAL-VALIDATION.md)
- [Rapport technique](docs/RAPPORT-PROJET.md)
- [Procédure de soutenance](docs/SOUTENANCE.md)

Le code fonctionnel validé au freeze est `b8a3a04`, fusionné dans `main` par la PR #3 (`62b091c`) ; les commits de documentation ultérieurs ne sont pas de nouveaux résultats de tests. La conformité intégrale n'est pas revendiquée (S10 non validé).

## Dépendances

C++17, GCC ou Clang, Make, Git, CMake ≥ 3.21 pour les presets version 3 (minimum du projet : 3.20), Qt 6 Core/Widgets/Network/Sql/Test, pilote SQLite QtSql, OpenSSL de développement.

Sur la machine de développement, les dépendances sont désormais installées **de façon durable** (CMake 3.31.6, Qt 6.8.2 Core/Widgets/Network/Sql/Test avec fichiers CMake, OpenSSL 3.5.10, GCC 14.2) : aucune variable d’environnement n’est nécessaire.

```sh
cmake --version
ls /usr/lib/x86_64-linux-gnu/cmake/Qt6/Qt6Config.cmake
```

Sur une machine vierge sans droits administrateur, un repli local existe (Internet requis une seule fois, aucun `sudo`) :

```sh
bash scripts/setup-local-deps.sh
source scripts/env.sh
```

Le script télécharge Qt et CMake dans un préfixe temporaire et crée des liens vers les bibliothèques d’exécution déjà présentes. Il ne remplace pas une installation système et n’installe pas toutes les dépendances transitives d’une Debian vierge. Adapter les préfixes via `NIMBUS_DEPS_PREFIX`, `NIMBUS_DEPS_WORK`, `NIMBUS_CMAKE_VENV` et l’architecture via `ARCH`. Avec `sudo`, l’équivalent durable est `sudo apt install git python3 build-essential cmake qt6-base-dev libqt6sql6-sqlite qt6-svg-dev libssl-dev`.

Sous Windows, utiliser un environnement MinGW-w64 cohérent (GCC, CMake, Ninja, Qt6 et OpenSSL, sans mélange d’ABI MSVC et MinGW), avec le preset `windows-debug`. Steve a vérifié 30/30 tests sur son état antérieur ; la version intégrée reste à revalider sous Windows. Voir [docs/INSTALL-WINDOWS.md](docs/INSTALL-WINDOWS.md). L'aperçu Windows est réservé aux données fictives et exige la confirmation explicite d'une ACL privée ; aucune validation automatique des ACL NTFS n'est revendiquée.

## Construire depuis un dossier vierge

Récupérer le dépôt partagé, puis se placer à sa racine (sans réutiliser de cache CMake) :

```sh
cmake --preset debug
cmake --build --preset debug -j4
ctest --test-dir build-debug --output-on-failure
```

Les composants ci-dessous peuvent être lancés séparément après configuration de leurs profils privés (voir plus bas). Pour la soutenance, privilégier le lanceur graphique documenté ci-dessous :

```sh
./build-debug/nimbus-api/nimbus-api-server
./build-debug/hotes/hotes
./build-debug/chacal/chacal
./build-debug/nimbus-console/nimbus-console
```

`hotes` exécute les quatre scènes du moteur :

```sh
./build-debug/hotes/hotes --scene all --seed 20261209
```

Les sept parcours intégrés, sur serveur TCP et services réels :

```sh
./build-debug/demonstration/nimbus-demonstration --scene all --seed 20261209
./build-debug/demonstration/nimbus-demonstration --scene 3 --seed 20261209
```

Ils sont aussi accessibles dans **Laboratoire → Parcours de soutenance**.
Chaque lancement utilise une fixture privée temporaire, distincte de la session
active ; la chaîne complète conserve une même région. Un nouveau lancement
réinitialise uniquement cette fixture, jamais le profil persistant.
Le gabarit et l'hôte de panne sont paramétrables ; la contrainte d'anti-affinité reste fixée par la fixture. Un hôte demandé qui n'héberge pas la VM entraîne un échec explicite. Voir [validation finale](docs/FINAL-VALIDATION.md).

`chacal` est un outil de scénarios autorisés exclusivement locaux
([guide](docs/CHACAL.md)). La console premium propose ressources, topologie,
identités/politiques, audit, secrets, facturation et Laboratoire ; elle nécessite
une session graphique. Les limites de conformité ne sont pas masquées par
la présentation visuelle.

### Voir l'avancement dans la console

Depuis un terminal de la session graphique :

```sh
python3 scripts/run-preview.py
```

Le lanceur compile les deux exécutables, génère une fois des clés CSPRNG dans
un profil privé hors dépôt (`~/.local/state/nimbus-preview` ou
`$XDG_STATE_HOME/nimbus-preview`), provisionne explicitement un compte de
démonstration et démarre l'API réelle puis la console. Cliquer **Se connecter** :
les données sont chargées par TCP signé, sans accès direct à SQLite. Fermer la
console arrête le serveur lancé par ce script. Les données restent dans le
profil ; aucune clé existante n'est régénérée silencieusement.

Le port par défaut est 4545 (`NIMBUS_PREVIEW_PORT` pour en choisir un autre).
Le secret est masqué et n'est pas affiché dans le terminal ou dans le chat.

Le serveur exige `NIMBUS_STATE_DIR` (dossier existant privé, mode 0700) et
`NIMBUS_KEY_FILE` (fichier privé mode 0600, hors dépôt). Le fichier JSON contient
exactement `keyId`, `actor` (identifiant public IAM) et `secretHex` (32 octets
générés par CSPRNG, encodés en hexadécimal minuscule). Ne jamais commiter ce
fichier ni afficher sa clé. Le port se configure avec `NIMBUS_PORT` (4545 par
défaut) ; écoute exclusivement sur `127.0.0.1`.

L'hôte exige aussi `NIMBUS_AUDIT_KEY_FILE` : fichier indépendant mode 0600,
détenu par le même utilisateur, contenant 32 octets aléatoires bruts ou leur
encodage hexadécimal exact de 64 caractères, sans retour à la ligne. Cette clé
ne doit être ni réutilisée comme clé de compte, ni remplacée pour masquer un
journal corrompu.

`NIMBUS_VAULT_KEY_FILE` suit les mêmes règles et doit être indépendante des deux
autres clés. Conserver la clé originale : sa perte ne se répare pas en générant
une nouvelle clé pour une base de secrets existante.

Le provisionnement local explicite `NIMBUS_BOOTSTRAP=1` crée un compte et affiche
uniquement son identifiant public à reporter dans le fichier ; désactiver ensuite
cette option. Le nouveau compte local ne reçoit que `nimbus:audit:read` sur son
locataire ; les autres permissions restent provisionnées par IAM, jamais par
une identité déclarée dans une requête client. Le lanceur active explicitement
`NIMBUS_DEMO=1` : politique de démonstration du locataire (dont écriture des
politiques), opérateur de simulation local et réseau/deux VM persistants.
Ne pas employer ce profil comme configuration de production. L'hôte injecte le
moteur, IAM, F9, F6, F8 et F10 réels. Les anciens tests avec doubles restent
distincts des nouveaux tests TCP réels. L'horloge de sécurité n'avance pas avec
les ticks simulés.

Sanitizers, séparément avec un compilateur compatible :

```sh
cmake --preset asan
cmake --build --preset asan
ctest --preset asan
cmake --preset tsan
cmake --build --preset tsan
ctest --preset tsan
```

### Historique de validation

Ces résultats concernent les lots anciens, pas la livraison courante.
Les commandes et résultats finaux font autorité dans
[FINAL-VALIDATION.md](docs/FINAL-VALIDATION.md).

Sur le socle : `cmake --preset asan` + build + `ctest --preset asan` →
**6/6 tests réussis** avec `ASAN_OPTIONS=detect_leaks=1`. À cette étape,
TSan avait seulement été configuré, pas exécuté.

Après F7 : **11/11 Debug** depuis un dossier vierge avec `NIMBUS_WERROR=ON`,
et **11/11 ASan** avec détection des fuites ; sorties 0. Logs et limites dans
`docs/PROGRESS-NEL.md`. TSan n'avait pas encore été exécuté pour ce lot.

Après F9 et l'aperçu console : **13/13 Debug** en `-Werror` et **13/13 ASan**
avec détection des fuites, sorties 0. Le test de console est exécuté hors écran ;
le lancement interactif utilise la session graphique.

Après intégration du moteur : **26/26 Debug et 26/26 ASan**, plus les quatre
scènes `hotes` (98 contrôles) en Debug et ASan ; sorties 0, zéro avertissement.

## Collaboration et documentation

Le socle historique est `1ba85bd5fcbe07d498904d215e57f595ca220b38`.
`main` a ensuite avancé à `1e555e9` (fusion de la PR moteur de Steve), puis la
branche sécurité et le moteur ont été intégrés et fusionnés dans `main` par la
PR #3 (merge `62b091c`), sans supprimer les modules sécurité ni ceux de Steve.
Le raccordement métier à `ICloudEngine` est implémenté ; les contrats partagés
n'ont pas changé. `feat/cloud-engine` reste réservée à Steve. Pas de
force-push ni de `reset --hard`.

Lire [AGENTS.md](AGENTS.md), puis [exigences](docs/REQUIREMENTS.md), [architecture](docs/ARCHITECTURE.md), [contrats](docs/CONTRACTS.md), [bases](docs/DATABASE.md), [protocole](docs/PROTOCOL.md), [feuille de route](docs/ROADMAP.md), [contributions](docs/CONTRIBUTIONS.md) et [démonstration](docs/DEMONSTRATION.md). La source pédagogique et sa restriction de redistribution sont décrites dans [docs/SOURCE](docs/SOURCE/README.md).
