# Whistle PTT Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.
>
> **Execution mode (human-specified):** local coding agent with **two parallel subagents** after Task 0. Do **not** use Python for the daemon. **Code + compile + unit tests + `.deb` build on an aarch64 build host**. **CardputerZero = install `.deb` + hardware E2E only** (mic/overlay/paste/ZClaw) — not for routine compilation (too slow / tight RAM).

**Goal:** Native always-on Whistle push-to-talk daemon (Ctrl+M → live cloud → append-paste on release) coexisting with ZClaw, shipped as an `arm64` `.deb`.

**Architecture:** One C/C++ daemon loads Cactus Whistle at start and keeps it resident. A PTT state machine (hotkey → mic chunks → Whistle stream → overlay text → paste-on-release) sits on thin adapters. Packaging installs binary + systemd user unit + pinned engine/weights via `.deb`.

**Tech Stack:** C11 or C++17; Cactus native engine + `whistle.cact`; ALSA or PipeWire capture; labwc/Wayland overlay + text inject; CMake; `systemd --user`; Debian packaging (`dpkg-deb` / `debhelper`).

**Spec:** `docs/superpowers/specs/2026-11-26-whistle-ptt-design.md`

## Pinned dependencies (DO NOT SEARCH — already on build host)

Full pin file: `whistle-ptt/third_party/cactus/PINNED.md`.

| What | Where / what to use |
|------|---------------------|
| **Build root** | `third_party/cactus/` (repo-relative) |
| Static lib | `…/linux-arm64/libcactus.a` |
| Header | `…/linux-arm64/cactus.h` |
| Runner | `…/linux-arm64/cactus` |
| Weights | `…/models/whistle.cact` |
| Silence WAV | `…/models/silence_1s.wav` |
| Engine pin | HF `Cactus-Compute/cactus` **`v4.0.0`** `releases/4.0.0/linux-arm64/` |
| Stream C API | `cactus_load`, `cactus_transcribe`, `cactus_stream_transcribe_process`, `cactus_stream_transcribe_stop` |
| Auto language | `language=NULL` |
| Runtime STT threads on device | prefer **2** |
| Device access | SSH to the CardputerZero (credentials stay out of git) |

Link (build host): `-I third_party/cactus/linux-arm64 -L third_party/cactus/linux-arm64 -lcactus -lpthread -lm -ldl`

**Task 1 must not invent fetch URLs** unless the build-host tree is missing; then re-download only from URLs/SHA256 in `PINNED.md`.

## Global Constraints

- Target runtime: CardputerZero aarch64, 512 MB RAM, labwc Wayland, mic ES8389 card 1.
- **Build host:** faster aarch64 machine (same ISA). Compile and produce `.deb` here.
- **Device:** install + E2E only via SSH; no routine `cmake --build` on the board.
- Language: C/C++ only for daemon and tests (no Python).
- STT: official Cactus Whistle only; auto language detect; model always loaded.
- UX: Ctrl+M hold; live cloud; release hides cloud; append paste; empty → no paste; never auto-Enter.
- Coexist with running ZeroClaw; do not modify ZClaw as the primary path.
- Distribute as versioned `.deb` (`arm64`); easy install/upgrade.
- Never commit device credentials or LAN addresses.

## Parallelism map (for the local coding agent)

| Phase | Who | Tasks |
|-------|-----|-------|
| Serial gate | one agent | **Task 0** (scaffold + public contracts) |
| Parallel | **Subagent A** | **Tasks 1–3** (Cactus + audio + hotkey/PTT core) |
| Parallel | **Subagent B** | **Tasks 4–6** (overlay + paste + systemd/`.deb`) |
| Serial integrate | one agent | **Task 7** (wire daemon main + on-device E2E) |

Subagent A must not edit overlay/paste/packaging files. Subagent B must not edit Cactus/audio/hotkey core beyond consuming headers from Task 0. Both may read the spec and this plan.

## Review Focus

- Silence / empty Whistle output → no keystrokes injected into focused app.
- Ctrl alone or M alone (no chord) → must not start PTT or swallow normal typing.
- Second PTT session appends after first paste (caret preserved / no full-field replace).
- ZClaw still running and usable while daemon idle with model loaded (no routine OOM).
- `.deb` upgrade replaces binary/unit without leaving a second conflicting service.

---

### Task 0: Scaffold + public contracts (SERIAL — both tracks wait on this)

**Files:**
- Create: `whistle-ptt/CMakeLists.txt`
- Create: `whistle-ptt/README.md`
- Create: `whistle-ptt/include/whistle_ptt/event.h`
- Create: `whistle-ptt/include/whistle_ptt/ptt.h`
- Create: `whistle-ptt/include/whistle_ptt/stt.h`
- Create: `whistle-ptt/include/whistle_ptt/audio.h`
- Create: `whistle-ptt/include/whistle_ptt/hotkey.h`
- Create: `whistle-ptt/include/whistle_ptt/overlay.h`
- Create: `whistle-ptt/include/whistle_ptt/paste.h`
- Create: `whistle-ptt/src/main.c` (stub `main` that returns 0)
- Create: `whistle-ptt/tests/test_ptt_state.c`
- Note: deps already documented in `whistle-ptt/third_party/cactus/PINNED.md` (no hunt for URLs)

**Interfaces:**
- Consumes: nothing in-repo yet; pins Cactus fetch instructions in `third_party/README.md`.
- Produces:
  - `enum wptt_event { WPTT_PTT_DOWN, WPTT_PTT_UP, WPTT_PARTIAL_TEXT, WPTT_FINAL_TEXT, WPTT_FATAL };`
  - `typedef struct { const char *text; int is_pending; } wptt_text_view;`
  - `typedef struct wptt_stt wptt_stt;` — `int wptt_stt_create(wptt_stt **out); void wptt_stt_destroy(wptt_stt *); int wptt_stt_start_utterance(wptt_stt *); int wptt_stt_feed_pcm_f32(wptt_stt *, const float *samples, size_t n); int wptt_stt_end_utterance(wptt_stt *, char **text_out);` (UTF-8; caller frees `text_out`; empty string or NULL means silence)
  - `typedef struct wptt_audio wptt_audio;` — open/close/start/stop capturing 16 kHz mono float chunks via callback
  - `typedef struct wptt_hotkey wptt_hotkey;` — start/stop watching Ctrl+M; callback on down/up
  - `typedef struct wptt_overlay wptt_overlay;` — `show`, `set_text`, `hide`
  - `typedef struct wptt_paste wptt_paste;` — `int wptt_paste_append(wptt_paste *, const char *utf8);` (no-op on NULL/empty)
  - `typedef struct wptt_ptt wptt_ptt;` — pure state machine driving the above (see Task 3)

- [ ] **Step 1: Write failing test `test_ptt_idle_ignores_empty_final`** in `tests/test_ptt_state.c` that links a stub PTT machine (even if implemented later) asserting empty final text does not call paste. For Task 0, create the test file with the assertion against a `wptt_ptt` API declared in `ptt.h` and expect link/fail until Task 3.

- [ ] **Step 2: Add headers + stub `main` + CMake that builds `whistle-ptt` and `test_ptt_state` targets**

- [ ] **Step 3: On Spark build host, configure & build stubs**

Run: `cmake -S whistle-ptt -B whistle-ptt/build && cmake --build whistle-ptt/build`
Expected: targets build; stub main exits 0

- [ ] **Step 4: Commit**

```bash
git add whistle-ptt docs/superpowers/specs/2026-11-26-whistle-ptt-design.md docs/superpowers/plans/2026-11-26-whistle-ptt-implementation.md
git commit -m "chore: scaffold whistle-ptt contracts and build"
```

---

### Task 1: Cactus Whistle adapter (SUBAGENT A)

**Files:**
- Create: `whistle-ptt/src/stt_cactus.c`
- Create: `whistle-ptt/tests/test_stt_silence.c`
- Modify: `whistle-ptt/CMakeLists.txt` (link `third_party/cactus/linux-arm64`; `WHISTLE_CACT=third_party/cactus/models/whistle.cact`)
- Optional: `whistle-ptt/scripts/fetch_cactus_arm64.sh` — **only** mirrors URLs/SHA256 from `third_party/cactus/PINNED.md` (deps already present on build host)

**Interfaces:**
- Consumes: `wptt_stt` API from Task 0; **`cactus.h` / `libcactus.a` from `whistle-ptt/third_party/cactus/`** (see Pinned dependencies).
- Produces: working `wptt_stt_*` via `cactus_load` + `cactus_stream_transcribe_*` / `cactus_transcribe`; `language=NULL`; model loaded in `wptt_stt_create` and kept until destroy.

- [ ] **Step 1: Write failing test `test_stt_silence_yields_empty`** — feed near-silent PCM (or `silence_1s.wav` samples); `wptt_stt_end_utterance` returns empty/NULL text without crash.

- [ ] **Step 2: Run test — expect FAIL (no implementation)**

Run: `ctest --test-dir whistle-ptt/build -R test_stt_silence -V` (or binary path CMake defines)
Expected: FAIL

- [ ] **Step 3: Implement `stt_cactus.c`** against pinned `libcactus.a` only (no reimplemented ASR). Use `--threads`-equivalent **2** if exposed; otherwise document.

- [ ] **Step 4: On build host, rebuild, run `test_stt_silence`** (no pip/Python)

Expected: PASS; note RSS after `wptt_stt_create` in a short note under `whistle-ptt/docs/`

- [ ] **Step 5: Commit**

```bash
git add whistle-ptt/src/stt_cactus.c whistle-ptt/tests/test_stt_silence.c whistle-ptt/CMakeLists.txt whistle-ptt/third_party/cactus/
git commit -m "feat: cactus whistle stt adapter with silence handling"
```

---

### Task 2: Mic capture 16 kHz mono (SUBAGENT A)

**Files:**
- Create: `whistle-ptt/src/audio_alsa.c` (or `audio_pipewire.c` if builder picks PW; one file only)
- Create: `whistle-ptt/tests/test_audio_format.c`
- Modify: `whistle-ptt/CMakeLists.txt`

**Interfaces:**
- Consumes: `wptt_audio` from Task 0.
- Produces: capture that delivers ~1 s float32 mono 16 kHz chunks on start/stop boundaries suitable for `wptt_stt_feed_pcm_f32`.

- [ ] **Step 1: Write `test_audio_format_is_16k_mono_f32`** (unit test on conversion helpers or mock device)

- [ ] **Step 2: Run — expect FAIL**

- [ ] **Step 3: Implement capture against ES8389 (card 1 / default capture)**

- [ ] **Step 4: Unit/format tests on build host PASS; mic energy smoke is deferred to device E2E (Task 7) unless a USB/loopback mic exists on Spark**

- [ ] **Step 5: Commit**

```bash
git add whistle-ptt/src/audio_*.c whistle-ptt/tests/test_audio_format.c whistle-ptt/CMakeLists.txt
git commit -m "feat: 16 kHz mono mic capture for whistle ptt"
```

---

### Task 3: Hotkey Ctrl+M + PTT state machine (SUBAGENT A)

**Files:**
- Create: `whistle-ptt/src/hotkey_evdev.c` (or compositor-bind helper; one primary impl)
- Create: `whistle-ptt/src/ptt.c`
- Modify: `whistle-ptt/tests/test_ptt_state.c` (complete cases)
- Modify: `whistle-ptt/CMakeLists.txt`

**Interfaces:**
- Consumes: `wptt_hotkey`, `wptt_audio`, `wptt_stt`, `wptt_overlay`, `wptt_paste` APIs (overlay/paste may be stubs linked from Task 0 or fakes in tests).
- Produces:
  - `wptt_ptt_create(...)` / `wptt_ptt_destroy` / `wptt_ptt_on_event`
  - On `PTT_DOWN`: start audio + `wptt_stt_start_utterance` + `overlay_show`
  - On partial text: `overlay_set_text`
  - On `PTT_UP`: stop audio + `end_utterance` + `overlay_hide` + `paste_append` only if non-empty

- [ ] **Step 1: Extend tests**
  - `test_ptt_idle_ignores_empty_final` (paste not called)
  - `test_ptt_release_pastes_nonempty`
  - `test_ptt_second_session_appends` (paste called twice with two finals; no clear/replace API)

- [ ] **Step 2: Run — expect FAIL**

- [ ] **Step 3: Implement `ptt.c` + hotkey down/up for Ctrl+M** without breaking single-key M when Ctrl not held

- [ ] **Step 4: Run PTT unit tests — expect PASS**

- [ ] **Step 5: Commit**

```bash
git add whistle-ptt/src/ptt.c whistle-ptt/src/hotkey_*.c whistle-ptt/tests/test_ptt_state.c
git commit -m "feat: ctrl+m ptt state machine and hotkey"
```

---

### Task 4: Live transcript cloud overlay (SUBAGENT B)

**Files:**
- Create: `whistle-ptt/src/overlay_wayland.c`
- Create: `whistle-ptt/tests/test_overlay_text_trunc.c`
- Modify: `whistle-ptt/CMakeLists.txt`

**Interfaces:**
- Consumes: `wptt_overlay` from Task 0; Wayland display from user session (`WAYLAND_DISPLAY`).
- Produces: compact cloud on 320×170; `set_text` updates; `hide` destroys/hides on release.

- [ ] **Step 1: Write `test_overlay_text_trunc_fits_screen`** for truncation helper used by overlay (exact max chars/lines chosen by builder, asserted in test)

- [ ] **Step 2: Run — expect FAIL**

- [ ] **Step 3: Implement layer-shell (or minimal wlroots-friendly) overlay**

- [ ] **Step 4: Build-host compile of overlay; visual 320×170 check on CardputerZero in Task 7 (or optional scp of `overlay_demo` binary only)**

- [ ] **Step 5: Commit**

```bash
git add whistle-ptt/src/overlay_wayland.c whistle-ptt/tests/test_overlay_text_trunc.c
git commit -m "feat: wayland live transcript cloud overlay"
```

---

### Task 5: Append-paste into focused client (SUBAGENT B)

**Files:**
- Create: `whistle-ptt/src/paste_wtype.c` (or equivalent single impl)
- Create: `whistle-ptt/tests/test_paste_empty_noop.c`
- Modify: `whistle-ptt/CMakeLists.txt`
- Create: `whistle-ptt/docs/paste-notes.md` (how verified against terminal + ZClaw)

**Interfaces:**
- Consumes: `wptt_paste` API.
- Produces: UTF-8 append at caret; empty/NULL → return 0 with no injection; never sends Enter/Return.

- [ ] **Step 1: Write `test_paste_empty_noop`** and `test_paste_rejects_enter_control` (ensure implementation path does not synthesize KEY_ENTER)

- [ ] **Step 2: Run — expect FAIL**

- [ ] **Step 3: Implement paste append**

- [ ] **Step 4: Build-host unit tests PASS; focused terminal/ZClaw paste verify on CardputerZero during Task 7 (document in `paste-notes.md`)**

- [ ] **Step 5: Commit**

```bash
git add whistle-ptt/src/paste_*.c whistle-ptt/tests/test_paste_empty_noop.c whistle-ptt/docs/paste-notes.md
git commit -m "feat: append paste into focused wayland client"
```

---

### Task 6: systemd user unit + `.deb` packaging (SUBAGENT B)

**Files:**
- Create: `whistle-ptt/systemd/whistle-ptt.service`
- Create: `whistle-ptt/packaging/debian/control`
- Create: `whistle-ptt/packaging/debian/rules` (or `packaging/build-deb.sh`)
- Create: `whistle-ptt/packaging/debian/postinst`
- Create: `whistle-ptt/packaging/debian/prerm`
- Create: `whistle-ptt/packaging/debian/changelog`
- Modify: `whistle-ptt/README.md` (install/upgrade via `.deb`)

**Interfaces:**
- Consumes: installed binary path (e.g. `/usr/bin/whistle-ptt`), model/engine paths under `/usr/share/whistle-ptt/` or documented cache with checksums.
- Produces: `whistle-ptt_0.1.0_arm64.deb` (version may bump); `systemctl --user enable --now whistle-ptt.service` after install.

- [ ] **Step 1: Write packaging smoke checklist as `packaging/SMOKE.md`** (dpkg -i, unit active, dpkg -r cleans unit)

- [ ] **Step 2: Implement unit + deb metadata; build `.deb` on Spark build host**

Run: documented `./packaging/build-deb.sh` (or `dpkg-buildpackage`)
Expected: `.deb` artifact for `arm64` under `whistle-ptt/packaging/` or `build/`

- [ ] **Step 3: Copy `.deb` to CardputerZero; `sudo dpkg -i …` then `systemctl --user status whistle-ptt`**

Expected: active (or activating without crash loop); ZClaw still active

- [ ] **Step 4: Commit packaging (not the binary blob if huge weights policy says fetch-on-install — follow design open item; prefer pinned fetch in postinst with sha256)**

```bash
git add whistle-ptt/systemd whistle-ptt/packaging whistle-ptt/README.md
git commit -m "feat: systemd unit and arm64 deb packaging"
```

---

### Task 7: Integrate daemon main + on-device E2E (SERIAL — after A and B)

**Files:**
- Modify: `whistle-ptt/src/main.c`
- Modify: `whistle-ptt/README.md` (E2E steps)
- Create: `whistle-ptt/docs/e2e-cardputerzero.md`

**Interfaces:**
- Consumes: all modules from Tasks 1–6.
- Produces: production `main` wiring create → run loop → destroy; logs to journald.

- [ ] **Step 1: Wire `main.c`**: load STT once; register hotkey; on events drive `wptt_ptt`

- [ ] **Step 2: Rebuild `.deb` on build host if needed; copy + install on CardputerZero**

- [ ] **Step 3: E2E checklist (record results in `e2e-cardputerzero.md`)**
  - ZClaw running
  - Hold Ctrl+M → cloud updates
  - Release → cloud gone; text appended in focus
  - Silence → no paste
  - Second hold appends
  - Enter still manual
  - Note daemon RSS beside ZClaw

- [ ] **Step 4: Commit**

```bash
git add whistle-ptt/src/main.c whistle-ptt/docs/e2e-cardputerzero.md whistle-ptt/README.md
git commit -m "feat: integrate whistle-ptt daemon and document e2e"
```

---

## Handoff notes for the coding agent

1. Read spec + this plan + `whistle-ptt/third_party/cactus/PINNED.md` before spawning subagents.  
2. Finish **Task 0** alone; then spawn **Subagent A (Tasks 1–3)** and **Subagent B (Tasks 4–6)** in parallel.  
3. **All compile/unit-test/`.deb` work on the aarch64 build host**; SSH to CardputerZero only for `dpkg -i` and hardware E2E.  
4. Merge/rebase carefully; run **Task 7** only when both tracks’ tests pass.  
5. Never commit device credentials; large cactus blobs stay gitignored on the build host and ship inside `.deb`.  
6. Prefer Cactus upstream APIs (`cactus_stream_transcribe_*`); do not invent a new model.
