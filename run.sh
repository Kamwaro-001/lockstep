#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="$ROOT_DIR/cmake-build-debug"

cmake --build "$BUILD_DIR" --parallel "$(nproc)"
cd "$BUILD_DIR"
exec ./lockstep
