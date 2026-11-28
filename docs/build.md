# Building whistle-ptt (developers)

End users should install the `.deb` from GitHub Releases — see the root [README](../README.md).

## Local package build (aarch64)

```bash
./scripts/fetch_cactus_arm64.sh
./packaging/build-deb.sh
# → packaging/whistle-ptt_<ver>_arm64.deb
```

Pins: `third_party/cactus/PINNED.md`. Large blobs stay gitignored; CI fetches them at build time.

```bash
cmake -S . -B build && cmake --build build
ctest --test-dir build --output-on-failure
```

## GitHub Actions

Workflow `.github/workflows/release-deb.yml` builds the arm64 `.deb` on push of a version tag (`v*`) or via **workflow_dispatch**, then attaches it to the GitHub Release.
