# main.c refactor (purity / DRY / stack) — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.
>
> **Status:** IMPLEMENTED (Tasks 1–5) — awaiting human commit if desired.
>
> **Skills used:** writing-plans · the-fool (Pre-mortem, You-choose auto) · debugging-wizard (verification gates) · subagent-driven-development (execution)

**Goal:** Refactor `src/main.c` for DRY helpers (A), file-scope scratch buffers (B), public `WPTT_STT_PARTIAL_CAP` (C), ring + app context structs via callback `user` (D), and C-style polish (E) — with **zero intentional behavior change** except the accepted Amend: larger ring (`WPTT_CHUNK_Q = 64`) and `bool` ready/pending flags.

**Architecture:** Keep the existing main-thread STT contract and mutex-bridged audio/hotkey edges. Collapse duplicated pop/feed/partial into helpers. Move large PCM/partial scratch off the call stack into file-scope statics. Package ring state and pending edges into structs; pass a long-lived `static wptt_app g_app` (ring **embedded**) through `user` instead of bare globals. Never place `g_app` / the ring on `main`'s stack. **Spark = build + `ctest` only.** Live audio verification plays sound **on CardputerZero** (`aplay` / `speaker-test` / speech into mic) — not on the local Spark host.

**Tech Stack:** C11 (`stdbool.h` / `bool`), pthreads, existing `whistle_ptt/*` adapters, CMake/`ctest` on Spark; on-device ALSA speaker/mic on CardputerZero.

**Spec:** `docs/superpowers/specs/2026-12-04-main-c-refactor-design.md` (companion; may be written in parallel — executors read both when present).

## Global Constraints

- No behavior change beyond the accepted Amend: PTT down/up, flush-before-UP, drop counter, soft-fail feed, partial overlay path, cleanup order stay the same; ring depth becomes 64 (~4 MiB BSS, ~60 s of 1 s chunks).
- STT load/start/feed/stop remains **main thread only**.
- Ring storage stays **static duration** (BSS/data), never automatic storage inside `main`.
- `static wptt_app g_app` with ring **embedded**; never stack, never heap for the ring.
- Public header change limited to `include/whistle_ptt/stt.h` for `WPTT_STT_PARTIAL_CAP`.
- `stdbool.h` / `bool` for ready / pending flags (human chose bool).
- `nanosleep` only in `main.c` (do not touch other files' `usleep`).
- Execution: **subagent-driven-development** after plan acceptance.
- **Commits: SKIP unless human explicitly asks** — every task's commit step is optional/skip by default.
- Done requires: full `ctest` on Spark **and** CardputerZero E2E with **on-device** speaker/sound into the mic (`aplay` / `speaker-test` / speak). Do **not** treat Spark speaker/loopback as the acceptance audio path.

## Review Focus (most likely to bite)

1. Hold ≥5 s with live partials → no drop of first second; flush on release still feeds remaining chunks.
2. Queue full (`WPTT_CHUNK_Q` = 64) → WARNING count still logs and resets on UP.
3. STT feed soft-fail → session continues; UP still ends utterance.
4. SIGINT during ACTIVE → cleanup nulls context under mutex before destroy; no use-after-free in callbacks.
5. Clip-mode DOWN path still shows existing partial / "..." when `wptt_stt_last_partial` returns non-empty.

---

## Locked decisions (acceptance)

| Item | Decision |
|------|----------|
| Scope A–E | **ACCEPTED** — all in |
| Amend | **RESOLVED** — keep D; Amend = `bool` flags + `WPTT_CHUNK_Q = 64` + **CardputerZero** speaker tests (not dropping D; not Spark audio) |
| F1 mitigation (no ring on stack) | **ACCEPTED** — `static wptt_app g_app` with embedded ring |
| Task order | **ACCEPTED** — C → A/B → D → E → verify |
| Flags | **ACCEPTED** — `#include <stdbool.h>` / `bool` for ready/pending |
| Ring size | **ACCEPTED** — `WPTT_CHUNK_Q = 64` (~4 MiB BSS); comment ~60 s buffer |
| `nanosleep` | **ACCEPTED** — only in `main.c` |
| Execution | **ACCEPTED** — subagent-driven-development |
| Commits | **ACCEPTED** — do not commit unless human asks |
| Verification | **ACCEPTED** — Spark `ctest` + CardputerZero on-device speaker/E2E required for done |
| Implement now | Wait for explicit start after plan review |

---

## the-fool — Pre-mortem (auto mode)

**Mode selection:** Cursor has no `AskUserQuestion`. User asked to run the-fool on the A–E package → treated as **You choose**.  
**Auto-recommend:** **Pre-mortem Analysis** (architecture / about-to-commit refactor). Secondary (optional later): Red Team on callback lifetime.

### Steelmanned thesis

Refactoring `main.c` with A–E yields clearer, more idiomatic C (named constants, struct-shaped ring, `user` context, less stack pressure, one place for pop/publish) while preserving the daemon’s real-time PTT semantics on CardputerZero (where audio acceptance runs).

### Failure narratives (ranked)

| # | Likelihood × Impact | Narrative |
|---|---------------------|-----------|
| F1 | **High × High** | `wptt_app` embeds `float samples[64][16000]` and is declared as a local in `main` → ~4 MiB stack → crash/silent corruption on aarch64 512 MB device. Root assumption wrong: “struct packaging = stack-friendly.” |
| F2 | **Med × High** | Big-bang A+B+C+D+E in one edit breaks flush/UP ordering or drop accounting; hard to bisect because helpers change control flow. Detected when long hold truncates or WARNING disappears. |
| F3 | **Med × Med** | Static scratch `s_pcm` / `s_partial` shared by helpers; a future second STT consumer or nested call clobbers partial mid-`overlay_set_text` copy. Today single-threaded main OK; assumption “always main-only” not enforced. |
| F4 | **Low × High** | Callbacks keep `user` → `wptt_app *` after `cleanup` zeros / frees app while audio thread still in `audio_chunk_cb` → UAF. Root: stop/join order vs nulling. |
| F5 | **Low × Low** | `nanosleep` / `logf` polish introduces subtle timing or format bugs mistaken for “refactor regression.” |

### Inversion (what would guarantee failure)

- Put the ring on the stack.
- Change feed/flush order while extracting helpers.
- Free/null app before `wptt_audio_close` / `wptt_hotkey_close`.
- Ship without full Spark `ctest` + CardputerZero on-device speaker/PTT hold.

### Mitigations baked into tasks (F1–F5)

- **F1:** `struct wptt_chunk_ring` embedded in `struct wptt_app`; both live as **`static wptt_app g_app`** (file-scope). Document in code comment: never stack; ~4 MiB BSS for Q=64.
- **F2:** Task order **C → A/B → D → E → verify**; each task ends with build/`ctest`; no big-bang single edit.
- **F3:** Helpers only called from main loop / `drain_*`; comment `/* main-thread scratch */`.
- **F4:** Cleanup: stop hotkey → stop audio path via existing destroy order; clear `user`-visible pointers under mutex **before** destroy; keep same order as today.
- **F5:** `nanosleep` exactly 5 ms in `main.c` only; logging keeps same message text where possible.

### Early warning signs

- Binary size / `size` of `.bss` jumps unexpectedly **down** while stack frames grow (ring accidentally moved).
- `ctest` pass but CardputerZero: first syllable cut / no overlay update / missing drop WARNING.
- `.bss` not ~4 MiB class after Q=64 (wrong constant or ring not static).

---

## debugging-wizard — Verification gates (no guess-fix)

Apply on any failure after implementation (Reproduce → Isolate → Hypothesize-and-test → Fix → Prevent):

1. **Reproduce** — exact hold length, clip vs live mode, stderr lines; on CardputerZero note `aplay`/`speaker-test` / mic device used.
2. **Isolate** — single hypothesis (queue pop vs feed vs partial publish vs cleanup vs ring depth).
3. **Evidence** — compare pre/post logs; optional `fprintf` of `q.count` under mutex (remove before any commit the human requests).
4. **Tools** — full Spark `ctest`; CardputerZero journal + on-device speaker/mic; if crash: backtrace / `ulimit -s` for F1; `readelf -S` / `size` for `.bss`.
5. **Prevent** — if a helper regresses flush, add a focused unit test only if ring helpers are extractable without pulling ALSA (optional; not required if CardputerZero E2E passes).

**Do not** guess-fix, change multiple axes at once, or leave debug prints in the tree.

---

## File map

| File | Role |
|------|------|
| `include/whistle_ptt/stt.h` | Export `WPTT_STT_PARTIAL_CAP` (4096) |
| `src/stt_cactus.c` | Remove private `#define`; use header constant |
| `src/main.c` | A–E refactor only (`WPTT_CHUNK_Q` → 64; `bool`; `nanosleep`; structs) |

---

### Task 1: C — public partial capacity

**Files:**
- Modify: `include/whistle_ptt/stt.h`
- Modify: `src/stt_cactus.c` (drop local `#define WPTT_STT_PARTIAL_CAP`)

**Interfaces:**
- Produces: `#define WPTT_STT_PARTIAL_CAP 4096` in `stt.h` (document as UTF-8 partial copy cap for `wptt_stt_last_partial`)

- [ ] **Step 1:** Add `WPTT_STT_PARTIAL_CAP` to `stt.h` with one-line comment matching existing partial API docs.
- [ ] **Step 2:** In `stt_cactus.c`, delete `#define WPTT_STT_PARTIAL_CAP 4096`; rely on header.
- [ ] **Step 3:** Build + `ctest` (at least `test_stt_silence`, `test_ptt_state`).
- [ ] **Step 4 (optional / SKIP unless human asks):** Commit.

---

### Task 2: A/B — scratch + DRY helpers (behavior-identical)

**Files:**
- Modify: `src/main.c`

**Interfaces:**
- Produces (file-static, main-thread):
  - `static float s_pcm[WPTT_CHUNK_CAP];` — comment `/* main-thread scratch */`
  - `static char s_partial[WPTT_STT_PARTIAL_CAP];` — same comment
  - `static int q_pop(float *dst, size_t *n_out);` — returns 1 if popped, 0 if empty; mutex inside
  - `static void publish_partial(void);` — last_partial → `WPTT_PARTIAL_TEXT` if non-empty
  - `static void feed_and_publish(const float *samples, size_t n, const char *feed_fail_msg);`

- [ ] **Step 1:** Add scratch buffers + helpers; wire `drain_audio_chunk` through them (no stack `local`/`partial`).
- [ ] **Step 2:** Wire UP flush loop and DOWN partial path through same helpers; preserve distinct feed-fail log strings.
- [ ] **Step 3:** Confirm no remaining `float local[WPTT_CHUNK_CAP]` / `char partial[4096]` in `main.c`.
- [ ] **Step 4:** Build + `ctest`.
- [ ] **Step 5 (optional / SKIP unless human asks):** Commit.

---

### Task 3: D — ring struct + app context via `user` (Q=64)

**Files:**
- Modify: `src/main.c` only

**Interfaces:**
- Produces:

```c
enum {
    WPTT_CHUNK_CAP = 16000,
    WPTT_CHUNK_Q = 64  /* ~60 s of 1 s chunks; ~4 MiB BSS — never stack */
};

typedef struct wptt_chunk_ring {
    float samples[WPTT_CHUNK_Q][WPTT_CHUNK_CAP];
    size_t n[WPTT_CHUNK_Q];
    int head, tail, count;
    unsigned dropped;
} wptt_chunk_ring;

typedef struct wptt_app {
    pthread_mutex_t mu;
    wptt_chunk_ring q;
    bool pending_down;
    bool pending_up;
    wptt_ptt *ptt;
    wptt_stt *stt;
    wptt_audio *audio;
} wptt_app;

/* file-scope, NOT in main(): */
static wptt_app g_app;
static volatile sig_atomic_t g_stop;
```

- Callbacks: `audio_chunk_cb` / `hotkey_cb` take `(wptt_app *)user`; assert/guard NULL.
- Open calls: `wptt_audio_open(..., audio_chunk_cb, &g_app)`, same for hotkey.
- Helpers take `wptt_app *` or use `&g_app` consistently — prefer explicit `wptt_app *` parameter for purity.
- Cleanup: under mutex, clear `ptt`/`stt`/`audio` and reset ring fields (same as today).
- `#include <stdbool.h>`; use `bool` for pending flags here (ready flags in helpers as needed).

- [ ] **Step 1:** Set `WPTT_CHUNK_Q = 64` with ~60 s / ~4 MiB comment; introduce structs; move state into `static wptt_app g_app` (ring embedded).
- [ ] **Step 2:** Pass `&g_app` as `user`; remove unused `(void)user` ignore.
- [ ] **Step 3:** Convert pending / ready flags to `bool`.
- [ ] **Step 4:** Build + `ctest`. Spot-check `.bss` still ~4 MiB class (`size` / `readelf -S`).
- [ ] **Step 5 (optional / SKIP unless human asks):** Commit.

---

### Task 4: E — linguistic polish

**Files:**
- Modify: `src/main.c` only (`nanosleep` here; leave other files' `usleep` alone)

**Interfaces:**
- Consumes: Task 3 `wptt_app` / `bool` flags already in place.

- [ ] **Step 1:** Designated init for `wptt_ptt_deps` (and `sigaction` if clean).
- [ ] **Step 2:** Replace `usleep(5000)` with `nanosleep` of 5 ms (`struct timespec ts = { .tv_nsec = 5000000 };`); `#include <time.h>` if needed. Do **not** change `usleep` in other translation units.
- [ ] **Step 3:** Unify logging: keep `log_msg` for simple strings; add `log_fmt(const char *fmt, ...)` **or** `snprintf` + `log_msg` so DOWN-fail and dropped-chunk lines share the `whistle-ptt:` prefix path. Preserve message text.
- [ ] **Step 4:** Confirm `stdbool.h` / `bool` usage is complete for ready/pending (no leftover drive-by `int` pending flags).
- [ ] **Step 5:** Build + `ctest`.
- [ ] **Step 6 (optional / SKIP unless human asks):** Commit.

---

### Task 5: Verify — debugging gate + CardputerZero acceptance

- [ ] **Step 1:** `grep` confirms no stack VLA / no `local[WPTT_CHUNK_CAP]` / no magic `4096` in `main.c`; `WPTT_CHUNK_Q` is 64.
- [ ] **Step 2:** `nm`/`size` or `readelf -S` — `.bss` holds ~4 MiB class ring (not vanished into smaller bss + larger frame).
- [ ] **Step 3:** Full `ctest` suite green on Spark (build host only — no Spark speaker acceptance).
- [ ] **Step 4:** Deploy to CardputerZero; on-device sound via `aplay` and/or `speaker-test` (or speak) into mic while Ctrl+M / synthetic hold; confirm PTT queue/feed/partial/flush without regression.
- [ ] **Step 5:** On any failure, apply debugging-wizard gates (Reproduce → Isolate → Evidence → Tools → Prevent); no guess-fix.
- [ ] **Step 6:** Record results in the run log below (human or agent after run).
- [ ] **Step 7 (optional / SKIP unless human asks):** Commit.

---

## Acceptance run log (fill after execution)

| Check | Result |
|-------|--------|
| Full `ctest` (Spark) | ✅ PASS |
| `.bss` ~4 MiB class (Q=64) | ✅ PASS (~4167873) |
| CardputerZero on-device speaker + PTT E2E | ✅ PASS (speaker-test + synthetic Ctrl+M; live+flush+batch final) |
| F1–F5 mitigations still hold | ✅ YES |

**Plan path:** `docs/superpowers/plans/2026-12-04-main-c-refactor-purity.md`  
**Spec path:** `docs/superpowers/specs/2026-12-04-main-c-refactor-design.md`

**Skills:** `~/.cursor/skills/the-fool/`, `~/.cursor/skills/debugging-wizard/`, `~/.cursor/skills/superpowers-subagent-driven-development/` (Jeffallan / obra; may need new agent session to appear in skill picker).

---

## Self-review (writing-plans)

1. **Spec coverage:** A–E + Amend (bool, Q=64, CardputerZero speaker) + F1–F5 + debug gates → Tasks 1–5.
2. **Step scan:** Steps are single actions; helper / struct signatures fixed; commit steps optional/skip.
3. **Types:** `wptt_app` / `wptt_chunk_ring` / `bool` / `WPTT_CHUNK_Q = 64` consistent.
4. **Review Focus:** ctest (Spark), `.bss`, CardputerZero speaker E2E, cleanup order, drop WARNING.
5. **Proportion:** Plan shorter than a full rewrite transcript; no full function bodies.
6. **Second fool pass:** Offer Red Team on callback lifetime if device races appear.

---

## Execution handoff

Plan accepted with locked decisions above. Execution method is **subagent-driven-development**. Do not start `src/` edits until the human explicitly says to implement. Commits remain off unless requested.
