#!/usr/bin/env bash
# Nimbus — installer les dépendances SANS modification privilégiée du système.
# Télécharge les paquets .deb dans un dossier temporaire et les extrait dans un préfixe local.
# Aucun apt-get install, aucun sudo, aucun fichier système modifié.
set -euo pipefail

PREFIX="${NIMBUS_DEPS_PREFIX:-/tmp/opencode/nimbus-deps}"
WORK="${NIMBUS_DEPS_WORK:-/tmp/opencode/nimbus-deps-work}"
VENV="${NIMBUS_CMAKE_VENV:-/tmp/opencode/nimbus-venv}"
ARCH="${ARCH:-amd64}"

DEBS=(
  qt6-base-dev qt6-base-dev-tools qmake6 qmake6-bin libqt6test6
)

echo "Préfixe local : $PREFIX"
mkdir -p "$PREFIX" "$WORK/archives"

if [ ! -x "$VENV/bin/cmake" ]; then
  echo "Installation de CMake dans l'environnement virtuel $VENV"
  python3 -m venv "$VENV"
  "$VENV/bin/pip" install --quiet cmake
fi

echo "Téléchargement des paquets Qt6 (sans installation)"
(
  cd "$WORK/archives"
  apt-get download "${DEBS[@]}"
)

for deb in "$WORK/archives"/*.deb; do
  dpkg -x "$deb" "$PREFIX"
done

# Les bibliothèques d'exécution Qt6 sont déjà présentes sur Parrot/Debian.
# Les fichiers CMake du paquet -dev pointent vers le préfixe local : on crée
# des liens symboliques locaux vers les bibliothèques système (jamais de copie système).
for lib in /usr/lib/"$ARCH"-linux-gnu/libQt6*.so*; do
  [ -e "$lib" ] || continue
  ln -sf "$lib" "$PREFIX/usr/lib/$ARCH-linux-gnu/$(basename "$lib")"
done

cat <<EOF

OK. Pour compiler :

  export PATH="$VENV/bin:\$PATH"
  export CMAKE_PREFIX_PATH="$PREFIX/usr/lib/$ARCH-linux-gnu/cmake"
  cmake --preset debug
  cmake --build --preset debug -j4
  ctest --test-dir build-debug --output-on-failure

Option avec droits administrateur (équivalent) :
  sudo apt install build-essential cmake qt6-base-dev libssl-dev
EOF
