# Installation et vérification sous Windows

> **Validation historique :** les 30 tests Windows ci-dessous concernent la branche antérieure de Steve, pas la version intégrée. Le lancement Windows avec identifiants est limité à une démonstration locale avec données fictives. Vérifier au préalable les ACL NTFS du dossier privé et de tous les fichiers de clés (identifiants, audit, coffre), puis définir explicitement `$env:NIMBUS_WINDOWS_PRIVATE_PROFILE_CONFIRMED = '1'`. Pour un lancement manuel, définir également `$env:NIMBUS_DEMO = '1'`. Le lanceur Python transmet ce dernier paramètre. Les ACL ne sont pas contrôlées automatiquement ; ne jamais utiliser de véritables secrets sur cette voie non validée. Voir [validation finale](FINAL-VALIDATION.md).

Guide reproductible pour compiler et vérifier Nimbus avec **Qt 6 / MinGW-w64 /
CMake / Ninja** depuis un dossier vierge. Il complète le `README.md` (écrit pour
Linux) et documente les différences de portabilité constatées.

> Portée : vérification de compilation, tests, scènes `hotes` 1–4, persistance,
> déterminisme et entrées invalides. La console graphique interactive et les
> scènes 5–10 (non implémentées) ne sont pas validées ici.

## 1. Environnement vérifié

| Composant | Version / chemin constatés |
|---|---|
| Windows | Windows 11 Professionnel, build 26300 |
| Compilateur | MinGW-w64 GCC 15.1.0 (`C:\Qt\Tools\mingw1510_64\bin`) |
| CMake | 3.30.5 (`C:\Qt\Tools\CMake_64\bin`) |
| Ninja | 1.12.1 (`C:\Qt\Tools\Ninja`) |
| Qt | 6.12.1 MinGW 64 bits (`C:\Qt\6.12.1\mingw_64`) |
| OpenSSL | 3.4.1 fourni par Qt (`C:\Qt\Tools\mingw1510_64\opt`) |
| Python (aperçu) | 3.14 |

Le projet exige Qt 6 Core/Widgets/Network/Sql/Test, le pilote SQLite QtSql et
OpenSSL de développement. **Ne pas mélanger MSVC et MinGW** : la chaîne Qt
utilisée doit être le kit `mingw_64`.

## 2. Préparer la session PowerShell

Ces variables ne valent que pour le terminal courant ; adaptez les chemins si
Qt est installé ailleurs.

```powershell
$env:QT_ROOT = 'C:\Qt\6.12.1\mingw_64'
$env:OPENSSL_ROOT_DIR = 'C:\Qt\Tools\mingw1510_64\opt'
$env:CMAKE_PREFIX_PATH = $env:QT_ROOT
$env:PATH = 'C:\Qt\Tools\CMake_64\bin;C:\Qt\Tools\mingw1510_64\bin;C:\Qt\Tools\Ninja;' +
            $env:QT_ROOT + '\bin;C:\Qt\Tools\mingw1510_64\opt\bin;' + $env:PATH

cmake --version
g++ --version
ninja --version
```

`C:\Qt\Tools\mingw1510_64\opt\bin` contient `libcrypto-3-x64.dll` et
`libssl-3-x64.dll`, nécessaires à l'exécution. `C:\Qt\6.12.1\mingw_64\bin`
contient les DLL Qt et la plateforme `windows`.

## 3. Compiler depuis un dossier vierge

Trois voies équivalentes. La première est la plus courte.

### a) Preset Windows (recommandé)

```powershell
cmake --preset windows-debug
cmake --build --preset windows-debug -j 8
ctest --preset windows-debug
```

Le preset `windows-debug` (défini dans `CMakePresets.json`) force le générateur
**Ninja** et `g++`, car le preset Linux `debug` utilise `Unix Makefiles` et
échoue sous Windows (`CMAKE_MAKE_PROGRAM` introuvable).

### b) Script PowerShell

```powershell
.\scripts\build-windows.ps1 -Clean
```

Le script configure, compile avec `NIMBUS_WERROR=ON`, exécute `ctest` puis les
quatre scènes `hotes`. Options : `-BuildDir`, `-SkipTests`.

### c) Commandes explicites

```powershell
cmake -S . -B build-windows -G Ninja `
      -DCMAKE_BUILD_TYPE=Debug `
      -DCMAKE_CXX_COMPILER=g++ `
      -DCMAKE_PREFIX_PATH="$env:QT_ROOT" `
      -DOPENSSL_ROOT_DIR="$env:OPENSSL_ROOT_DIR" `
      -DNIMBUS_WERROR=ON
cmake --build build-windows -j 8
ctest --test-dir build-windows --output-on-failure
```

Résultat constaté : compilation **sans avertissement** avec `-Wall -Wextra
-Werror`, **209 cibles**, deux dossiers vierges indépendants.

## 4. Exécuter les composants

Sous Windows, `qt_standard_project_setup()` place tous les exécutables à la
**racine du dossier de build**, à côté des DLL Qt — contrairement à Linux où ils
restent dans `nimbus-api/`, `nimbus-console/`, etc. Les chemins `README.md`
`build-debug/nimbus-api/nimbus-api-server` ne s'appliquent donc pas ici.

```powershell
.\build-windows-debug\hotes.exe --scene all --seed 20261209
.\build-windows-debug\hotes.exe --liste
.\build-windows-debug\nimbus-api-server.exe    # nécessite les variables NIMBUS_*
.\build-windows-debug\nimbus-console.exe --help
.\build-windows-debug\chacal.exe
```

`hotes` attend `--scene 1..4|all` et `--seed <entier>`. Une scène inconnue, une
graine non numérique ou un argument inconnu renvoient le code **2** avec un
message en français ; aucune valeur n'est interprétée silencieusement.

## 5. Preuves obtenues

Toutes les commandes ci-dessous ont été exécutées sur la branche
`feat/quality-assurance`, issue de `8d670be6e129fa401748e1cf2cfb093da38b66a4`
(`feat/security-console`), dans deux dossiers de build vierges.

### Tests complets

```text
ctest --test-dir build-windows --output-on-failure
100% tests passed, 0 tests failed out of 30
```

Les 30 tests incluent `contracts.*`, `core.*` (IAM, audit, secrets, privilèges,
facturation), `f1.*`, `f2.*`, `f3.*`, `f4.*`, `f11.*`, `api.*`,
`console.preview`, `hotes.scenes`, `chacal.scenarios` et `integration.smoke`.
Durée observée : environ 66 secondes.

### Quatre scènes `hotes`

```text
hotes --scene all --seed 20261209
scène 1 : 34 contrôles ; scène 2 : 27 ; scène 3 : 23 ; scène 4 : 14
bilan : 0 échec
```

### Déterminisme

Deux exécutions avec la même graine produisent une sortie identique
(comparaison ligne à ligne) ; la graine `7` produit une sortie différente. Le
test `hotes.scenes` vérifie la même propriété par empreinte.

```powershell
.\hotes.exe --scene all --seed 20261209 | Out-File run1.txt
.\hotes.exe --scene all --seed 20261209 | Out-File run2.txt
Compare-Object (Get-Content run1.txt) (Get-Content run2.txt)   # aucun écart
```

### Persistance après redémarrage

Vérifiée avec le vrai serveur API et une base SQLite réelle :

1. bootstrap local (`NIMBUS_BOOTSTRAP=1`) dans un dossier d'état temporaire ;
2. redémarrage d'un **nouveau processus** sans bootstrap : le compte créé est
   retrouvé dans `iam.sqlite`, l'API écoute ;
3. second redémarrage : `audit.sqlite` et sa chaîne HMAC sont revérifiés,
   `api.sqlite` est présent et l'API écoute encore.

Contrôles négatifs obtenus : acteur inconnu → code 2, clé d'audit identique au
secret du compte → code 2, variables `NIMBUS_*` absentes → code 2. Aucune clé
n'est affichée.

### Console et aperçu

`nimbus-console.exe --help` renvoie 0 ; un fichier d'identifiants absent ou
invalide renvoie 2 ; un profil valide démarre la fenêtre (testé en plateforme
Qt `offscreen`, puis arrêté). Le lanceur `scripts/run-preview.py` a été adapté à
Windows (`%LOCALAPPDATA%\nimbus-preview`, chemins `.exe`, vérification de profil
sans `uid`/`stat` POSIX) et passe `py_compile`.

## 6. Différences Linux / Windows et correctifs

| Sujet | Linux | Windows | Traitement |
|---|---|---|---|
| Identifiants privés du serveur console/API | `open`/`fstat`/`getuid`, mode 0600 | Pas de `getuid`, pas de bits 0600 exploitables | Branche `Q_OS_WIN` : fichier réel, non lien, taille bornée ; ACL NTFS héritée du dossier privé |
| Sortie des exécutables | sous-dossiers `nimbus-api/`, `hotes/`… | racine du build (DLL Qt à côté) | Guide et `run-preview.py` adaptés |
| Preset de build | `Unix Makefiles` | `CMAKE_MAKE_PROGRAM` introuvable | Preset `windows-debug` (Ninja + g++) |
| `QSortFilterProxyModel::invalidateFilter` | Qt 6.8 : non déprécié | Qt 6.12 : déprécié, bloquant en `-Werror` | Bascule vers `beginFilterChange`/`endFilterChange` (Qt ≥ 6.9), repli conservé |
| Aperçu console | `XDG_STATE_HOME`, `DISPLAY`, `os.getuid` | `%LOCALAPPDATA%`, session graphique native | Branche Windows dans `run-preview.py` |
| Sanitizers | ASan/TSan disponibles | GCC MinGW ne lie pas `-lasan`/`-lubsan` | Non revendiqués sous Windows ; restent à exécuter sous Linux |

### Limite de sécurité à connaître

Sous Windows, Qt n'expose que l'attribut « lecture seule », jamais l'ACL NTFS :
le mode 0600 et le propriétaire POSIX ne peuvent pas être comparés. Le contrôle
Windows vérifie donc un fichier régulier, non symbolique, de taille bornée, et
s'appuie sur l'ACL du dossier d'état privé (`%LOCALAPPDATA%\nimbus-preview` ou
un dossier créé par l'administrateur). **Ne pas placer ce dossier sur un partage
réseau ou un volume lisible par d'autres comptes.** Sous Linux, les contrôles
`uid`/0600 restent inchangés.

## 7. Dépannage

| Symptôme | Cause probable | Correctif |
|---|---|---|
| `Qt6Config.cmake` introuvable | `CMAKE_PREFIX_PATH` absent | pointer vers `C:\Qt\6.12.1\mingw_64` |
| `libcrypto-3-x64.dll` introuvable à l'exécution | OpenSSL hors `PATH` | ajouter `C:\Qt\Tools\mingw1510_64\opt\bin` |
| « no Qt platform plugin could be initialized » | DLL/plugins Qt hors `PATH` | ajouter `C:\Qt\6.12.1\mingw_64\bin` |
| Erreurs de linkage `std::` / ABI | mélange MSVC et MinGW | supprimer le dossier de build, refaire avec `windows-debug` |
| `CMAKE_MAKE_PROGRAM` introuvable | preset `debug` (Unix Makefiles) | utiliser `windows-debug` ou `-G Ninja` |
| API refuse le démarrage (code 2) | variables ou clés invalides, acteur inconnu, clé réutilisée | relire les messages ; le profil n'est jamais réécrit silencieusement |
| Tests graphiques en échec sans écran | `QT_QPA_PLATFORM` non défini | `ctest` définit déjà `offscreen` pour les tests concernés |

## 8. Ce qui n'est pas couvert

- Cliquer dans la console et valider visuellement l'aperçu F12.
- ASan/UBSan/TSan sous MinGW : non disponibles dans cette chaîne.
- Les scènes 5 à 10, non implémentées à ce commit.
- Le raccordement du moteur `hotes`/`ICloudEngine` à l'API et à la console.
