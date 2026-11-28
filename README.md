# whistle-ptt

<p align="center">
  <img src="docs/assets/whistle-ptt-banner.jpg" alt="whistle-ptt — Ctrl+M on-device STT for CardputerZero" width="100%">
</p>

Push-to-talk speech-to-text for **CardputerZero**. Hold **Ctrl+M**, speak, release — the transcript appears as a live cloud and is pasted at the caret (no auto-Enter). Runs fully on-device with [Cactus Whistle](https://huggingface.co/Cactus-Compute/whistle).

## Install

1. Download the latest **`whistle-ptt_*_arm64.deb`** from this repo’s **Releases** page.
2. On the CardputerZero:

```bash
sudo dpkg -i whistle-ptt_*_arm64.deb
```

3. Log out of the graphical session and back in (or reboot) so the service starts with your session.
4. Hold **Ctrl+M**, speak, release.

That’s it — the package includes the daemon, systemd user unit, and the Whistle model. No separate model download.

Upgrade: install a newer `.deb` the same way.  
Remove: `sudo dpkg -r whistle-ptt`

## How it works

| Action | What happens |
|--------|----------------|
| Hold **Ctrl+M** | Mic on · live transcript cloud on the LCD |
| Release | Cloud hides · text is append-pasted into the focused app |
| Silence / empty | Nothing is pasted |
| **Enter** | Always yours — the daemon never sends Enter |

Language is **auto-detected**. Whistle covers **7 languages**: English, German, French, Spanish, Italian, Dutch, Polish.

## License

Apache-2.0. Engine and Whistle weights © Cactus Compute (also Apache-2.0) — see `NOTICE`.
