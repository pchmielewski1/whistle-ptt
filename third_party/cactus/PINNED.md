# Pinned Cactus / Whistle artifacts (aarch64)

**Do not search for downloads.** Use these pins.

## Build vs run hosts

| Role | Machine | What happens |
|------|---------|----------------|
| **Build host (primary)** | Spark workspace `/home/user/cardputerzero` (aarch64, fast) | Code, compile, unit tests, produce `.deb` |
| **Device (target)** | CardputerZero `pi@192.168.1.13` | Install `.deb`, on-device E2E (mic, overlay, paste, ZClaw) |

CardputerZero is too slow/RAM-tight for routine compiles — do **not** build there unless recovering a broken build host.

## Build-host tree (already fetched)

```
whistle-ptt/third_party/cactus/
  linux-arm64/
    cactus          # CLI runner (ELF aarch64)
    libcactus.a     # static library to link
    cactus.h        # C API
  models/
    whistle.cact    # 16.9 MB weights
    silence_1s.wav  # unit/smoke silence
  SHA256SUMS
  PINNED.md
```

Absolute root:

```
/home/user/cardputerzero/whistle-ptt/third_party/cactus/
```

Device still has a mirror at `/home/pi/whistle-ptt-deps/` for runner smokes; packaging should install weights/engine into the `.deb` (or postinst from these pins) so the board does not need a separate fetch during normal install.

## Pins

| Item | Value |
|------|--------|
| Engine platform | `linux-arm64` |
| Engine release | Hugging Face `Cactus-Compute/cactus` tag **`v4.0.0`** path `releases/4.0.0/linux-arm64/` |
| Weights repo | Hugging Face `Cactus-Compute/whistle` (`whistle.cact`) |
| Build threads (compile) | use host `nproc` freely |
| Runtime threads (STT on device) | prefer **2** |

### Upstream URLs (re-fetch only if missing)

```
https://huggingface.co/Cactus-Compute/cactus/resolve/v4.0.0/releases/4.0.0/linux-arm64/cactus
https://huggingface.co/Cactus-Compute/cactus/resolve/v4.0.0/releases/4.0.0/linux-arm64/cactus.h
https://huggingface.co/Cactus-Compute/cactus/resolve/v4.0.0/releases/4.0.0/linux-arm64/libcactus.a
https://huggingface.co/Cactus-Compute/whistle/resolve/main/whistle.cact
```

### SHA-256 (verified 2026-11-26)

```
d1646246dca058cf240607d0f5344a910c7fa9de5e3d092ebf6a20e9d2810a45  linux-arm64/cactus
facefca17a0d5e715bd92a8b0ea272c1ac34a20a798003b1e691c8fba5ace6e2  linux-arm64/cactus.h
9403588c5ec054c0f8a62a72c8fd69ac5803c62642d15909ca7e2c31666fd61c  linux-arm64/libcactus.a
b6e02f048568ac5d01a2042556c658061e699acbc0aa2a1439f52f3d461dffeb  models/whistle.cact
```

## C API (`cactus.h`)

```c
int cactus_load(const unsigned char* cact, unsigned long long n);
const char* cactus_last_error(void);
int cactus_transcribe(const float* pcm, int samples,
                      const char* language, const char* keywords,
                      int word_timestamps, char* out, int out_capacity);
int cactus_stream_transcribe_process(const float* pcm, int samples,
                                     const char* language, const char* keywords,
                                     char* out, int out_capacity);
int cactus_stream_transcribe_stop(char* out, int out_capacity);
```

- **Language auto-detect:** `language = NULL`
- **Live cloud:** `cactus_stream_transcribe_process` (~1 s chunks); release → `cactus_stream_transcribe_stop`
- **Silence:** empty `text` (verified with `silence_1s.wav`)

## CMake / link (on build host)

```
-I${CMAKE_SOURCE_DIR}/third_party/cactus/linux-arm64
-L${CMAKE_SOURCE_DIR}/third_party/cactus/linux-arm64
-lcactus -lpthread -lm -ldl
```

Weights for local tests:

```
${CMAKE_SOURCE_DIR}/third_party/cactus/models/whistle.cact
```

## Smoke (build host — already OK)

```bash
./whistle-ptt/third_party/cactus/linux-arm64/cactus \
  --model ./whistle-ptt/third_party/cactus/models/whistle.cact \
  --audio ./whistle-ptt/third_party/cactus/models/silence_1s.wav \
  --threads 2
# → {"text":"","language":"","ttft_ms":0.0,"decode_tps":0.0}
```

## Git policy

- Commit: `cactus.h`, `PINNED.md`, `SHA256SUMS` (small metadata).
- Keep large blobs (`libcactus.a`, `cactus`, `whistle.cact`) **on the build host** under `third_party/cactus/` (gitignored); ship them inside the `.deb` for the device.
