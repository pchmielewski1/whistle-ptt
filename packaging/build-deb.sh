#!/usr/bin/env bash
# Build whistle-ptt_<ver>_arm64.deb on an aarch64 build host.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PKG_NAME="whistle-ptt"
PKG_VER="0.2.13"
ARCH="arm64"
STAGE="${ROOT}/packaging/stage"
OUT_DEB="${ROOT}/packaging/${PKG_NAME}_${PKG_VER}_${ARCH}.deb"
CACTUS="${ROOT}/third_party/cactus"
SYSROOT_PC="${ROOT}/third_party/sysroot/usr/lib/aarch64-linux-gnu/pkgconfig"
SYSROOT_SHARE_PC="${ROOT}/third_party/sysroot/usr/share/pkgconfig"

if [[ "$(uname -m)" != "aarch64" && "$(uname -m)" != "arm64" ]]; then
  echo "warning: expected aarch64 build host, got $(uname -m)" >&2
fi

if [[ ! -f "${CACTUS}/models/whistle.cact" ]]; then
  echo "error: missing ${CACTUS}/models/whistle.cact (see PINNED.md)" >&2
  exit 1
fi

export PKG_CONFIG_PATH="${SYSROOT_PC}:${SYSROOT_SHARE_PC}${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"

INSTALL_CACT="/usr/share/${PKG_NAME}/models/whistle.cact"
# Keep packaging out of developer `build/` so tree WHISTLE_CACT stays intact.
DEB_BUILD="${ROOT}/build-deb"

echo "==> configure + build (${DEB_BUILD})"
# Bake install-path default into the packaged binary; WPTT_MODEL still overrides.
cmake -S "${ROOT}" -B "${DEB_BUILD}" \
  -DWPTT_BUILD_TESTS=ON \
  -DWPTT_ENABLE_TRACK_B=ON \
  -DWHISTLE_CACT="${INSTALL_CACT}"
cmake --build "${DEB_BUILD}" -j"$(nproc)"
# Packaging fails if any ctest fails (no masked exits).
WPTT_MODEL="${CACTUS}/models/whistle.cact" \
  ctest --test-dir "${DEB_BUILD}" --output-on-failure

BIN="${DEB_BUILD}/whistle-ptt"
if [[ ! -x "${BIN}" ]]; then
  echo "error: missing binary ${BIN}" >&2
  exit 1
fi

echo "==> stage tree"
rm -rf "${STAGE}"
mkdir -p \
  "${STAGE}/DEBIAN" \
  "${STAGE}/usr/bin" \
  "${STAGE}/usr/share/${PKG_NAME}/models" \
  "${STAGE}/usr/lib/systemd/user" \
  "${STAGE}/usr/share/doc/${PKG_NAME}" \
  "${STAGE}/usr/lib/udev/rules.d"

install -m 0755 "${BIN}" "${STAGE}/usr/bin/whistle-ptt"
mkdir -p "${STAGE}/usr/lib/${PKG_NAME}"
if [[ -f "${DEB_BUILD}/libwptt_zclaw_paste.so" ]]; then
  install -m 0755 "${DEB_BUILD}/libwptt_zclaw_paste.so" \
    "${STAGE}/usr/lib/${PKG_NAME}/libwptt_zclaw_paste.so"
fi
install -m 0755 "${ROOT}/packaging/zclaw-with-wptt-paste" \
  "${STAGE}/usr/share/${PKG_NAME}/zclaw-with-wptt-paste"
install -m 0644 "${CACTUS}/models/whistle.cact" \
  "${STAGE}/usr/share/${PKG_NAME}/models/whistle.cact"
if [[ -f "${CACTUS}/SHA256SUMS" ]]; then
  install -m 0644 "${CACTUS}/SHA256SUMS" \
    "${STAGE}/usr/share/${PKG_NAME}/SHA256SUMS"
fi
install -m 0644 "${ROOT}/systemd/whistle-ptt.service" \
  "${STAGE}/usr/lib/systemd/user/whistle-ptt.service"
install -m 0644 "${ROOT}/README.md" \
  "${STAGE}/usr/share/doc/${PKG_NAME}/README.md"
install -m 0644 "${ROOT}/packaging/debian/copyright" \
  "${STAGE}/usr/share/doc/${PKG_NAME}/copyright"
install -m 0644 "${ROOT}/LICENSE" \
  "${STAGE}/usr/share/doc/${PKG_NAME}/LICENSE"
install -m 0644 "${ROOT}/NOTICE" \
  "${STAGE}/usr/share/doc/${PKG_NAME}/NOTICE"
install -m 0644 "${ROOT}/packaging/udev/99-whistle-ptt-uinput.rules" \
  "${STAGE}/usr/lib/udev/rules.d/99-whistle-ptt-uinput.rules"

# Debian metadata
install -m 0644 "${ROOT}/packaging/debian/control" "${STAGE}/DEBIAN/control"
# Ensure Version/Architecture match this script
{
  echo "Package: ${PKG_NAME}"
  echo "Version: ${PKG_VER}"
  echo "Section: sound"
  echo "Priority: optional"
  echo "Architecture: ${ARCH}"
  echo "Maintainer: whistle-ptt authors <noreply@localhost>"
  echo "Depends: libc6, libc++1, libc++abi1, libasound2"
  echo "Description: Push-to-talk speech-to-text daemon (Cactus Whistle)"
  echo " Always-on native daemon for CardputerZero: Ctrl+M hold shows a live"
  echo " transcript cloud; release append-pastes into the focused client without"
  echo " sending Enter. Coexists with ZClaw. Includes Apache-2.0 Cactus Whistle."
} > "${STAGE}/DEBIAN/control"

install -m 0755 "${ROOT}/packaging/debian/postinst" "${STAGE}/DEBIAN/postinst"
install -m 0755 "${ROOT}/packaging/debian/prerm" "${STAGE}/DEBIAN/prerm"

# Installed size in KiB
INSTALLED_SIZE="$(du -sk "${STAGE}" | awk '{print $1}')"
echo "Installed-Size: ${INSTALLED_SIZE}" >> "${STAGE}/DEBIAN/control"

echo "==> dpkg-deb"
rm -f "${OUT_DEB}"
dpkg-deb --root-owner-group --build "${STAGE}" "${OUT_DEB}"
echo "built: ${OUT_DEB}"
dpkg-deb -I "${OUT_DEB}"
ls -lh "${OUT_DEB}"
