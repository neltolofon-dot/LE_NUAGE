# Nimbus — Le Nuage de Calavi

Plan de contrôle pédagogique d’Harmattan Cloud : ressources entièrement simulées, exécution locale et démonstration hors ligne. Aucun hyperviseur, conteneur réel ou service tiers n’est appelé.

> **Socle uniquement.** Contrats, CMake, tests de contrats et placeholders compilent. Résultat communiqué du socle : `cmake --build build-debug` OK, six tests CTest passent. Aucune fonctionnalité métier F1–F12 n’est implémentée. API TCP, IAM, audit, secrets, facturation, console fonctionnelle, Chacal, hôtes et moteur cloud restent des placeholders. Ces résultats ne prouvent pas les exigences métier ; validation finale par l’orchestrateur.

## Dépendances

C++17, GCC ou Clang, Make, Git, CMake (projet ≥ 3.20 ; presets version 3 nécessitant un CMake compatible), Qt 6 Core/Widgets/Network/Sql/Test, pilote SQLite QtSql, OpenSSL de développement.

Sur Linux Parrot/Debian, l’installation locale ne nécessite pas `sudo` :

```sh
bash scripts/setup-local-deps.sh
export PATH="/tmp/opencode/nimbus-venv/bin:$PATH"
export CMAKE_PREFIX_PATH="/tmp/opencode/nimbus-deps/usr/lib/amd64-linux-gnu/cmake"
```

Le script télécharge Qt et CMake : Internet est nécessaire à la préparation, pas à la démonstration. Il suppose déjà disponibles compilateur, Make, Python avec venv, apt/dpkg, bibliothèques Qt d’exécution et OpenSSL de développement. Il n’installe pas toutes les dépendances transitives d’une Debian vierge. Adapter les préfixes via `NIMBUS_DEPS_PREFIX`, `NIMBUS_DEPS_WORK`, `NIMBUS_CMAKE_VENV` et l’architecture via `ARCH`.

Sous Windows, préparer un environnement MSYS2 MinGW-w64 cohérent : GCC, Make, CMake, Qt6 et OpenSSL de même architecture. Les presets actuels utilisent **Unix Makefiles**, pas Visual Studio ; les commandes suivantes s’exécutent dans le shell de cet environnement. Cette voie Windows reste à vérifier sur la machine cible ; ne pas mélanger les ABI MSVC et MinGW.

## Construire depuis un dossier vierge

Récupérer le dépôt partagé, puis se placer à sa racine (sans réutiliser de cache CMake) :

```sh
cmake --preset debug
cmake --build --preset debug -j4
ctest --test-dir build-debug --output-on-failure
```

Lancement des **placeholders**, depuis la racine :

```sh
./build-debug/nimbus-api/nimbus-api-server
./build-debug/hotes/hotes
./build-debug/chacal/chacal
./build-debug/nimbus-console/nimbus-console
```

Ils ne constituent pas encore une plateforme ni un serveur opérationnel. La console nécessite une session graphique.

Sanitizers, séparément avec un compilateur compatible :

```sh
cmake --preset asan
cmake --build --preset asan
ctest --preset asan
cmake --preset tsan
cmake --build --preset tsan
ctest --preset tsan
```

Aucun résultat ASan/TSan n’est revendiqué ici.

## Collaboration et documentation

`main` porte le socle commun ; son push est **en attente d’un token GitHub**. `feat/security-console` sera créée depuis ce socle pour Nel ; `feat/cloud-engine` est réservée à Steve. Pas de force-push ni de `reset --hard`.

Lire [AGENTS.md](AGENTS.md), puis [exigences](docs/REQUIREMENTS.md), [architecture](docs/ARCHITECTURE.md), [contrats](docs/CONTRACTS.md), [bases](docs/DATABASE.md), [protocole](docs/PROTOCOL.md), [feuille de route](docs/ROADMAP.md), [contributions](docs/CONTRIBUTIONS.md) et [démonstration](docs/DEMONSTRATION.md). La source pédagogique et sa restriction de redistribution sont décrites dans [docs/SOURCE](docs/SOURCE/README.md).
