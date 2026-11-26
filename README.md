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
# postinst daemon-reload + reenable migrates WantedBy= symlinks; still import display from *your* session:
systemctl --user import-environment WAYLAND_DISPLAY DISPLAY XDG_RUNTIME_DIR
systemctl --user enable --now whistle-ptt.service
systemctl --user status whistle-ptt
```

The unit is `WantedBy=graphical-session.target`. On upgrade, postinst runs `systemctl --user reenable whistle-ptt.service` so enable symlinks move off `default.target.wants`, then `try-restart` / `start` so a live session does not stay stopped after `prerm` `disable --now`. Do **not** run `import-environment` via sudo/dpkg — only from a terminal inside labwc (otherwise display vars can be cleared). If the overlay cannot connect, re-import from the session, then `systemctl --user restart whistle-ptt`.

### Consume Ctrl+M (required for Enter-manual E2E)

The daemon observes the keyboard via evdev and does **not** `EVIOCGRAB` (grabbing CardputerZero’s single keyboard would risk breaking idle M-alone typing). Without a compositor bind, focused terminals may still treat Ctrl+M as CR/Enter during PTT hold.

Install the labwc no-op bind from [`packaging/labwc-ctrl-m-consume.xml`](packaging/labwc-ctrl-m-consume.xml):

1. Merge the `<keybind key="C-m">` / `<action name="None"/>` snippet into `~/.config/labwc/rc.xml` under `<keyboard>` (keep `<default/>` if present).
2. Reload: `labwc --reconfigure` (or re-enter the graphical session).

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
| Enter | Always manual (requires labwc Ctrl+M consume bind; see above) |

## E2E (CardputerZero)

Full checklist and recorded results: [`docs/e2e-cardputerzero.md`](docs/e2e-cardputerzero.md).

Quick path after `dpkg -i` (inside the labwc session):

```bash
systemctl --user import-environment WAYLAND_DISPLAY DISPLAY XDG_RUNTIME_DIR
systemctl --user enable --now whistle-ptt.service
systemctl --user status whistle-ptt
# Hold Ctrl+M → speak → release; confirm cloud + append paste; Enter stays manual
# (labwc C-m consume bind installed — see packaging/labwc-ctrl-m-consume.xml).
journalctl --user -u whistle-ptt -f
```


Model path: unit sets `WPTT_MODEL=/usr/share/whistle-ptt/models/whistle.cact` (override with env if needed).

Package runtime Depends include `libc++1` / `libc++abi1` (Cactus) and ALSA/Wayland/X11 paste libs. On this labwc image the live socket is typically `WAYLAND_DISPLAY=wayland-0`.
