# third_party

## cactus/

Official Cactus engine + Whistle weights. See `cactus/PINNED.md` for URLs and SHA-256.
Large blobs (`linux-arm64/`, `models/`) stay on the build host (gitignored) and ship inside the `.deb`.

## sysroot/

Optional extracted Ubuntu arm64 `-dev` packages used only on the Spark build host when system headers for Wayland / libevdev / XTest are missing. Gitignored — recreate with `apt-get download` + `dpkg-deb -x`.

## protocols/

Vendored Wayland protocol XMLs (e.g. `wlr-layer-shell-unstable-v1.xml`) for `wayland-scanner`.
