# E2E — CardputerZero (`pi@192.168.1.13`)

Date: 2026-11-26  
Package: `whistle-ptt_0.1.0_arm64.deb`  
BASE (pre-Task-7): `1f069d5`

## Method

- Build/package on Spark; `scp` + `sudo dpkg -i` on device.
- Enable/start `whistle-ptt.service` as the graphical session user; import
  `WAYLAND_DISPLAY` / `DISPLAY` / `XDG_RUNTIME_DIR` into systemd `--user`.
- **Physical Ctrl+M cannot be fully automated over SSH.** Synthetic holds were
  injected by writing `EV_KEY` events to `/dev/input/event3` (`tca8418c`).
  Live cloud pixels and caret paste still need a human at the panel.
- **Enter-manual E2E requires the labwc Ctrl+M consume bind.** Merge
  `packaging/labwc-ctrl-m-consume.xml` (`C-m` → `None`) into
  `~/.config/labwc/rc.xml`, then `labwc --reconfigure`. The daemon only
  observes evdev (no `EVIOCGRAB`); without this bind, focused terminals may
  still see Ctrl+M as CR/Enter while PTT holds.

## Checklist

| # | Check | Result |
|---|-------|--------|
| 1 | ZClaw running | **PASS** — `zeroclaw.service` active; PID ~1061 |
| 2 | Hold Ctrl+M → cloud updates | **PARTIAL** — synthetic hold → `PTT down` OK; overlay connects on `wayland-0` (show succeeds). Live glyph updates with speech not visually confirmed over SSH |
| 3 | Release → cloud gone; text appended | **PARTIAL** — synthetic `PTT up` OK (hide path runs). Caret paste needs focused client + spoken audio; not visually confirmed over SSH |
| 4 | Silence → no paste | **PASS (best-effort)** — silent synthetic hold/up with no `PTT up failed`; paste path no-ops on empty (unit-tested) |
| 5 | Second hold appends | **PASS (path)** — second synthetic hold logged `PTT down` / `PTT up` cleanly |
| 6 | Enter still manual | **PASS (by design + session config)** — paste never plans Return (`test_paste_empty_noop`); physical hold needs labwc `C-m` consume bind (`packaging/labwc-ctrl-m-consume.xml`) so the chord itself is not delivered as CR |
| 7 | Daemon RSS beside ZClaw | **PASS** — see below |

## Automated verification (SSH)

```
systemctl --user is-active whistle-ptt  → active
systemctl --user is-active zeroclaw     → active
whistle-ptt RSS ≈ 42360 KiB (~41 MiB) after model load + holds
zeroclaw    RSS ≈  9056 KiB (~9 MiB)
```

Logs (synthetic silence hold ×2):

```
whistle-ptt: starting
whistle-ptt: stt model loaded
whistle-ptt: ready (Ctrl+M hold = PTT)
whistle-ptt: PTT down
whistle-ptt: PTT up
whistle-ptt: PTT down
whistle-ptt: PTT up
```

Mic: ES8389 via `plughw:1,0` (hw is S24/S32-only; plug converts to S16 @ 16 kHz).  
Display: labwc accepts **`WAYLAND_DISPLAY=wayland-0`** (`wayland-1` exists but refuses connect).  
Runtime deps: `libc++1` + `libc++abi1` (declared in package `Depends`).

## Manual hold notes

On-device keyboard: hold **Ctrl+M**, speak, release. Confirm live cloud text,
append at caret, silence no-op, second hold appends, Enter not auto-sent.

Before Enter-manual checks: install
[`packaging/labwc-ctrl-m-consume.xml`](../packaging/labwc-ctrl-m-consume.xml)
into `~/.config/labwc/rc.xml` and reconfigure labwc. With a focused terminal,
Ctrl+M must not insert CR / submit while PTT is held; M alone when idle must
still type `m`.

## Concerns

- Session must `import-environment` with the **live** Wayland socket (`wayland-0`
  on this image). Wrong `WAYLAND_DISPLAY` → overlay connect fails → PTT down fails.
- Without the labwc `C-m` consume bind, focused clients still receive Ctrl+M
  (terminals → CR). Daemon will not `EVIOCGRAB` the single keyboard.
- First boot after install needs `libc++1` (pulled by `Depends` when using apt/dpkg
  with network; bare `dpkg -i` alone does not fetch recommends/depends automatically
  unless satisfied).
- Synthetic EV_KEY inject ≠ proof of on-screen cloud glyphs or caret paste.
