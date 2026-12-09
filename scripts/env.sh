#!/usr/bin/env bash
# À sourcer avant cmake : source scripts/env.sh
# Adapte les chemins si tu as choisi un autre préfixe (voir setup-local-deps.sh).
export NIMBUS_DEPS_PREFIX="${NIMBUS_DEPS_PREFIX:-/tmp/opencode/nimbus-deps}"
export NIMBUS_CMAKE_VENV="${NIMBUS_CMAKE_VENV:-/tmp/opencode/nimbus-venv}"
export PATH="$NIMBUS_CMAKE_VENV/bin:$PATH"
export CMAKE_PREFIX_PATH="$NIMBUS_DEPS_PREFIX/usr/lib/x86_64-linux-gnu/cmake${CMAKE_PREFIX_PATH:+:$CMAKE_PREFIX_PATH}"
export QT_QPA_PLATFORM="${QT_QPA_PLATFORM:-offscreen}"
