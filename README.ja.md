[English](README.md) | 日本語

<div align="center">

# Xenogears PC

**オリジナルのゲームロジックが、ネイティブに動く。**

[![Tool checks](https://github.com/EtherAura/xenogears-pc/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/EtherAura/xenogears-pc/actions/workflows/ci.yml)
[![CodeQL](https://github.com/EtherAura/xenogears-pc/actions/workflows/codeql.yml/badge.svg)](https://github.com/EtherAura/xenogears-pc/actions/workflows/codeql.yml)
[![GPL-3.0-or-later](https://img.shields.io/badge/license-GPL--3.0--or--later-blue)](LICENSE)
![Android, FreeBSD, Linux and Windows](https://img.shields.io/badge/platform-Android%20%7C%20FreeBSD%20%7C%20Linux%20%7C%20Windows-627eaa)
[![Listed on Reversed with AI](https://reversedwithai.com/badge.svg)](https://reversedwithai.com/p/xenogears-native-pc-port-from-matching-decomp-claude)

本プロジェクト独自の[マッチング逆コンパイル](https://github.com/EtherAura/xenogears)（ビルドすると製品版と 1 バイト単位で一致する逆コンパイル）をもとに作っています。Android、FreeBSD、Linux、Windows でネイティブに動き、画面、ゲームプレイ、演出の追加機能を好みで使えます。**-Project Exodus-** の一部です。

[**ウェブサイト**](https://exodus.agartha.digital/) · [**YouTube**](https://www.youtube.com/@XG-ProjectExodus) · [**FAQ**](docs/faq-ja.md) · [**ビルドとセットアップ**](docs/building-ja.md) · [**Android**](docs/android-ja.md) · [**画面**](docs/display-ja.md) · [**パック**](docs/packs-ja.md) · [**ゲームプレイ**](docs/gameplay-ja.md) · [**おまけ**](docs/extras-ja.md) · [**アチーブメント**](docs/achievements-ja.md)

## ゼノギアスを最初から最後まで

ディスク 1 とディスク 2 を通して、ニューゲームからスタッフロールまでゲームのすべてを遊べます。

ご自身の PlayStation ディスクから作成したイメージをお使いください。北米版、日本版のほか、ファン翻訳などのパッチを当てたイメージにも対応しています。スタッフロールまでたどり着いたら、どのプラットフォームで、どのディスクで遊んだかをぜひ教えてください。

[**Xenogears PC をダウンロード**](https://github.com/EtherAura/xenogears-pc/releases/latest)

<img src="docs/img/clip-readme.webp" alt="移植版での比較アニメーション: 4:3・30 fps と、動きをなめらかにした 16:9・60 fps" width="960" />
</div>

| [画面](docs/display-ja.md) | [パック](docs/packs-ja.md) |
|---|---|
| ![高い内部解像度のワイド画面で見るラハン村](docs/img/display.png) | ![移植版のメニューにある画面設定](docs/img/display-menu.png) |
| [**ゲームプレイ**](docs/gameplay-ja.md) | [**おまけ**](docs/extras-ja.md) |
| ![速度設定を変えられる、森でのバトル](docs/img/gameplay.png) | ![自由カメラで見て回れるマップビューアー](docs/img/extras.png) |

移植版はゲームデータをお手元のディスクイメージから読み込みます。ゲームデータは何も同梱しておらず、ディスクのコピー保護も回避しません。追加機能はすべて任意で、標準設定では PlayStation 版の見た目と演出を保ちます。ゲームプレイの任意設定では、エンカウント率の調整（オフ、または 0% から 400%。**F1 → バトル（Battles） → エンカウントと報酬（Encounters and rewards）**。[ゲームプレイ](docs/gameplay-ja.md) を参照）などを使え、Perfect Works Build 0.11.4 および 0.12.1 を含むパッチ済みディスクも、ご自身でパッチを当てたイメージから動作します（[FAQ](docs/faq-ja.md) を参照）。GitHub の CI ではゲームデータを必要としない検査だけを行い、完全なビルドと製品版との照合はローカルで行います。

<a id="original-work"></a>
**独自の成果物。** 移植版のゲームロジックには、本プロジェクトが独立してクリーンルーム方式で進めている[逆コンパイル](https://github.com/EtherAura/xenogears)の成果を使っています。移植版のコードは、AI（Claude）の支援を受けながら、文書化されたハードウェアの動作と私たち自身の計測をもとに、このプロジェクトのために書いたものです。エミュレーターやほかのプロジェクトは、事実を調べるためだけに参照しました。実際に動かして出力を比べましたが、そのコード、テーブル、定数は移植版に一切取り込んでいません。`port/third_party/` のライブラリは、それぞれのライセンスに従います。

## 対応プラットフォーム

- **Android 11 以降、arm64 と x86-64。** すべての[リリース](https://github.com/EtherAura/xenogears-pc/releases/latest)に、それぞれ向けの署名済み APK があります。どちらを使うかとインストール方法は [Android のページ](docs/android-ja.md)にあります。Pixel 10 Pro XL（arm64）と、Android 11 と Android 17 の x86-64 エミュレーターでテストしました。
- **FreeBSD 15 amd64。** どの[リリース](https://github.com/EtherAura/xenogears-pc/releases/latest)にも、北米版と日本版の両方のディスクに対応するネイティブパッケージが 1 つあります。`pkg install ./xenogears-pc-<バージョン>-freebsd15-amd64.pkg` でインストールします。起動コマンド `xenogears-pc` とデスクトップエントリーは北米版のビルドを起動し、`xenogears-pc --jp` は日本版のビルドを起動します。`--jp` はほかのオプションより先に書いてください。このオプションはこの FreeBSD の起動コマンドだけのものです。パッケージには地域版ごとに 1 つずつ実行ファイルがあり、どちらでも両方のエンジンが動きます。オリジナルエンジン（Original）か強化エンジン（Enhanced）を、初回起動時のセットアップ画面か **F1 → システム（System） → エンジンとアップデート（Engine and updates） → エンジン（Engine）** で選びます。以前、ソフトウェア Vulkan を使う VM 上の FreeBSD 15.1 amd64 で、インストールと起動を確認しました。
- **Linux x86-64 と Windows x64。** [ダウンロード](https://github.com/EtherAura/xenogears-pc/releases/latest)を公開しています。
- **Steam Deck（SteamOS 3.8 以降）。** v2026.12.24.0 より新しいリリースには、必要なライブラリを同梱した専用のダウンロード `steamdeck-x86_64` があります。[準備のしかた](docs/building-ja.md#desktop-release-packages)。ソフトウェア Vulkan を使う VM 上の SteamOS 3.8.14 では、インストールと起動を確認しました。Steam Deck の実機では未確認です。
- **アップデート。** 初回に尋ねられたときに許可した場合に限り、リリースは新しいリリースを確認し、アプリが自分のファイルを管理している形態では自分でインストールします。`.deb` には APT リポジトリがあります。[アップデート](docs/building-ja.md#updates)を参照してください。
- **アチーブメント。** 北米版のオリジナルディスクで RetroAchievements のカジュアルモードを使える任意機能です（初期設定はオフ）。**ゲーム設定（Game setup）** または **F1 → システム → アチーブメント（Achievements）** で有効にできます。プライバシー、送信される情報、サインアウトの方法は [アチーブメント](docs/achievements-ja.md) を参照してください。
- **不具合の報告。** **F1 → システム（System） → 問題を報告（Report a problem）** で ZIP を保存し、必要な情報を記入済みの報告フォームを開けます。ログそのものは、Windows では `%APPDATA%\xenogears`、Linux と FreeBSD では `~/.local/share/xenogears`、Android では `Android/data/io.github.etheraura.xgport/files/logs` にあります。どのファイルを送るかは、[Windows、Linux、FreeBSD](docs/gameplay-ja.md#where-your-files-are) と [Android](docs/android-ja.md#if-the-app-closes-unexpectedly) の説明を参照してください。

[開発への参加](CONTRIBUTING.ja.md) · [セキュリティ](SECURITY.ja.md) · [行動規範](CODE_OF_CONDUCT.ja.md) · [ディスカッション](https://github.com/EtherAura/xenogears-pc/discussions)

<sub>本プロジェクトの成果物: GPL-3.0 以降。サードパーティのライブラリはそれぞれのライセンスに従います。Xenogears © Square Enix。非公式であり、権利者とは関係ありません。</sub>
