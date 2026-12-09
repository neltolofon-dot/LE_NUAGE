#!/usr/bin/env bash
# Construction depuis un dossier vierge.
set -euo pipefail
cd "$(dirname "$0")/.."
source scripts/env.sh
PRESET="${1:-debug}"
cmake --preset "$PRESET"
cmake --build --preset "$PRESET" -j"${JOBS:-4}"
ctest --preset "$PRESET" --output-on-failure
