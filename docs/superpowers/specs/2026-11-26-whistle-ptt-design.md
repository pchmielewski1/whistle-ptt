# CardputerZero Whistle PTT — design

**Date:** 2026-11-26  
**Hardware target:** M5Stack CardputerZero (Raspberry Pi CM0 / BCM2837, aarch64, 512 MB RAM)  
**Status:** approved for planning (implementation via local agents; packaging = `.deb`)

## Intent

A background daemon on CardputerZero that turns speech into text with **Cactus Whistle**, so the user can dictate into **whatever currently has keyboard focus** (ZClaw chat, terminal, or another text field) without leaving the running ZClaw session.

Push-to-talk is **Ctrl+M**. While held, a small on-screen cloud shows live transcription. On release, the cloud disappears and the final transcript is pasted at the caret. **Enter is never sent automatically** — the user edits and submits.

## Why now

ZClaw is already the daily agent on this pocket Linux device. Typing long prompts on the 46-key keyboard is slow. On-device STT that coexists with ZClaw unlocks faster interaction and is a reusable open project for this hardware class.

## Goals

1. **Always-on native daemon** (C/C++) using the **official Cactus engine + Whistle weights** — do not reimplement the model.
2. **Coexist with ZClaw**: ZClaw stays running; Whistle daemon is a separate process.
3. **Global Ctrl+M** push-to-talk (hold to speak, release to commit).
4. **Live preview cloud** on the 320×170 display while Ctrl+M is held (`cactus` stream / equivalent native streaming).
5. **Paste into focused surface**: append at caret (ZClaw, terminal, or other Wayland/X clients under labwc).
6. **Language: auto-detect** (Whistle’s en/de/fr/es/it/nl/pl) — not locked to Polish; multiple users.
7. **Silence / empty model output → paste nothing** (cloud goes away; input field unchanged).
8. **Build on a fast aarch64 host**: code, compile, unit tests, produce `arm64` `.deb`. CardputerZero is for **install + hardware E2E only** (too slow / RAM-tight for routine compiles). Same ISA → no cross-compile needed.
9. **Ship as a `.deb` package** so install/upgrade on CardputerZero is `apt install` / `dpkg -i` / apt upgrade friendly (versioned package, systemd unit, model/engine paths, uninstall clean).

## Non-goals

- Auto-sending the message (no synthetic Enter / “submit”).
- Cloud / network STT (Whistle runs locally).
- Replacing ZClaw’s UI or forking ZClaw as the primary path.
- Python production daemon (Python is out of scope even for smoke tests).
- Always-on open mic / wake-word mode (PTT only).
- Perfect desktop IME parity on every app; best-effort paste into focused text.

## Anti-goals (failure even if “it works”)

- Daemon so heavy that ZClaw OOMs or becomes unusable.
- Reinventing ASR instead of using Cactus artifacts.
- Stealing ordinary `M` / typing while not holding the chord incorrectly, or breaking ZClaw’s normal keyboard use when PTT is idle.
- Pasting garbage on silence or noise floor.

## Agreed UX

| Step | Behavior |
|------|----------|
| Idle | Daemon running; Whistle model kept **loaded** (always online). No cloud. |
| Press & hold Ctrl+M | Start capture from board mic (ES8389 / PipeWire/Pulse). Show **cloud** with live transcript (committed + optional pending). |
| Hold | Cloud updates as stream commits text. User watches; no edit in cloud required. |
| Release Ctrl+M | Stop capture; finalize stream; **hide cloud**; if transcript non-empty, **append-paste** at caret of focused client; if empty, paste nothing. |
| After paste | User may edit in the target field, hold Ctrl+M again to append more, then press Enter themselves to send (e.g. in ZClaw). |

## Constraints (verified / assumed)

| Constraint | Detail |
|------------|--------|
| SoC / RAM | CM0 aarch64, 512 MB physical (~350 MB visible); ZClaw already resident. |
| Display | 320×170 ST7789; cloud must stay compact. |
| Session | User graphical session: **labwc** (Wayland), PipeWire/Pulse present; keyboard TCA8418 via evdev. |
| Audio | Capture device: ALSA `ES8389-Audio` (card 1). |
| STT | Cactus Whistle ~16.9 MB weights + native engine; **16.9 MB ≠ process RSS** — RSS includes engine, activations, audio buffers. Prefer C to keep RSS low vs Python. |
| Model residency | **Always loaded** in the daemon (user preference). Measure RSS on device; if OOM, document mitigation (builder may propose unload-after-idle only with explicit approval). |
| Toolchain | Compile on **Spark build host** (aarch64). Device = install/E2E only. |
| Upstream | Use Cactus-Compute engine + Whistle (Apache-2.0). Thin project wrapper only. |
| Prefetched deps | Build host: `third_party/cactus/` (`linux-arm64` v4.0.0 + `whistle.cact`). Pins: `PINNED.md`. |

## Architecture (how)

```
┌─────────────────────────────────────────────────────────┐
│  whistle-ptt (native daemon, systemd --user)            │
│  ┌─────────────┐  ┌──────────────┐  ┌────────────────┐  │
│  │ hotkey grab │→ │ mic capture  │→ │ Cactus Whistle │  │
│  │ Ctrl+M PTT  │  │ 16 kHz mono  │  │ load + stream  │  │
│  └─────────────┘  └──────────────┘  └───────┬────────┘  │
│         │                  preview text      │          │
│         │         ┌──────────────────────────┘          │
│         ▼         ▼                                     │
│  ┌─────────────┐  ┌──────────────────────────────────┐  │
│  │ cloud overlay│  │ on release: paste append at focus │  │
│  │ (Wayland/layer│ │ (wtype / virtual keyboard / etc.) │  │
│  └─────────────┘  └──────────────────────────────────┘  │
└─────────────────────────────────────────────────────────┘
         concurrently: zeroclaw daemon (unchanged)
```

### Components (builder chooses libraries within these boundaries)

1. **Cactus integration**  
   - Fetch/pin official `linux-arm64` (or `manylinux2014_aarch64`) engine + `whistle.cact`.  
   - Link against their C API (`cactus_load` / transcribe / stream equivalents as documented upstream).  
   - No reimplementation of mel/encoder/decoder.

2. **Hotkey**  
   - System-wide Ctrl+M hold/release without breaking normal typing when idle.  
   - Prefer a method that works under labwc + the board keyboard (evdev and/or compositor bind — builder picks after spike on device).

3. **Audio**  
   - Capture while held; feed ~1 s chunks into Whistle stream API; 16 kHz mono float as required by Whistle.

4. **Cloud UI**  
   - Small overlay readable on 320×170; updates during hold; destroyed on release.  
   - Builder chooses Wayland layer-shell / simple wlroots-friendly overlay; keep dependency surface small.

5. **Paste**  
   - Append at caret of focused window (not replace whole buffer).  
   - Empty transcript → no paste.  
   - Mechanism left to builder (e.g. `wtype`, virtual keyboard, Wayland text-input) after verifying ZClaw and terminal accept injection.

6. **Lifecycle**  
   - `systemd --user` unit; starts after graphical session; restarts on crash; loads model at start and keeps it.

7. **Packaging (`.deb`)**  
   - Primary distribution artifact is a **Debian package** (`arm64`) built on the Spark build host.  
   - Package installs binary, systemd user unit, and pinned Cactus engine/weights (or a postinst fetch with checksums — builder chooses; upgrades must be one-command).  
   - Versioned (`whistle-ptt_X.Y.Z_arm64.deb`); `dpkg -i` / later apt repo if published.  
   - Uninstall removes unit and binaries without breaking ZClaw.

## Repository layout (initial intent)

```
cardputerzero/
  docs/superpowers/specs/2026-11-26-whistle-ptt-design.md  # this file
  docs/…                                                   # hardware notes / skills as today
  skills/…                                                 # ZeroClaw skills (existing)
  whistle-ptt/                                             # (after approval) native project
    README.md
    CMakeLists.txt / Makefile
    src/
    systemd/whistle-ptt.service
    packaging/debian/                                      # deb control, rules, postinst
  third_party/                                             # fetch scripts + pins; not necessarily vendored blobs
```

Exact build system and file names: **builder’s call**.

## Success criteria

- ZClaw running; Ctrl+M hold shows cloud with updating text; release pastes into focused ZClaw or terminal input; Enter still manual.  
- Second Ctrl+M appends further text.  
- Silence → no paste.  
- Language auto-detected for supported languages.  
- Daemon survives idle alongside ZClaw without routine OOM (measured).  
- `.deb` built on Spark aarch64; documented enough to reproduce and later push to GitHub.  
- Installable/upgradable via **`.deb`** on the board; E2E verified there.

## Open items left to the builder

- Exact Cactus C headers/symbols for streaming on the pinned engine version.  
- Hotkey capture approach under labwc.  
- Overlay toolkit choice.  
- Paste injection approach verified against ZClaw’s actual input widget.  
- Measured RSS/CPU with model always loaded; thread count capped for CM0.  
- Deb layout: whether weights ship inside the `.deb` or download-on-install with pinned hashes.

## Decisions already made (do not reopen without asking)

- Native **C/C++ only** for the daemon (no Python path).  
- Model **always online** in the daemon.  
- **Auto** language detection.  
- **Append** paste; no auto-Enter.  
- Cloud **vanishes** on release when pasting (or when empty).  
- Upstream **Cactus Whistle**, not a from-scratch ASR.  
- Develop/compile on **Spark**; CardputerZero = install + E2E; GitHub later if it works.  
- Distribute as **`.deb`** for install/upgrade.

## References

- https://cactuscompute.com/blog/whistle  
- https://cactuscompute.com/blog/whistle-best-practices (`stream` semantics)  
- Local hardware skill / docs: `skills/hardware/cardputer-zero/SKILL.md`, `docs/m5stack-cardputerzero.md`
