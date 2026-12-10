# Guide d'Installation pour le Jury

## Prérequis système

- Linux x86_64 (testé) ou Windows via MSYS2 MinGW-w64 cohérent
- GCC 14.2 ou Clang compatible C++17
- CMake ≥ 3.21 pour les presets version 3 (minimum du projet : 3.20)
- Qt 6.8.2 : Widgets, Network, Sql, Test
- OpenSSL 3.5.10 de développement
- SQLite3 avec pilotes QtSql

## Installation durable (machine de développement)

```sh
# Vérifier les dépendances
cmake --version
ls /usr/lib/x86_64-linux-gnu/cmake/Qt6/Qt6Config.cmake

# Installer si manquant (avec sudo)
sudo apt install git python3 build-essential cmake qt6-base-dev libqt6sql6-sqlite qt6-svg-dev libssl-dev
```

Ou en local (Internet requis une seule fois, aucun `sudo`) :

```sh
bash scripts/setup-local-deps.sh
source scripts/env.sh
```

## Cloner et construire

```sh
git clone https://github.com/neltolofon-dot/LE_NUAGE.git
cd LE_NUAGE
cmake --preset debug -DNIMBUS_WERROR=ON
cmake --build --preset debug -j2
QT_QPA_PLATFORM=offscreen ctest --preset debug
```

## Windows (PR #2 de Steve, fusionnée `46247b0`)

Guide dédié : [INSTALL-WINDOWS.md](INSTALL-WINDOWS.md) — MSYS2/MinGW-w64, Qt `mingw_64`
(ne pas mélanger MSVC), Ninja, preset `windows-debug` :

```powershell
cmake --preset windows-debug
cmake --build --preset windows-debug -j 8
ctest --preset windows-debug
```

Résultats Windows historiques de la branche de Steve : 30/30 sur son périmètre
d'alors ; le rejeu complet sur l'état intégré reste à faire sur une machine Windows.

## Secours hors connexion (procédure de repli)

1. **Avant la soutenance** : cloner le dépôt sur la machine de secours et y compiler
   une fois (`build-debug`) avec les dépendances déjà installées ; copier aussi
   les binaires (`nimbus-demonstration`, `hotes`, `nimbus-api-server`, `nimbus-console`)
   et les journaux `--summary` du freeze dans le dossier de présentation.
2. **Si le réseau tombe sur la machine principale** : basculer sur la machine de secours
   déjà compilée ; aucun téléchargement n'est requis (dépendances système ou
   `scripts/setup-local-deps.sh` déjà exécuté). Vérifier la boucle locale :
   `ip link set lo up` dans un namespace `unshare -Urn` si ce mode est utilisé.
3. **Si la compilation échoue sur place** : lancer les binaires précompilés compatibles avec le système, l'ABI et les bibliothèques installées,
   puis les sept scènes ; les preuves affichées restent celles réellement exécutées.
   Ne jamais présenter un rejeu non exécuté comme un résultat du jour.

## Lancer les exécutables

Depuis la racine, dans une session graphique, utiliser le lanceur qui configure le profil privé, démarre l'API et ouvre la console :

```sh
python3 scripts/run-preview.py
```

Cliquer sur « Se connecter », puis ouvrir Laboratoire → Parcours de soutenance. Pour lancer les composants séparément, le serveur et les clients exigent un profil privé configuré ; voir le README.

### Scènes intégrées, sur serveur TCP et services réels

```sh
./build-debug/demonstration/nimbus-demonstration --scene all --seed 20261209
./build-debug/demonstration/nimbus-demonstration --scene 3 --seed 20261209
```

### Hors Internet (démonstration locale)

```sh
unshare -Urn sh -c 'ip link set lo up; ./build-debug/demonstration/nimbus-demonstration --scene all --seed 20261209 --summary'
# Sans `ip link set lo up`, loopback est down dans le nouveau namespace et les scènes échouent (vérifié au freeze).
# Sortie globale 0 ; GUI ciblée 3 slots QtTest
python3 scripts/verify-host-restart.py --binary build-debug/nimbus-api/nimbus-api-server
```

## Ports et clés privés

Les clés et nonces ne doivent jamais être commités ni affichés en clair.

```sh
NIMBUS_STATE_DIR=$HOME/.local/state/nimbus-preview  # dossier existant, mode 0700
NIMBUS_KEY_FILE=$HOME/.local/state/nimbus-preview/credentials.json  # mode 0600, hors dépôt
  # Contient exactement : {"keyId":"...", "actor":"...", "secretHex":"..."}  (32 octets CSPRNG en hex)
NIMBUS_PORT=4545  # par défaut, écoute 127.0.0.1 uniquement
NIMBUS_AUDIT_KEY_FILE=$NIMBUS_STATE_DIR/audit.key  # fichier privé indépendant
NIMBUS_VAULT_KEY_FILE=$NIMBUS_STATE_DIR/vault.key  # indépendant des deux autres clés
NIMBUS_DEMO=1  # active politique de démonstration du locataire
```

## Notes importantes

- Ne jamais commiter les clés, ni le fichier `key.json`, ni les secrets.
- Le serveur exige `NIMBUS_STATE_DIR`, `NIMBUS_KEY_FILE`, `NIMBUS_AUDIT_KEY_FILE` et `NIMBUS_VAULT_KEY_FILE`. Le bloc ci-dessus décrit les chemins du lanceur, pas une procédure de création manuelle.
- Un nouveau lancement réinitialise uniquement la fixture, jamais le profil persistant.
- Chaque invocation possède son répertoire temporaire privé.