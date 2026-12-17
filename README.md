<div align="center">

<img src="assets/banner.png" alt="OrbisCast Banner" width="100%" />

# OrbisCast

**On-console hardware H.264 + AAC live broadcaster for jailbroken PlayStation 4 (FW 9.00+) and PlayStation 5 (Experimental).**

Stream directly from your PS4 or PS5 to **Twitch**, **YouTube**, or any **RTMP** ingest server — no capture card, no PC re-encoding, and no PSN required.

[![C11](https://img.shields.io/badge/C-11-00599C?style=flat-square&logo=c&logoColor=white)](https://en.cppreference.com/w/c/11)
[![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg?style=flat-square)](LICENSE)
[![PS4](https://img.shields.io/badge/PS4-GoldHEN%20(Verified)-003791?style=flat-square&logo=playstation&logoColor=white)](#firmware-support)
[![PS5](https://img.shields.io/badge/PS5-Experimental-0070D1?style=flat-square&logo=playstation&logoColor=white)](#firmware-support)
[![Release](https://img.shields.io/github/v/release/thedavidweng/orbiscast?style=flat-square)](https://github.com/thedavidweng/orbiscast/releases)

</div>

---

## Overview

`OrbisCast` runs natively on a jailbroken PS4 running GoldHEN. It captures gameplay video straight from the console's hardware H.264 encoder (`libSceAvcap`), taps live 48 kHz stereo game audio via a lightweight GoldHEN plugin (`orbiscast_audio_tap.prx`), encodes audio to AAC-LC on-console (`vo-aacenc`), and muxes FLV/RTMP 1.0 straight to your ingest server on a dedicated non-blocking thread.

- **Zero capture card / zero PC required** — PS4 pushes RTMP directly to Twitch (`rtmp://ingest.global-contribute.live-video.net/app/`), YouTube, Bilibili, or any custom RTMP server, with automatic exponential-backoff reconnect on network hiccups.
- **Twitch OAuth Device Login (no key copy-paste)** — inspired by [BoneCast](https://github.com/Necrosiak/BoneCast): sign in via `twitch.tv/activate`, auto-fetch your stream key, edit live **Title & Category**, create **1-click Instant Clips**, and read/send **Twitch Chat** right inside the OrbisCast Web Studio.
- **Hardware H.264 video** — 1280×720 @ 60 fps hardware-encoded on-console with zero game-thread stalls.
- **Game audio tap + AAC-LC** — GoldHEN game plugin hooks `sceAudioOutOutput`, streams 48 kHz stereo PCM over loopback UDP (`127.0.0.1:7521`), encoded to 128 kbps AAC-LC inside the daemon.
- **In-Game Broadcast Overlay & Native PS4 Notifications** — inside any running retail game, hold **`L1 + R1 + Touchpad`** (0.5 s) to open the native interactive OrbisCast Overlay (`SceWebBrowserDialog`) right over gameplay to Go Live/Stop, edit Twitch title/category with the PS4 on-screen keyboard, or check chat (press **`O`** to return directly to the game); hold **`L1 + R1 + L3`** (0.5 s) to quick-toggle Live without leaving gameplay. Every state transition (Ready, LIVE, Reconnecting, Stopped, Remote Play Standby/Resumed) posts a native PS4 system notification.
- **Built-in Web Studio (`http://<PS4_IP>:7520/`)** — live uptime/bitrate/dropped-frame telemetry, masked key persistence (`/data/orbiscast/rtmp.cfg`, mode `0600`), live preview, and simultaneous on-console H.264 recording.
- **Single `.pkg` App Tile** — installs the GoldHEN audio plugin, launches the background daemon via BinLoader, and opens the control panel right on your TV (or any LAN browser).

---

## Firmware Support

| Console / Firmware | Status | Verified Notes |
| --- | --- | --- |
| **PS4 FW 9.00** (`0x09008031`) | **Hardware Verified** | 1280×720 @ 59.9 fps sustained (8h 50m / 1.9M frames), live RTMP push verified with `ffmpeg`/`ffprobe` & Twitch ingest, Remote Play auto-standby |
| **PS4 FW 6.72 / 11.00 / 14.00 / 14.02** | Supported (upstream `PBS-Payload` backend) | Runtime kernel layout discovery + exported `libSceAvcap` read path |
| **PS5** (`orbiscast-ps5.elf`) | **Experimental (Not hardware-tested)** | Built with `ps5-payload-sdk` (`prospero-clang`) + `Avcap2` native video & `pcm_f32le` audio -> on-console `vo-aacenc` AAC-LC + RTMP + Web Studio; ELF headers, symbols, and unit tests verified, awaiting community PS5 hardware reports |

---

## Installation

### Option 1: PS4 `.pkg` App (Recommended)

1. Download `OrbisCast-v<VERSION>.pkg` from [GitHub Releases](https://github.com/thedavidweng/orbiscast/releases) and verify `SHA256SUMS.txt`.
2. Ensure **GoldHEN** is active with **Plugin Loader** and **BinLoader Server (`9090`)** enabled.
3. Install `OrbisCast-v<VERSION>.pkg` via **GoldHEN → Package Installer** (USB or `/data/pkg`) or Remote Package Installer.
4. Launch **OrbisCast** from the PS4 home screen:
   - Installs `orbiscast_audio_tap.prx` into `/data/GoldHEN/plugins/` and registers it in `/data/GoldHEN/plugins.ini`.
   - Starts `orbiscast-daemon.elf` in the background on port `7520`.
   - Opens the OrbisCast control panel (`http://127.0.0.1:7520/`).

### Option 2: PS4 Direct Payload (BinLoader `9090`)

Push `orbiscast-daemon.elf` directly to `<PS4_IP>:9090` with `socat`/`nc`, then open `http://<PS4_IP>:7520/` from any browser on your LAN.

### Option 3: PS5 Direct Payload (Experimental — ELF Loader `9021`)

> **Experimental**: `orbiscast-ps5.elf` is cross-compiled with `ps5-payload-sdk` (`prospero-clang`) and verified via ELF/symbol checks and host unit tests, but has **not yet been tested on physical PS5 hardware**. Feedback and logs are welcome in Issues.

1. Download `orbiscast-ps5.elf` from [GitHub Releases](https://github.com/thedavidweng/orbiscast/releases).
2. Send it to your PS5 ELF loader on port `9021`:
   ```sh
   socat -t 99999999 - TCP:<PS5_IP>:9021 < orbiscast-ps5.elf
   ```
3. Open `http://<PS5_IP>:7520/` on your phone, PC, or PS5 browser to sign in to Twitch or save your RTMP key and click **Go Live**. PS5 captures both video and `pcm_f32le` system/game audio natively via `Avcap2` (no separate audio plugin required).

---

## Streaming to Twitch / YouTube / Custom RTMP

Open `http://<PS4_IP>:7520/` (from your phone, laptop, or PS4 browser):

1. Select a preset (**Twitch**, **YouTube**, or **Custom RTMP URL**).
2. Paste your stream key and click **Save** (persisted to `/data/orbiscast/rtmp.cfg` with `0600` permissions).
3. Click **Go Live** (or trigger via HTTP API):

```sh
curl -X POST "http://<PS4_IP>:7520/rtmp/config?url=rtmp://live.twitch.tv/app/<STREAM_KEY>"
curl -X POST "http://<PS4_IP>:7520/rtmp/start"
curl "http://<PS4_IP>:7520/rtmp/status"
curl -X POST "http://<PS4_IP>:7520/rtmp/stop"
```

---

## Architecture

```text
[PS4 Game] ──(hardware VCE)──▶ libSceAvcap (720p60 Annex B H.264) ──┐
     │                                                               ├──▶ [orbiscast-daemon.elf :7520]
     └──(sceAudioOutOutput hook)──▶ orbiscast_audio_tap.prx          │      ├── Non-blocking FLV/RTMP 1.0 thread ──▶ Twitch / YouTube / RTMP
                                    (UDP 127.0.0.1:7521 PCM) ──▶ vo-aacenc  └── HTTP Viewer + Recorder + Control API
```

---

## Building from Source

### Host Unit Tests & Gate

```sh
mise run gate
```

### PS4 Release Artifacts (`.elf`, `.prx`, `.pkg`)

Requires a Linux/Docker builder with:
- [`ps4-payload-dev/sdk`](https://github.com/ps4-payload-dev/sdk) (`PS4_PAYLOAD_SDK`)
- [`OpenOrbis-PS4-Toolchain`](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain) (`OO_PS4_TOOLCHAIN`)
- [`GoldHEN_Plugins_SDK`](https://github.com/GoldHEN/GoldHEN_Plugins_SDK) (`GOLDHEN_SDK`)
- [`vo-aacenc`](https://github.com/mstorsjo/vo-aacenc) cross-compiled with `orbis-clang`

```sh
bash scripts/build-release.sh
```

Outputs `build/ps4/orbiscast-daemon.elf`, `build/ps4/orbiscast_audio_tap.prx`, `build/ps4/OrbisCast-v<VERSION>.pkg`, and `build/ps4/SHA256SUMS.txt`.

---

## Known Limitations

- **Remote Play (Chiaki-ng) Auto-Standby**: OrbisCast shares PS4's hardware `libSceAvcap` encoder with `SceRemotePlay`. When a Remote Play client connects (`0x80a70008`), OrbisCast automatically pauses RTMP, releases `Avcap`, and enters **Standby** while keeping Web Studio (`:7520`) alive — then resumes capture automatically once Remote Play disconnects.
- **GoldHEN BinLoader (`9090`)**: Avoid empty TCP port-scans against port `9090` — GoldHEN's BinLoader exits on a 0-byte connection until toggled in GoldHEN Server Settings.
- **Game Audio Tap (`orbiscast_audio_tap.prx`)**: Only activates inside retail game titles (`CUSA`/`PCAS`/`PCJS`/`PLJS`/`PLJM`/`PLAS`/`PCKS`/`PLKS`), skipping `NPXS*` system apps and homebrew; supports 2ch/8ch `s16` and `float` PCM via both `sceAudioOutOutput` and `sceAudioOutOutputs`, and resolves `libSceNet` dynamically at runtime. Requires GoldHEN **Plugin Loader** enabled.

---

## License & Acknowledgments

Licensed under **GPL-3.0-or-later** ([LICENSE](LICENSE)). See [NOTICE](NOTICE) for third-party licenses and upstream acknowledgments (`seregonwar/PBS-Payload`, `X-F1REBALL-X/HearBridge-PS4`, `X-F1REBALL-X/HearBridge-PS5`, `mstorsjo/vo-aacenc`, `ps4-payload-dev/sdk`, `ps5-payload-dev/sdk`, `OpenOrbis`, and `GoldHEN`).
