# Nimbus — Le Nuage de Calavi

Plan de contrôle pédagogique d’Harmattan Cloud : ressources entièrement simulées, exécution locale et démonstration hors ligne. Aucun hyperviseur, conteneur réel ou service tiers n’est appelé.

> **Phase B — IAM et API TCP.** Le socle est publié sur `main` (SHA `1ba85bd5fcbe07d498904d215e57f595ca220b38`). Sur `feat/security-console`, IAM et serveur/client TCP disposent d'implémentations et de tests réels. Consulter [IAM](docs/IAM.md), [protocole](docs/PROTOCOL.md) et [progression](docs/PROGRESS-NEL.md) pour les preuves et limites. L'hôte autonome n'intègre pas encore le moteur réel ni F9 : il refuse les succès nécessitant ces adaptateurs. Les tests avec doubles ne prouvent pas leur fonctionnement.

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

Sous Windows, préparer un environnement MSYS2 MinGW-w64 cohérent : GCC, Make, CMake, Qt6 et OpenSSL de même architecture. Les presets actuels utilisent **Unix Makefiles**, pas Visual Studio ; les commandes suivantes s’exécutent dans le shell de cet environnement. Cette voie Windows reste à vérifier sur la machine cible ; ne pas mélanger les ABI MSVC et MinGW.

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

`hotes`, `chacal` et la console sont encore des placeholders dans cette branche.
La console nécessite une session graphique.

Le serveur exige `NIMBUS_STATE_DIR` (dossier existant privé, mode 0700) et
`NIMBUS_KEY_FILE` (fichier privé mode 0600, hors dépôt). Le fichier JSON contient
exactement `keyId`, `actor` (identifiant public IAM) et `secretHex` (32 octets
générés par CSPRNG, encodés en hexadécimal minuscule). Ne jamais commiter ce
fichier ni afficher sa clé. Le port se configure avec `NIMBUS_PORT` (4545 par
défaut) ; écoute exclusivement sur `127.0.0.1`.

Le provisionnement local explicite `NIMBUS_BOOTSTRAP=1` crée un compte et affiche
uniquement son identifiant public à reporter dans le fichier ; désactiver ensuite
cette option. Les permissions applicatives sont provisionnées par IAM, jamais
par une identité déclarée dans une requête client. L'hôte autonome n'injecte
aucun faux moteur/audit : sans les adaptateurs réels, les opérations renvoient
une indisponibilité, y compris la connexion sans audit. Les tests TCP injectent
leurs doubles explicitement dans un thread serveur.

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

## Collaboration et documentation

`main` porte le socle commun et est **publié et vérifié** (`git ls-remote origin` confirme `1ba85bd5fcbe07d498904d215e57f595ca220b38`). `feat/security-console` est créée depuis ce socle et publiée pour Nel ; `feat/cloud-engine` est réservée à Steve. Pas de force-push ni de `reset --hard`.

Lire [AGENTS.md](AGENTS.md), puis [exigences](docs/REQUIREMENTS.md), [architecture](docs/ARCHITECTURE.md), [contrats](docs/CONTRACTS.md), [bases](docs/DATABASE.md), [protocole](docs/PROTOCOL.md), [feuille de route](docs/ROADMAP.md), [contributions](docs/CONTRIBUTIONS.md) et [démonstration](docs/DEMONSTRATION.md). La source pédagogique et sa restriction de redistribution sont décrites dans [docs/SOURCE](docs/SOURCE/README.md).
