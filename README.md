# XTeInk Terminal

Turn an Xteink X4 or X4 Pro e-reader into a small Wi-Fi e-ink screen for your words. Type in a browser and it shows up on the reader. Or mirror a terminal window from your computer.

<!-- MEDIA: replace this comment with the demo video once it's recorded (see docs/media/README.md) -->

<!--
<p align="center">
  <img src="docs/media/reader-typing.jpg" width="420" alt="X4 Pro showing typed text">
  <img src="docs/media/typing-page.png" width="420" alt="Typing page in a browser">
</p>
-->

## Pick your device

| Device | Chip | Firmware | Typing page | tmux mirror |
|---|---|---|---|---|
| **Xteink X4 Pro** | ESP32-S3 | [`native-firmware/x4pro-terminal`](native-firmware/x4pro-terminal/README.md) | ✓ | ✓ |
| **Xteink X4** (original) | ESP32-C3 | [`native-firmware/x4-terminal`](native-firmware/x4-terminal/README.md) | — | ✓ |

The two devices aren't interchangeable. The X4 Pro has a different chip, different screen wiring, and a screen controller that varies by production batch, so each one needs its own firmware.

> **X4 Pro status: experimental.** It builds cleanly but hasn't been fully tested on real hardware yet. Back up your current firmware before flashing. The guide shows how.

## How it works

The reader joins your Wi-Fi and runs a tiny web server. Everything else stays on your computer.

- **Typing page (X4 Pro).** Open `http://<reader-ip>/` in any browser and type. The text appears on the e-ink screen about half a second after you pause.
- **Terminal mirror (both devices).** Run a terminal inside `tmux`. A small Python bridge (`mac-bridge/x4_tmux_bridge.py`) sends the pane to the reader whenever it changes.

E-ink isn't instant. Fast updates take a fraction of a second, and full refreshes take about 1.7 seconds.

## Quick start (X4 Pro)

```sh
git clone --recursive https://github.com/harshilshahxyz/xteink-terminal.git
cd xteink-terminal/native-firmware/x4pro-terminal/firmware
pio run
```

For backup, flashing, Wi-Fi setup and getting back to CrossPoint, follow the full guide in [`native-firmware/x4pro-terminal`](native-firmware/x4pro-terminal/README.md).

## Repository layout

```
native-firmware/
  x4pro-terminal/   X4 Pro firmware (ESP32-S3, FreeInk SDK)
  x4-terminal/      Original X4 firmware (ESP32-C3, GxEPD2)
mac-bridge/         tmux → reader bridge (works with both)
freeink-sdk/        Hardware layer for the X4 Pro (git submodule)
docs/media/         Screenshots and demo video
```

## Credits

- Original firmware and tmux bridge by [Maddie D. Reese](https://github.com/maddiedreese/xteink-terminal).
- The X4 Pro pinout and screen drivers come from the [FreeInk SDK](https://github.com/Free-Ink/freeink-sdk) and its reverse-engineering notes.
- X4 Pro port and typing page by [@harshilshahxyz](https://github.com/harshilshahxyz).

Not affiliated with Xteink. MIT licensed. See [LICENSE](LICENSE).
