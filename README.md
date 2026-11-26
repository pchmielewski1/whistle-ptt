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

## Install / upgrade (CardputerZero via `.deb`)

On Spark (build host), produce the package:

```bash
cd whistle-ptt
./packaging/build-deb.sh
# → packaging/whistle-ptt_0.1.0_arm64.deb
```

On the device (inside the labwc graphical user session):

```bash
sudo dpkg -i whistle-ptt_0.1.0_arm64.deb
systemctl --user daemon-reload
# Import display vars so the unit can reach Wayland/XWayland (PassEnvironment alone is not enough).
systemctl --user import-environment WAYLAND_DISPLAY DISPLAY XDG_RUNTIME_DIR
systemctl --user enable --now whistle-ptt.service
systemctl --user status whistle-ptt
```

The unit is `WantedBy=graphical-session.target` and starts after the graphical session. If the overlay cannot connect, re-run `import-environment` from a terminal inside labwc, then `systemctl --user restart whistle-ptt`.

Paths installed by the package:

| Path | Content |
|------|---------|
| `/usr/bin/whistle-ptt` | Daemon binary |
| `/usr/share/whistle-ptt/models/whistle.cact` | Whistle weights |
| `/usr/lib/systemd/user/whistle-ptt.service` | systemd `--user` unit |

Upgrade: install a newer `.deb` with `dpkg -i` (replaces binary/unit/weights).  
Uninstall: `sudo dpkg -r whistle-ptt` — removes unit and binaries without touching ZClaw.  
Smoke checklist: `packaging/SMOKE.md`.

## UX

| Chord | Behavior |
|-------|----------|
| Hold Ctrl+M | Mic + live transcript cloud |
| Release | Hide cloud; append paste if non-empty |
| Silence | No paste |
| Enter | Always manual |
