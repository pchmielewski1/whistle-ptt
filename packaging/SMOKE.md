# Packaging smoke checklist (whistle-ptt)

Version under test: `0.1.0` (`whistle-ptt_0.1.0_arm64.deb`).

## On Spark (build host)

1. `./packaging/build-deb.sh` → artifact `packaging/whistle-ptt_0.1.0_arm64.deb`
2. `dpkg-deb -I packaging/whistle-ptt_0.1.0_arm64.deb` shows `Architecture: arm64`
3. `dpkg-deb -c …` lists `/usr/bin/whistle-ptt`, `/usr/share/whistle-ptt/`, systemd user unit

## On CardputerZero (install E2E)

1. Copy `.deb` to device (`scp`).
2. `sudo dpkg -i whistle-ptt_0.1.0_arm64.deb`
3. From a shell **inside the labwc session** (not via sudo):
   - `systemctl --user import-environment WAYLAND_DISPLAY DISPLAY XDG_RUNTIME_DIR`
   - `systemctl --user enable --now whistle-ptt.service`
4. After upgrade: confirm enable symlink is under `graphical-session.target.wants` (postinst `reenable`), and the unit is running again (postinst `try-restart` / `start` when enabled). Or run:
   `systemctl --user reenable whistle-ptt.service && systemctl --user start whistle-ptt.service`
5. `systemctl --user status whistle-ptt` → active (or activating without crash loop)
6. Confirm `systemctl --user show-environment` lists `WAYLAND_DISPLAY` / `DISPLAY`
7. Confirm ZClaw still active (`systemctl --user status` / process list)
8. `sudo dpkg -r whistle-ptt`
9. Confirm unit removed / inactive; ZClaw untouched

## Notes

- Model path: `/usr/share/whistle-ptt/models/whistle.cact`
- Binary: `/usr/bin/whistle-ptt`
- Unit: `/usr/lib/systemd/user/whistle-ptt.service` (`WantedBy=graphical-session.target`)
- Display env: unit uses `PassEnvironment=`; **user graphical session** must `import-environment` (never from postinst/sudo — that can unset vars).
- Upgrade: postinst `daemon-reload` + `reenable` migrates wants links after `WantedBy=` changes, then `try-restart` and `start` if enabled (prerm `disable --now` had stopped the unit).
- Ctrl+M consume: merge `packaging/labwc-ctrl-m-consume.xml` into `~/.config/labwc/rc.xml` and `labwc --reconfigure` (daemon does not EVIOCGRAB).
