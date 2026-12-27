English | [日本語](README.ja.md)

<div align="center">

# Xenogears PC

**The original game logic. A native home.**

[![Tool checks](https://github.com/EtherAura/xenogears-pc/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/EtherAura/xenogears-pc/actions/workflows/ci.yml)
[![CodeQL](https://github.com/EtherAura/xenogears-pc/actions/workflows/codeql.yml/badge.svg)](https://github.com/EtherAura/xenogears-pc/actions/workflows/codeql.yml)
[![GPL-3.0-or-later](https://img.shields.io/badge/license-GPL--3.0--or--later-blue)](LICENSE)
![Android, FreeBSD, Linux and Windows](https://img.shields.io/badge/platform-Android%20%7C%20FreeBSD%20%7C%20Linux%20%7C%20Windows-627eaa)
[![Listed on Reversed with AI](https://reversedwithai.com/badge.svg)](https://reversedwithai.com/p/xenogears-native-pc-port-from-matching-decomp-claude)

Built on this project's own [matching decompilation](https://github.com/EtherAura/xenogears).
Native Android, FreeBSD, Linux and Windows, with optional display, gameplay and presentation extras.
Part of **-Project Exodus-**.

[**Website**](https://exodus.agartha.digital/) · [**YouTube**](https://www.youtube.com/@XG-ProjectExodus) · [**FAQ**](docs/faq.md) · [**Build and set up**](docs/building.md) · [**Android**](docs/android.md) · [**Display**](docs/display.md) · [**Packs**](docs/packs.md) · [**Gameplay**](docs/gameplay.md) · [**Extras**](docs/extras.md) · [**Achievements**](docs/achievements.md)

## Start your full Xenogears playthrough

The full game is playable on both discs, from New Game through the credits.

Use images from your own PlayStation discs: US, Japanese, or patched ones such as fan translations. If you reach the credits, we’d love to hear which platform and which discs you played.

[**Download Xenogears PC**](https://github.com/EtherAura/xenogears-pc/releases/latest)

<img src="docs/img/clip-readme.webp" alt="Animated comparison in the port: 4:3 at 30 fps, and 16:9 with motion smoothing at 60 fps" width="960" />
</div>

| [Display](docs/display.md) | [Packs](docs/packs.md) |
|---|---|
| ![Lahan in widescreen at a higher internal resolution](docs/img/display.png) | ![Display settings in the port menu](docs/img/display-menu.png) |
| [**Gameplay**](docs/gameplay.md) | [**Extras**](docs/extras.md) |
| ![A forest battle with optional speed settings](docs/img/gameplay.png) | ![Map viewer with a free camera](docs/img/extras.png) |

The port reads game data from your images. No game data is included, and the port does not bypass disc copy protection.
The extras are optional, and default settings preserve the PlayStation presentation.
Optional gameplay settings include random encounter rates (off, or 0% to 400%, in **F1 > Battles > Encounters and rewards**; see [Gameplay](docs/gameplay.md)), and patched discs including Perfect Works Build 0.11.4 and 0.12.1 work from your own patched images (see [FAQ](docs/faq.md)).
GitHub CI covers checks that need no game data; full builds and retail checks run locally.

<a id="original-work"></a>
**Original work.** The port uses the game logic from this project's own independent [clean-room decompilation](https://github.com/EtherAura/xenogears). The port's code was written for this project, with AI assistance (Claude), from documented hardware behaviour and our own measurements. Emulators and other projects were references for facts only: we ran them and compared what came out, and none of their code, tables or constants went into the port. The libraries in `port/third_party/` keep their own licences.

## Platforms

- **Android 11 or later, arm64 and x86-64.** Every [release](https://github.com/EtherAura/xenogears-pc/releases/latest) has a signed APK for each; the [Android page](docs/android.md) says which to take and how to install it. Tested on a Pixel 10 Pro XL (arm64) and in Android 11 and Android 17 x86-64 emulators.
- **FreeBSD 15 amd64.** Every [release](https://github.com/EtherAura/xenogears-pc/releases/latest) has one native package that supports US and Japanese discs. Install it with `pkg install ./xenogears-pc-<version>-freebsd15-amd64.pkg`. Its launcher, `xenogears-pc`, starts the US build, and so does its desktop entry; `xenogears-pc --jp` starts the Japanese build. Put `--jp` first, before any other option. It belongs to this FreeBSD launcher only. The package holds one executable per region, and each runs both engines. Choose Original or Enhanced on the first-run setup screen or under **F1 > System > Engine and updates > Engine**. Install and launch previously passed on FreeBSD 15.1 amd64 in a VM with software Vulkan.
- **Linux x86-64 and Windows x64.** [Public downloads](https://github.com/EtherAura/xenogears-pc/releases/latest) are available.
- **Steam Deck, SteamOS 3.8 or later.** Releases newer than v2026.12.24.0 have a download of its own, `steamdeck-x86_64`, with the libraries it needs. [How to set it up](docs/building.md#desktop-release-packages). It installs and starts on SteamOS 3.8.14 in a VM with software Vulkan; it has not been tested on a Deck itself.
- **Updates.** Releases can check for new ones, only if you allow it when first asked, and install them where the app owns its files; the `.deb` has an APT repository. See [Updates](docs/building.md#updates).
- **Achievements.** Optional casual-mode RetroAchievements support for the original US discs, off by default. Enable it in **Game setup** or **F1 > System > Achievements**. See [Achievements](docs/achievements.md) for privacy, what is sent, and how to sign out.
- **Reporting a bug.** **F1 > System > Report a problem** saves a ZIP and opens the form with the facts filled in. The logs themselves are in `%APPDATA%\xenogears` on Windows, `~/.local/share/xenogears` on Linux and FreeBSD, and `Android/data/io.github.etheraura.xgport/files/logs` on Android. Which file to send: [Windows, Linux and FreeBSD](docs/gameplay.md#where-your-files-are), [Android](docs/android.md#if-the-app-closes-unexpectedly).

[Contributing](CONTRIBUTING.md) · [Security](SECURITY.md) · [Code of conduct](CODE_OF_CONDUCT.md) · [Discussions](https://github.com/EtherAura/xenogears-pc/discussions)

<sub>Project work: GPL-3.0 or later; third-party libraries retain their licences. Xenogears © Square Enix. Unofficial and unaffiliated.</sub>
