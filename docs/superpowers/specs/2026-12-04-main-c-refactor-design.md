# main.c refactor (purity / DRY / stack) — Design

**Date:** 2026-12-04  
**Status:** accepted for implementation planning (no `src/` edits in this doc turn)  
**Hardware target:** M5Stack CardputerZero (CM0 aarch64, 512 MB RAM)  
**Prior plan:** [`../plans/2026-12-04-main-c-refactor-purity.md`](../plans/2026-12-04-main-c-refactor-purity.md)  
**Product design:** [`2026-11-26-whistle-ptt-design.md`](2026-11-26-whistle-ptt-design.md)  
**E2E baseline:** [`../../e2e-cardputerzero.md`](../../e2e-cardputerzero.md) (daemon RSS ≈ 41 MiB after model)

---

## Intent / why

`src/main.c` works, but it is hard to evolve safely: duplicated pop/feed/partial paths, large PCM and partial buffers on automatic storage, magic `4096` for STT partials, and a flat forest of file-scope globals that callbacks ignore via `(void)user`.

This refactor packages that state into idiomatic C11 (named ring + app structs, DRY helpers, public partial capacity, file-scope scratch and BSS ring) so the next change to PTT flush or drop accounting has one place to edit — **without** changing daemon semantics on CardputerZero, except for a deliberately larger PCM queue.

---

## Goals

1. **A — DRY helpers:** One mutex-pop, one feed+publish, one partial overlay publish used by live drain, UP flush, and DOWN clip partial path.
2. **B — File-scope scratch:** Move `float` chunk and `char` partial scratch off the call stack into `static` main-thread buffers.
3. **C — Public `WPTT_STT_PARTIAL_CAP`:** Export `4096` from `include/whistle_ptt/stt.h`; delete the private `#define` in `src/stt_cactus.c`.
4. **D — Ring + app via callback `user`:** Introduce `wptt_chunk_ring` and `wptt_app`; pass `&g_app` as `user` to audio/hotkey callbacks. **Do not drop D.**
5. **E — Polish:** Designated initializers, `nanosleep(5 ms)` instead of `usleep(5000)`, unified `whistle-ptt:` logging path; **mandatory** `<stdbool.h>` / `bool` for ready and pending flags.
6. **Queue headroom:** Raise `WPTT_CHUNK_Q` from 32 → **64** (~4 MiB float PCM ring; ~60 s @ 1 s/chunk).
7. **STT contract:** Load/start/feed/stop remain **main-thread only**; audio/hotkey threads only queue PCM / edges.

---

## Non-goals

- Changing PTT UX, overlay, paste, hotkey chord, or ALSA device selection.
- Moving STT onto a worker thread or adding a second STT consumer.
- Extracting ring helpers into a separate translation unit / public library API.
- Rewriting other modules (`audio`, `hotkey`, `ptt`, paste preload).
- Packaging, systemd, or model path changes.
- Git commits (only if a human later asks).

---

## Anti-goals (failure even if it “compiles”)

- Placing `g_app` / the chunk ring on `main()`’s stack (or any automatic storage) → stack overflow / silent corruption on aarch64 with a tight stack.
- Dropping `wptt_app` / scope D “to simplify” after amend.
- Changing flush-before-UP order, soft-fail feed semantics, drop-counter reset-on-UP, or cleanup null-under-mutex order.
- Shipping without **CardputerZero** speaker verification of a real hold/release (Spark `ctest` alone is insufficient).
- Growing RSS enough to threaten ZClaw coexistence on 512 MB (queue bump is capped at ~+2 MiB BSS; do not add further large static buffers without explicit approval).

---

## Constraints

| Constraint | Detail |
|------------|--------|
| Behavior | Identical to today except larger queue capacity and thus later drop threshold. |
| Storage | `static wptt_app g_app` at **file scope**; ring **embedded inside** the struct → BSS. Never `wptt_app app;` (or the ring) on `main`’s stack. |
| RAM budget | Device 512 MB; measured daemon RSS ~41 MiB after model ([e2e](../../e2e-cardputerzero.md)). +2 MiB BSS (32→64 slots × 16000 float) is acceptable. |
| Threads | Mutex bridges audio/hotkey → main; STT only on main. |
| Public API surface | Header change limited to `stt.h` for `WPTT_STT_PARTIAL_CAP`. |
| Files | `include/whistle_ptt/stt.h`, `src/stt_cactus.c`, `src/main.c` only. |
| Commits | None unless human requests. |
| Task order (from plan) | C → A/B helpers → D struct wrap → E polish; build/`ctest` after each stage. |

### Amend clarification (binding — not open questions)

Amend means **only**:

1. Mandatory `stdbool.h` / `bool` for ready / pending flags (do **not** leave `int`).
2. Increase queue depth (`WPTT_CHUNK_Q` 32 → 64) because ~2 MiB extra is cheap on a 512 MB device relative to ~41 MiB RSS.
3. **CardputerZero** speaker verification is **required** for acceptance (play sound on-device via `aplay` / `speaker-test` / spoken audio into the mic — **not** on the Spark build host).

Amend does **not** mean dropping D / `wptt_app`.

---

## Decided how

### Constants (`src/main.c`)

```c
enum {
    WPTT_CHUNK_CAP = 16000,
    /* ~60 s @ 1 s/chunk — headroom when STT is slower than realtime. */
    WPTT_CHUNK_Q = 64
};
```

Ring PCM footprint ≈ `64 * 16000 * sizeof(float)` ≈ **4 MiB** (was ~2 MiB at depth 32).

### Public constant (`include/whistle_ptt/stt.h`)

```c
/* UTF-8 partial copy cap for wptt_stt_last_partial (and internal STT buffers). */
#define WPTT_STT_PARTIAL_CAP 4096
```

`src/stt_cactus.c` removes its private `#define` and uses the header.

### Structs (file-scope BSS)

```c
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

/* BSS — NOT automatic storage in main(). */
static wptt_app g_app;
static volatile sig_atomic_t g_stop;

/* Main-thread-only scratch (never used from audio/hotkey callbacks). */
static float s_pcm[WPTT_CHUNK_CAP];
static char s_partial[WPTT_STT_PARTIAL_CAP];
```

Mutex init: keep `PTHREAD_MUTEX_INITIALIZER` on `g_app.mu` (or equivalent static init); do not change lock scope vs today.

### Helper signatures

```c
static bool q_pop(wptt_app *app, float *dst, size_t *n_out);
static void publish_partial(wptt_app *app);
static void feed_and_publish(wptt_app *app, const float *samples, size_t n,
                             const char *feed_fail_msg);
```

- `q_pop`: lock `app->mu`, pop one chunk into `dst` / `*n_out`, unlock; return whether a chunk was ready.
- `publish_partial`: `wptt_stt_last_partial` → `s_partial`; if non-empty, `WPTT_PARTIAL_TEXT` with `is_pending`.
- `feed_and_publish`: `wptt_stt_feed_pcm_f32`; on failure log `feed_fail_msg` (preserve distinct strings: live `"stt feed failed (continuing)"` vs flush `"stt feed failed during flush"`); on success call `publish_partial`.

Drain paths call these helpers; no remaining `float local[WPTT_CHUNK_CAP]` / `char partial[4096]` in `main.c`.

### Callbacks

```c
static void audio_chunk_cb(const float *samples, size_t n, void *user);
static void hotkey_cb(int down, void *user);
```

- Cast `user` to `wptt_app *`; guard NULL.
- Open: `wptt_audio_open(..., audio_chunk_cb, &g_app)`, `wptt_hotkey_open(..., hotkey_cb, &g_app)`.
- Push path unchanged: copy into ring while `count < WPTT_CHUNK_Q`, else `dropped++`.

### Polish (E)

- Designated init for `wptt_ptt_deps` (and `sigaction` if clean).
- Main loop: `nanosleep` with `{ .tv_sec = 0, .tv_nsec = 5000000 }` (exactly 5 ms); `#include <time.h>` as needed.
- Logging: keep `log_msg`; add `log_fmt` **or** `snprintf` + `log_msg` so DOWN-fail and dropped-chunk lines share the `whistle-ptt:` prefix path. **Preserve message text.**
- `#include <stdbool.h>`; `bool` for `ready` / `pending_down` / `pending_up` (and helper returns as above).

### Cleanup order (unchanged semantics)

1. Stop hotkey (existing path).
2. Under mutex: null `ptt` / `stt` / `audio`, reset ring head/tail/count/dropped.
3. Then destroy/close hotkey → ptt → paste → overlay → audio → stt.

Do not free or invalidate `g_app` itself (it is static for process lifetime). Clear pointer fields under the mutex **before** destroy so in-flight callbacks see NULL / empty ring safely.

---

## Left to builder

- Exact placement of struct typedefs / helpers within `main.c` (above callbacks vs below) as long as file-scope `g_app` and scratch rules hold.
- Whether helpers always take `wptt_app *` (preferred) or occasionally use `&g_app` directly — prefer explicit parameter for purity.
- `log_fmt` vs `snprintf`+`log_msg` for formatted lines.
- Whether `sigaction` uses designated init if the compiler/style stays clean.
- Optional post-change `readelf -S` / `size` check that `.bss` grew ~+2 MiB class (ring still in BSS, not vanished onto stack).
- Whether to add a focused unit test for ring helpers (optional; not required if CardputerZero speaker E2E is done and ring stays inside `main.c`).

---

## Test strategy

### Automated (required each stage)

- Build the tree.
- Run full `ctest` (minimum always: `test_stt_silence`, `test_ptt_state`; prefer full suite green before claiming done).

### CardputerZero speaker verification (required for acceptance — amend item 3)

**Spark = build + `ctest` only.** Audio playback for the live path runs **on the CardputerZero**, not on the local build host.

On-device (mic ES8389 / `plughw:1,0` as in [`e2e-cardputerzero.md`](../../e2e-cardputerzero.md)):

1. Deploy/start daemon; confirm `ready (Ctrl+M hold = PTT)`.
2. Generate sound **on the device** (`speaker-test`, `aplay` of a WAV, or speak near the mic) while holding PTT ≥5 s → live/clip partial updates; **first second not dropped**.
3. Release → flush remaining chunks, cloud hide / paste path as today; no unexpected `WARNING dropped` for ordinary holds that fit in 64 s of queue headroom.
4. Optional stress: fill queue intentionally only if easy; confirm WARNING still logs count and resets on UP.
5. Soft-fail path: if feed fails, session continues; UP still ends utterance (log strings unchanged).
6. SIGINT during ACTIVE → clean exit; no crash in callbacks after cleanup nulls.
7. RSS still coexist-friendly beside ZClaw (~41 MiB + ~2 MiB class).

### Static checks (acceptance)

- `grep`: no `local[WPTT_CHUNK_CAP]`, no magic `4096` in `main.c`, no `wptt_app` local in `main`.
- Comment on `WPTT_CHUNK_Q` documents ~60 s @ 1 s/chunk.
- Confirm STT APIs still invoked only from main-thread drain/flush/DOWN paths.

---

## Fool mitigations (F1–F5)

From the plan pre-mortem; mitigations are **binding** for implementers.

| ID | Risk | Mitigation |
|----|------|------------|
| **F1** | `wptt_app` with embedded `samples[Q][CAP]` declared in `main` → multi-MiB stack crash | **`static wptt_app g_app` file-scope only**; ring inside struct → BSS. Code comment stating BSS / not stack. |
| **F2** | Big-bang A–E breaks flush/UP or drop accounting | Task order **C → A/B → D → E**; `ctest` after each; preserve control-flow order when extracting helpers. |
| **F3** | Shared `s_pcm` / `s_partial` clobbered by nested/second consumer | Helpers only from main loop / drains; comment `/* main-thread scratch */`; STT remains main-only. |
| **F4** | Callbacks use `user` → `wptt_app *` after cleanup null/destroy → UAF | Keep today’s order: null pointers under mutex **before** destroy; stop hotkey before tearing down audio/STT consumers. |
| **F5** | `nanosleep` / log polish mistaken for refactor regression | Exactly 5 ms sleep; preserve log message text; no drive-by timing changes elsewhere. |

### Early warning signs

- `.bss` shrinks while stack frames grow → ring accidentally moved (F1).
- `ctest` green but hold truncates first syllable / missing drop WARNING / overlay stuck → control-flow or helper regression (F2).

### Debugging gate (on failure)

Reproduce (hold length, clip vs live, stderr) → isolate one hypothesis (pop / feed / publish / cleanup) → evidence from logs → `ctest` / journal / `ulimit -s` if crash smells like F1 → fix root cause; do not guess-stack more buffers.

---

## File map

| File | Change |
|------|--------|
| `include/whistle_ptt/stt.h` | Add `#define WPTT_STT_PARTIAL_CAP 4096` |
| `src/stt_cactus.c` | Drop private `#define`; use header |
| `src/main.c` | A–E + `WPTT_CHUNK_Q` 64 + `bool` flags |

---

## Relationship to plan

This design **supersedes** the plan’s optional “leave `int` flags” preference and the old “~2 MiB / ~30 s / depth 32” ring sizing. Scope A–E, F1 file-scope `g_app`, task order, and behavior-identical semantics (aside from queue depth) remain as in the plan. Implementers should treat this spec as the acceptance source of truth; update the plan checkboxes when executing, but do not reopen the binding rulings above.
