#!/usr/bin/env bash
# Optionnel : à sourcer uniquement si les dépendances ne sont pas installées système.
# Sur cette machine, CMake 3.31 et Qt6 sont dans /usr : ne rien surcharger.

if [ -f /usr/lib/x86_64-linux-gnu/cmake/Qt6/Qt6Config.cmake ]; then
  unset CMAKE_PREFIX_PATH
else
  export NIMBUS_DEPS_PREFIX="${NIMBUS_DEPS_PREFIX:-/tmp/opencode/nimbus-deps}"
  export NIMBUS_CMAKE_VENV="${NIMBUS_CMAKE_VENV:-/tmp/opencode/nimbus-venv}"
  export PATH="$NIMBUS_CMAKE_VENV/bin:$PATH"
  export CMAKE_PREFIX_PATH="$NIMBUS_DEPS_PREFIX/usr/lib/x86_64-linux-gnu/cmake${CMAKE_PREFIX_PATH:+:$CMAKE_PREFIX_PATH}"
fi

# Les tests sans écran utilisent la plateforme Qt offscreen.
export QT_QPA_PLATFORM="${QT_QPA_PLATFORM:-offscreen}"
