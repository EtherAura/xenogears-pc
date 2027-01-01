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

[**ウェブサイト**](https://exodus.agartha.digital/) · [**YouTube**](https://www.youtube.com/@XG-ProjectExodus) · [**FAQ**](docs/faq-ja.md) · [**ビルドとセットアップ**](docs/building-ja.md) · [**Android**](docs/android-ja.md) · [**画面**](docs/display-ja.md) · [**パック**](docs/packs-ja.md) · [**翻訳**](docs/translations-ja.md) · [**ゲームプレイ**](docs/gameplay-ja.md) · [**おまけ**](docs/extras-ja.md) · [**アチーブメント**](docs/achievements-ja.md)

## ゼノギアスを最初から最後まで

ディスク 1 とディスク 2 を通して、ニューゲームからスタッフロールまでゲームのすべてを遊べます。

ご自身の PlayStation ディスクのイメージと、**Vulkan 1.1 以降**に対応したグラフィックスドライバーが必要です。**Linux、Steam Deck、Windows** の配布版で起動できるのは**北米版のみ**です。**Android と FreeBSD** では北米版と日本版のどちらも起動できます。[ファン翻訳](docs/translations-ja.md)も使えます。

[**Xenogears PC をダウンロード**](https://github.com/EtherAura/xenogears-pc/releases/latest)

<img src="docs/img/clip-readme.webp" alt="移植版での比較アニメーション: 4:3・30 fps と、動きをなめらかにした 16:9・60 fps" width="960" />
</div>

| [画面](docs/display-ja.md) | [パック](docs/packs-ja.md) |
|---|---|
| ![高い内部解像度のワイド画面で見るラハン村](docs/img/display.png) | ![移植版のメニューにある画面設定](docs/img/display-menu.png) |
| [**ゲームプレイ**](docs/gameplay-ja.md) | [**おまけ**](docs/extras-ja.md) |
| ![速度設定を変えられる、森でのバトル](docs/img/gameplay.png) | ![自由カメラで見て回れるマップビューアー](docs/img/extras.png) |

移植版はゲームデータをお手元のディスクイメージから読み込みます。ゲームデータは何も同梱しておらず、ディスクのコピー保護も回避しません。追加機能はすべて任意で、標準設定では PlayStation 版の見た目と演出を保ちます。**F1 → ゲームプレイ（Gameplay） → エンカウントと報酬（Encounters and rewards）** の **エンカウント（Random encounters）** は 0%（オフ）から 400% まで調整できます。標準は 100% です。物語上のバトルは発生します。ほかの設定や対応パッチは[ゲームプレイ](docs/gameplay-ja.md)と [FAQ](docs/faq-ja.md) をご覧ください。GitHub の CI ではゲームデータを必要としない検査だけを行い、完全なビルドと製品版との照合はローカルで行います。

<a id="original-work"></a>
**独自の成果物。** 移植版のゲームロジックには、本プロジェクトが独立してクリーンルーム方式で進めている[逆コンパイル](https://github.com/EtherAura/xenogears)の成果を使っています。移植版のコードは、AI（Claude）の支援を受けながら、文書化されたハードウェアの動作と私たち自身の計測をもとに、このプロジェクトのために書いたものです。エミュレーターやほかのプロジェクトは、事実を調べるためだけに参照しました。実際に動かして出力を比べましたが、そのコード、テーブル、定数は移植版に一切取り込んでいません。`port/third_party/` のライブラリは、それぞれのライセンスに従います。

## 対応プラットフォーム

- **Android 11 以降、arm64 と x86-64。** [リリース](https://github.com/EtherAura/xenogears-pc/releases/latest)から機器に合った署名済み APK を選びます。インストール方法と旧機種での制限は [Android](docs/android-ja.md) をご覧ください。
- **FreeBSD 15 amd64。** [パッケージ](https://github.com/EtherAura/xenogears-pc/releases/latest)を `pkg install ./xenogears-pc-<version>-freebsd15-amd64.pkg` でインストールします。デスクトップのアイコンと `xenogears-pc` は北米版を起動します。日本版は `xenogears-pc --jp` で起動します。`--jp` は最初に指定してください。どちらも **F1 → システム（System） → エンジンとアップデート（Engine and updates） → エンジン（Engine）** で 2 つのエンジンから選べます。
- **Linux x86-64 と Windows x64。** [ダウンロード](https://github.com/EtherAura/xenogears-pc/releases/latest)
- **Steam Deck（SteamOS 3.8 以降）。** `steamdeck-x86_64` には必要なライブラリが入っています。動作確認は SteamOS の仮想マシンでのみ行いました。[準備のしかた](docs/building-ja.md#desktop-release-packages)
- **アップデート。** 許可すると、ゲームが更新を確認します。配布形式によってはインストールもできます。`.deb` は APT リポジトリで更新できます。[アップデート](docs/building-ja.md#updates)を参照してください。
- **アチーブメント。** 北米版のオリジナルディスクで RetroAchievements のカジュアルモードを使える任意機能です（初期設定はオフ）。**ゲーム設定（Game setup）** または **F1 → システム → アチーブメント（Achievements）** で有効にできます。プライバシー、送信される情報、サインアウトの方法は [アチーブメント](docs/achievements-ja.md) を参照してください。
- **不具合の報告。** **F1 → システム → 問題を報告（Report a problem）** で **報告を作成（Make a report）** を選びます。デスクトップでは ZIP を保存し、報告フォームを開けます。Android では **Report form** でコピーしたレポートをフォームに貼り付けてください。詳しくは[Windows、Linux、FreeBSD](docs/gameplay-ja.md#where-your-files-are) と [Android](docs/android-ja.md#if-the-app-closes-unexpectedly) の説明を参照してください。

[開発への参加](CONTRIBUTING.ja.md) · [セキュリティ](SECURITY.ja.md) · [行動規範](CODE_OF_CONDUCT.ja.md) · [ディスカッション](https://github.com/EtherAura/xenogears-pc/discussions)

<sub>本プロジェクトの成果物: GPL-3.0 以降。サードパーティのライブラリはそれぞれのライセンスに従います。Xenogears © Square Enix。非公式であり、権利者とは関係ありません。</sub>
