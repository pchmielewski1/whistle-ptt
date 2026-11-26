# Paste notes (whistle-ptt)

## Mechanism

CardputerZero runs **labwc** (Wayland) with **XWayland** and typically `DISPLAY=:1`.
`wtype` is **not** installed on the device image used for planning, so the daemon
prefers **XTest** (`libXtst`) against the XWayland display.

Fallback order in `src/paste_xtest.c`:

1. If `wtype` is on `PATH` (or `/usr/bin/wtype`), `fork`+`exec` `wtype -- <text>`.
2. Else open `XOpenDisplay(NULL)` and inject keysyms via `XTestFakeKeyEvent`.

## Rules

- `NULL` / empty transcript → return `0`, no injection (unit-tested).
- **Never** synthesize `XK_Return`, `XK_KP_Enter`, `XK_Linefeed`, or `XK_ISO_Enter`.
- CR/LF bytes in the transcript are **stripped** before injection so a model
  newline cannot submit a ZClaw/terminal message.

## Unit tests (no display)

`tests/test_paste_empty_noop.c` covers:

- `test_paste_empty_noop` — create + append NULL/empty.
- `test_paste_rejects_enter_control` — `wptt_paste_plan_keysyms` never plans
  Return-family keysyms for inputs containing `\n` / `\r`.

## Device verification (Task 7 / E2E)

On CardputerZero, with ZClaw running and a terminal focused:

1. Hold Ctrl+M, speak a short phrase, release.
2. Confirm text appends at caret in the focused client.
3. Confirm **Enter was not pressed** (message not sent in ZClaw).
4. Second hold should append further text.
5. Confirm ZClaw remains running (`systemctl --user status` / process list).

Status: **deferred to Task 7** — build-host unit tests pass; focused
terminal/ZClaw paste verify on device during E2E.
