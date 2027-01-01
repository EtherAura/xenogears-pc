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

[**Website**](https://exodus.agartha.digital/) · [**YouTube**](https://www.youtube.com/@XG-ProjectExodus) · [**FAQ**](docs/faq.md) · [**Build and set up**](docs/building.md) · [**Android**](docs/android.md) · [**Display**](docs/display.md) · [**Packs**](docs/packs.md) · [**Translations**](docs/translations.md) · [**Gameplay**](docs/gameplay.md) · [**Extras**](docs/extras.md) · [**Achievements**](docs/achievements.md)

## Start your full Xenogears playthrough

The full game is playable on both discs, from New Game through the credits.

Use images of your own PlayStation discs and a graphics driver with **Vulkan 1.1 or later**. The **Linux, Steam Deck and Windows** downloads start **US discs only**. **Android and FreeBSD** start US or Japanese discs. You can also use [fan translations](docs/translations.md).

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
Under **F1 > Gameplay > Encounters and rewards**, **Random encounters** goes from 0% (off) to 400%. The default is 100%. Story battles still happen. See [Gameplay](docs/gameplay.md) and the [FAQ](docs/faq.md) for other options and supported patches.
GitHub CI covers checks that need no game data; full builds and retail checks run locally.

<a id="original-work"></a>
**Original work.** The port uses the game logic from this project's own independent [clean-room decompilation](https://github.com/EtherAura/xenogears). The port's code was written for this project, with AI assistance (Claude), from documented hardware behaviour and our own measurements. Emulators and other projects were references for facts only: we ran them and compared what came out, and none of their code, tables or constants went into the port. The libraries in `port/third_party/` keep their own licences.

## Platforms

- **Android 11 or later, arm64 and x86-64.** Choose the signed APK for your device from the [release](https://github.com/EtherAura/xenogears-pc/releases/latest). See [Android](docs/android.md) for installation and limits on older phones.
- **FreeBSD 15 amd64.** Install the [package](https://github.com/EtherAura/xenogears-pc/releases/latest) with `pkg install ./xenogears-pc-<version>-freebsd15-amd64.pkg`. The desktop entry and `xenogears-pc` start the US build. For Japanese discs, run `xenogears-pc --jp` with `--jp` first. Both builds include both engines. Choose one under **F1 > System > Engine and updates > Engine**.
- **Linux x86-64 and Windows x64.** [Download the game](https://github.com/EtherAura/xenogears-pc/releases/latest).
- **Steam Deck, SteamOS 3.8 or later.** The `steamdeck-x86_64` download includes the libraries it needs. Tested in a SteamOS virtual machine only. [Setup](docs/building.md#desktop-release-packages)
- **Updates.** If you allow it, the game checks for updates. Some downloads can install them too. For the `.deb`, use the APT repository. See [Updates](docs/building.md#updates).
- **Achievements.** Optional casual-mode RetroAchievements support for the original US discs, off by default. Enable it in **Game setup** or **F1 > System > Achievements**. See [Achievements](docs/achievements.md) for privacy, what is sent, and how to sign out.
- **Reporting a bug.** Under **F1 > System > Report a problem**, choose **Make a report**. On desktop you can save a ZIP and open the form. On Android, **Report form** copies the report for you to paste. See [Windows, Linux and FreeBSD](docs/gameplay.md#where-your-files-are), [Android](docs/android.md#if-the-app-closes-unexpectedly).

[Contributing](CONTRIBUTING.md) · [Security](SECURITY.md) · [Code of conduct](CODE_OF_CONDUCT.md) · [Discussions](https://github.com/EtherAura/xenogears-pc/discussions)

<sub>Project work: GPL-3.0 or later; third-party libraries retain their licences. Xenogears © Square Enix. Unofficial and unaffiliated.</sub>
