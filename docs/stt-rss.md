# STT RSS note (Spark build host, 2026-11-26)

Measured after `wptt_stt_create` (model loaded via `cactus_load` of `whistle.cact`):

| Metric | Value |
|--------|-------|
| VmRSS before create | ~2.4 MB |
| VmRSS after create | ~23.4 MB |
| Delta | ~20.9 MB |

Notes:

- Weights file is 16.9 MB; process RSS includes engine + activations beyond the file size.
- `cactus.h` does **not** expose a thread-count setter (CLI `--threads 2` only). Adapter uses `language=NULL` auto-detect; prefer 2 STT threads on device when/if a C API appears.
