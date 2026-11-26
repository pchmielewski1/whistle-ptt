# Packaging smoke checklist (whistle-ptt)

Version under test: `0.1.0` (`whistle-ptt_0.1.0_arm64.deb`).

## On Spark (build host)

1. `./packaging/build-deb.sh` → artifact `packaging/whistle-ptt_0.1.0_arm64.deb`
2. `dpkg-deb -I packaging/whistle-ptt_0.1.0_arm64.deb` shows `Architecture: arm64`
3. `dpkg-deb -c …` lists `/usr/bin/whistle-ptt`, `/usr/share/whistle-ptt/`, systemd user unit

## On CardputerZero (install E2E)

1. Copy `.deb` to device (`scp`).
2. `sudo dpkg -i whistle-ptt_0.1.0_arm64.deb`
3. `systemctl --user daemon-reload`
4. `systemctl --user enable --now whistle-ptt.service`
5. `systemctl --user status whistle-ptt` → active (or activating without crash loop)
6. Confirm ZClaw still active (`systemctl --user status` / process list)
7. `sudo dpkg -r whistle-ptt`
8. Confirm unit removed / inactive; ZClaw untouched

## Notes

- Model path: `/usr/share/whistle-ptt/models/whistle.cact`
- Binary: `/usr/bin/whistle-ptt`
- Unit: `/usr/lib/systemd/user/whistle-ptt.service`
