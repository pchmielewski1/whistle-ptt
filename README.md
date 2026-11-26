# whistle-ptt

Always-on native push-to-talk daemon for CardputerZero: **Ctrl+M** → Cactus Whistle stream → live cloud → append-paste on release.

## Build (Spark host)

```bash
cmake -S whistle-ptt -B whistle-ptt/build
cmake --build whistle-ptt/build
ctest --test-dir whistle-ptt/build --output-on-failure
```

Pinned Cactus artifacts: `third_party/cactus/PINNED.md`.
Optional build-host headers/libs: extract into `third_party/sysroot/` (gitignored) and CMake picks them up automatically.

## Install (CardputerZero)

```bash
sudo dpkg -i whistle-ptt_*_arm64.deb
systemctl --user enable --now whistle-ptt.service
```

Upgrade replaces the binary/unit; uninstall removes them without touching ZClaw.

## UX

| Chord | Behavior |
|-------|----------|
| Hold Ctrl+M | Mic + live transcript cloud |
| Release | Hide cloud; append paste if non-empty |
| Silence | No paste |
| Enter | Always manual |
