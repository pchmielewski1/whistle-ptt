# third_party

## cactus/

Official Cactus engine + Whistle weights (**Apache-2.0**, Cactus Compute).
See `cactus/PINNED.md` for URLs, SHA-256, and fetch script.
Large blobs (`linux-arm64/`, `models/`) stay on the build host (gitignored) and
ship inside the `.deb`. Attribution: repo root `NOTICE`.

Do **not** vendor a full fork of [cactus-compute/cactus](https://github.com/cactus-compute/cactus)
here — treat it as a pinned dependency.

## sysroot/

Optional extracted Ubuntu arm64 `-dev` packages used only on the build host when
system headers are missing. Gitignored — recreate with `apt-get download` + `dpkg-deb -x`.

## protocols/

Vendored Wayland protocol XMLs (e.g. `wlr-layer-shell-unstable-v1.xml`) for
`wayland-scanner` (legacy overlay path).
