#!/usr/bin/env bash
# Mirror URLs/SHA256 from third_party/cactus/PINNED.md only. Deps usually already present.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DEST="${ROOT}/third_party/cactus"
BASE_ENGINE="https://huggingface.co/Cactus-Compute/cactus/resolve/v4.0.0/releases/4.0.0/linux-arm64"
BASE_WEIGHTS="https://huggingface.co/Cactus-Compute/whistle/resolve/main"

mkdir -p "${DEST}/linux-arm64" "${DEST}/models"

fetch() {
  local url="$1" out="$2" sha="$3"
  if [[ -f "$out" ]]; then
    echo "present: $out"
  else
    echo "fetch: $url"
    curl -fsSL -o "$out" "$url"
  fi
  echo "${sha}  ${out}" | sha256sum -c -
}

fetch "${BASE_ENGINE}/cactus" "${DEST}/linux-arm64/cactus" \
  "d1646246dca058cf240607d0f5344a910c7fa9de5e3d092ebf6a20e9d2810a45"
chmod +x "${DEST}/linux-arm64/cactus"

fetch "${BASE_ENGINE}/cactus.h" "${DEST}/linux-arm64/cactus.h" \
  "facefca17a0d5e715bd92a8b0ea272c1ac34a20a798003b1e691c8fba5ace6e2"

fetch "${BASE_ENGINE}/libcactus.a" "${DEST}/linux-arm64/libcactus.a" \
  "9403588c5ec054c0f8a62a72c8fd69ac5803c62642d15909ca7e2c31666fd61c"

fetch "${BASE_WEIGHTS}/whistle.cact" "${DEST}/models/whistle.cact" \
  "b6e02f048568ac5d01a2042556c658061e699acbc0aa2a1439f52f3d461dffeb"

echo "OK: cactus arm64 pins verified under ${DEST}"
