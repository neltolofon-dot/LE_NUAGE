# Nimbus — Le Nuage de Calavi

Plan de contrôle pédagogique d’Harmattan Cloud : ressources entièrement simulées, exécution locale et démonstration hors ligne. Aucun hyperviseur, conteneur réel ou service tiers n’est appelé.

> **Moteur, IAM, API TCP, audit, coffre, analyseur de privilèges et facturation.** La PR moteur de Steve est intégrée à `feat/security-console` avec F5/F7/F9 : **26/26 tests Debug et ASan**, et quatre scènes moteur validées. Une première console permet la connexion et la consultation de l'audit ; ce n'est pas F12 complet. F8 est une bibliothèque : aucune route TCP de secrets. Consulter [intégration](docs/INTEGRATION-ENGINE.md), [IAM](docs/IAM.md), [audit](docs/AUDIT.md) et [progression](docs/PROGRESS-NEL.md) pour les preuves et limites. Le moteur compilé n'est pas encore relié à l'hôte API ; aucun faux moteur n'y est injecté.

## Dépendances

C++17, GCC ou Clang, Make, Git, CMake (projet ≥ 3.20 ; presets version 3 nécessitant un CMake compatible), Qt 6 Core/Widgets/Network/Sql/Test, pilote SQLite QtSql, OpenSSL de développement.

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

Le script télécharge Qt et CMake dans un préfixe temporaire et crée des liens vers les bibliothèques d’exécution déjà présentes. Il ne remplace pas une installation système et n’installe pas toutes les dépendances transitives d’une Debian vierge. Adapter les préfixes via `NIMBUS_DEPS_PREFIX`, `NIMBUS_DEPS_WORK`, `NIMBUS_CMAKE_VENV` et l’architecture via `ARCH`. Avec `sudo`, l’équivalent durable est `sudo apt install build-essential cmake qt6-base-dev libssl-dev`.

Sous Windows, utiliser un environnement MinGW-w64 cohérent : GCC, CMake, Ninja, Qt6 et OpenSSL de même architecture, sans mélange d’ABI MSVC et MinGW. La voie Windows est désormais vérifiée (Qt 6.12.1 MinGW, GCC 15.1, 30/30 tests) et documentée pas à pas dans [docs/INSTALL-WINDOWS.md](docs/INSTALL-WINDOWS.md). Utiliser le preset `windows-debug` (Ninja + `g++`) : le preset Linux `debug` s’appuie sur **Unix Makefiles** et échoue sous Windows. Les exécutables Windows sont produits à la racine du dossier de build, à côté des DLL Qt.

## Construire depuis un dossier vierge

Récupérer le dépôt partagé, puis se placer à sa racine (sans réutiliser de cache CMake) :

```sh
cmake --preset debug
cmake --build --preset debug -j4
ctest --test-dir build-debug --output-on-failure
```

Lancement des composants, depuis la racine :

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

`chacal` reste un placeholder dans cette branche. La console
est un aperçu connecté à l'API, pas encore l'arbre/topologie/éditeur de F12.
Elle nécessite une session graphique.

### Voir l'avancement dans la console

Depuis un terminal de la session graphique :

```sh
python3 scripts/run-preview.py
```

Le lanceur compile les deux exécutables, génère une fois des clés CSPRNG dans
un profil privé hors dépôt (`~/.local/state/nimbus-preview` ou
`$XDG_STATE_HOME/nimbus-preview`), provisionne un compte limité à la lecture de
son audit, démarre l'API réelle puis ouvre la console. Cliquer **Se connecter** :
le journal est chargé par TCP signé, sans accès direct à SQLite. Fermer la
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

Le provisionnement local explicite `NIMBUS_BOOTSTRAP=1` crée un compte et affiche
uniquement son identifiant public à reporter dans le fichier ; désactiver ensuite
cette option. Le nouveau compte local ne reçoit que `nimbus:audit:read` sur son
locataire ; les autres permissions restent provisionnées par IAM, jamais par
une identité déclarée dans une requête client. L'hôte autonome injecte le vrai
journal F9 : la connexion et la lecture d'audit fonctionnent réellement, tandis
que les ressources sont indisponibles sans moteur. Les tests TCP utilisent le
vrai journal et un double de moteur explicitement identifié.

Sanitizers, séparément avec un compilateur compatible :

```sh
cmake --preset asan
cmake --build --preset asan
ctest --preset asan
cmake --preset tsan
cmake --build --preset tsan
ctest --preset tsan
```

Résultats réellement obtenus sur le socle : `cmake --preset asan` + build + `ctest --preset asan` → **6/6 tests réussis** avec `ASAN_OPTIONS=detect_leaks=1`. `cmake --preset tsan` a été configuré avec succès mais **non compilé ni exécuté** ; sa configuration ne constitue pas une preuve S10. Relancer ces commandes après chaque lot de code métier.

Après F7 : **11/11 Debug** depuis un dossier vierge avec `NIMBUS_WERROR=ON`,
et **11/11 ASan** avec détection des fuites ; sorties 0. Logs et limites dans
`docs/PROGRESS-NEL.md`. TSan n'a toujours pas été exécuté.

Après F9 et l'aperçu console : **13/13 Debug** en `-Werror` et **13/13 ASan**
avec détection des fuites, sorties 0. Le test de console est exécuté hors écran ;
le lancement interactif utilise la session graphique.

Après intégration du moteur : **26/26 Debug et 26/26 ASan**, plus les quatre
scènes `hotes` (98 contrôles) en Debug et ASan ; sorties 0, zéro avertissement.

## Collaboration et documentation

Le socle historique est `1ba85bd5fcbe07d498904d215e57f595ca220b38`.
Lors de la dernière vérification, `main` distant avait avancé à `1e555e9`
(fusion de la PR moteur de Steve). Cette évolution est maintenant fusionnée
dans `feat/security-console` et validée sous Linux, sans supprimer les modules
sécurité ni ceux de Steve. Le raccordement métier à `ICloudEngine` reste
distinct de cette fusion de sources ; les contrats n'ont pas changé.
`feat/cloud-engine` reste réservée à Steve. Pas de force-push ni de `reset --hard`.

Lire [AGENTS.md](AGENTS.md), puis [exigences](docs/REQUIREMENTS.md), [architecture](docs/ARCHITECTURE.md), [contrats](docs/CONTRACTS.md), [bases](docs/DATABASE.md), [protocole](docs/PROTOCOL.md), [feuille de route](docs/ROADMAP.md), [contributions](docs/CONTRIBUTIONS.md) et [démonstration](docs/DEMONSTRATION.md). La source pédagogique et sa restriction de redistribution sont décrites dans [docs/SOURCE](docs/SOURCE/README.md).
