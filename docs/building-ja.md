[English](building.md) | 日本語

# ビルド方法

移植版は、お手持ちのディスクを使ってソースからビルドします。実行ファイルにはゲームのデータが含まれていません。起動するたびにディスクイメージからゲームを読み込むため、そのビルドが対象とする版のディスクイメージが必要です。

## 必要なもの

- bash、curl、tar、git、make、gcc、cpp、Python 3、Ninja、CMake 3.25 以降が入った Linux x86-64。
- C と C++ のコンパイラー、SDL 3、Vulkan のヘッダー、`glslc`。
- LLVM の `llvm-dwarfdump`。ビルドごとのステートスキーマを書き出すのに使い、これがあるとスロットのセーブステートを移植版の別のバージョンでも読み込め、任意の [アチーブメント](achievements-ja.md) も利用できます（`-DXG_STATE_SCHEMA=OFF` を付けると、どちらもなしでビルドできます）。
- Vulkan 1.1 以降に対応した GPU とドライバー。
- 任意: Khronos glslang（シェーダープリセット用）と dav1d（AV1 のムービーパック用）。
- Redump 形式の `.cue`/`.bin` イメージにしたお手持ちのディスク: 北米版（SLUS-00664）または日本版（SLPS-01160）。

root 権限は不要です。`tools/setup.sh` が PS1 のツールチェーンを `tools/toolchain` に、Python のパッケージを `.venv` に入れます。

### FreeBSD amd64

FreeBSD 15.1 でのビルドには、Clang と、`binutils`、`cmake-core`、`ninja`、`sdl3`、`shaderc`、`vulkan-headers`、`vulkan-loader` のパッケージを使います。バージョンを固定した PS1 のコンパイラーと Python のツールは、マッチングビルド（製品版と 1 バイト単位で一致するビルド）の FreeBSD 向けセットアップに従って用意してください。CMake には新しいビルドフォルダーを指定してください。そうすると、再配置可能なゲームモジュールに使う GNU の `ld.bfd` と `objcopy` を CMake が見つけられます。下の通常のビルドターゲットは、照合済みの同じ製品版の入力で動きます。

どのリリースにも FreeBSD のパッケージがあり、リリースのソースから FreeBSD 15.1 amd64 上でビルドしています。自分でビルドするには、両方のディスク（北米版と日本版の Disc 1）を展開したチェックアウトで次を実行します。

```sh
sh packaging/build-freebsd-release.sh --version VERSION --out release
```

北米版と日本版の実行ファイルを両エンジン入りでビルドし（ステートのスキーマ用に `gcc14` と `llvm` のパッケージも必要です）、Linux の tarball と同じようにお手元のモジュールイメージと照らし合わせて確認してから、`xenogears-pc-VERSION-freebsd15-amd64.pkg` とその `.sha256` を `release` に書き出します。

## 手順

```bash
tools/setup.sh
source .venv/bin/activate      # fish: source .venv/bin/activate.fish
```

イメージは Redump の名前のまま、ディスクごとにフォルダーを分けて `bin/` の下に置きます。

```
bin/Xenogears (USA) (Disc 1)/Xenogears (USA) (Disc 1).cue + .bin
bin/Xenogears (USA) (Disc 2)/Xenogears (USA) (Disc 2).cue + .bin
```

ビルドに必要なのはディスク 1 だけです。続けて次を実行します。

```bash
python tools/extract.py us     # the game's code files, checked against retail
python tools/configure.py us   # split them and write build.ninja
ninja                          # rebuild every module and check it byte for byte
python tools/pc_sources.py     # source lists for CMake
cmake -S port -B build/pc/release -G Ninja -DCMAKE_BUILD_TYPE=Release -DXG_VERSION=US -DXG_EXTRAS=ON
cmake --build build/pc/release
build/pc/release/xenogears --setup
```

日本版では `jp` と `-DXG_VERSION=JP` を使い、専用のビルドフォルダー（例: `build/pc/release-jp`）に分けてビルドします。

<a id="first-start"></a>
## 初回起動

![セットアップ画面](img/building-setup.png)

`--setup` を付けるとセットアップ画面が開きます。イメージを入れたフォルダー（3 階層下のフォルダーまで探して、両方のディスクを見つけます）と、必要なら PS1 の BIOS を選びます。BIOS がなくても、空欄のままになるのはメモリーカード画面のセーブ名と一部のスクロールする文字だけです。同じページで言語も設定します: ゲームの文字や翻訳、ムービーの音声と字幕、バトルのボイスです（[翻訳と MOD](translations-ja.md#choose-a-translation)）。2 回目以降の起動では、保存したパスが使われます。あとからもう一度セットアップ画面を開くには、`--setup` を付けて起動するか、**F1 → システム（System） → ディスクと BIOS（Discs and BIOS） → セットアップ（Setup）** で **セットアップをやり直す...（Run the setup again...）** を選びます。

設定、メモリーカード、ステートセーブは `~/.local/share/xenogears/`（Windows では `%APPDATA%\xenogears\`）に保存されます。ポータブル版ではゲームの隣に保存されます（[ファイルの保存場所](gameplay-ja.md#where-your-files-are)）。

## 強化エンジン

移植版には 2 つのエンジンがあります。PlayStation と同じ動作のオリジナルエンジンと、移植版独自の強化エンジンです。リリースのパッケージに入っている実行ファイルは、どれも両方のエンジンを含みます。FreeBSD のパッケージには、北米版と日本版の実行ファイルが 1 つずつ入っています。エンジンは初回起動時のセットアップ画面か **F1 → システム（System） → エンジンとアップデート（Engine and updates） → エンジン（Engine）** で選びます。切り替えるとゲームが再起動します。

`-DXG_ENGINE=both` を付けると、この実行ファイルがビルドされます。両方のエンジンをビルドするので、時間はおよそ 2 倍かかります。開発用には、`-DXG_ENGINE=original`（標準。上の手順で使っています）と `-DXG_ENGINE=enhanced` でエンジンを 1 つだけビルドでき、それぞれ `xenogears` と `xenogears-enhanced` になります。後者を `build/pc/enhanced` にビルドするか `xenogears` と同じ場所に置けば、**F1 → システム → エンジンとアップデート → エンジン** で 2 つを切り替えられます。

## Windows

上の手順のあと、`tools/build_windows.sh [--jp] [--debug] [OUTDIR]` を使うと MinGW-w64 で Windows 向けにクロスビルドできます。必要なのは `x86_64-w64-mingw32-gcc`、CMake、Ninja、`glslc` と、3 つのソースの tarball です。tarball は SDL 3 と、シェーダープリセットとムービーパックの AV1 動画に使う glslang と dav1d（Meson）です。それぞれのバージョン、URL、SHA-256 は `tools/deps.json` にあります。`python tools/deps.py fetch` はこれらを `tools/toolchain-src` にダウンロードし、SHA-256 が一致したファイルだけを残します。ビルドそのものは何もダウンロードしません。`--dist` を付けると配布用のビルドになり、実行ファイルにビルドしたマシンのパスもリンクした時刻も残りません。成果物は標準で `build/pc/dist/xenogears-us-windows-x86_64` に作られ、両方のエンジンを含む `xenogears.exe` と `SDL3.dll` が入ります。リリースも同じ方法でビルドしますが、ホストの MinGW-w64 ではなく、バージョンを固定した Debian のビルド環境とその MinGW-w64 を使います（下記）。

<a id="desktop-release-packages"></a>
## デスクトップ向けリリースパッケージ

[リリースのページ](https://github.com/EtherAura/xenogears-pc/releases/latest)から amd64 の `.deb` をダウンロードし、`sudo apt install ./FILE.deb` を実行します。ファイル名は、ダウンロードしたファイルの名前に置き換えてください。対応する Ubuntu は 26.04 LTS 以降です。同じパッケージを Debian Forky（testing）でもインストールし、ディスクのセットアップ画面まで進むことを確認しました。

SteamOS 3.8 以降の Steam Deck では、`steamdeck-x86_64.tar.gz` をダウンロードします（v2026.12.24.0 より新しいリリースにあります）。中身は Linux 版で、SDL 3 と dav1d を専用のフォルダーに同梱しています。ゲームには SDL 3.4 が必要ですが、SteamOS 3.8 の SDL は 3.2 で、システムフォルダーも読み取り専用だからです。デスクトップモードでホームフォルダーに展開し、`bin/xenogears` を一度起動してディスクを選びます。そのあと `bin/xenogears` を右クリックして **Add to Steam**（Steam に追加）を選ぶと、ゲームモードの「非 Steam ゲーム」に表示されます。ソフトウェア Vulkan を使う VM 上の SteamOS 3.8.14 では、インストールと起動を確認しました。Steam Deck の実機では未確認です。

Windows x64 では、ダウンロードした `setup.exe` を実行して移植版をインストールします。ポータブル版として使うには、`.zip` を展開し、展開したフォルダーの `xenogears.exe` を起動します。どちらのダウンロードにも SDL のランタイムが入っていて、上に書いた Vulkan ドライバーが必要です。

[RecompLauncher](https://github.com/elripalda/RecompLauncher) は、Windows と Linux でこの移植版のインストール、起動、アップデートができます。`.zip`、Linux の tarball、Steam Deck 用のアーカイブ（v2026.12.24.0 より新しいリリース）には、その設定ファイル `recomplauncher.json` が入っています。ランチャーは 2 枚のディスクのイメージを尋ね、[セーブフォルダー](gameplay-ja.md#where-your-files-are) をゲームのフォルダーの中の `recompdata` に置き、セーブをバックアップできます。最初の起動では、任意の BIOS と言語を選ぶための設定画面がこれまでどおり開きます。Play を押すとゲームが直接起動します。プレイ前にプリセットやエンジンを選ぶには、RecompLauncher の **Pre-game menu** を **Always show** にします。**Use the game's setting** ではゲーム内の設定に従います。どちらを選んでも設定ファイルは書き換わりません。アップデートはランチャーに任せ、ゲーム自身は行いません。以前のセーブは自動では移りません。ゲームを終了して、それまでのセーブフォルダーの中身を `recompdata` にコピーしてください。

FreeBSD 15 amd64 では、リリースのパッケージが北米版と日本版のディスクに対応しています。`pkg install ./xenogears-pc-VERSION-freebsd15-amd64.pkg` でインストールします。VERSION は、ダウンロードしたファイルのバージョンに置き換えてください。パッケージの起動コマンド `xenogears-pc` は北米版のビルドを起動し、デスクトップエントリーも北米版のビルドを起動します。日本版のディスクでは `xenogears-pc --jp` を実行します。`--jp` オプションはこの FreeBSD の起動コマンドだけのもので、最初に指定する必要があります。`xenogears-pc --jp --setup` は日本版のビルドのセットアップ画面を開きますが、ほかの引数のあとに置いた `--jp` は、そのまま北米版のビルドに渡されます。パッケージには北米版と日本版の実行ファイルが 1 つずつ入っていて、どちらも両方のエンジンを含みます。オリジナルエンジンか強化エンジンかは、初回起動時のセットアップ画面か **F1 → システム → エンジンとアップデート → エンジン** で選びます。上に書いた Vulkan ドライバーが必要です。

Linux x86-64 のホストでは、リリースを作るコマンドに bubblewrap、Python 3、Docker が必要です。Docker は、キャッシュする 3 つのビルド環境を一度だけ準備します。Linux 向けビルドと NSIS コンパイラーに使う Ubuntu の環境、Windows 向けビルドに使う Debian の MinGW-w64 の環境、Steam Deck 用アーカイブに入れる 2 つのライブラリに使う Debian 13 の環境です（`packaging/deb_ubuntu.Dockerfile`、`packaging/mingw_debian.Dockerfile`、`packaging/steamdeck_debian.Dockerfile`。いずれもイメージのダイジェストとアーカイブのスナップショットで固定してあるので、誰がビルドしても同じコンパイラーになります）。ビルドはその中で、オフラインで行います。

```bash
bash build-release.sh --fetch-only --cache release-cache
bash build-release.sh --discs bin --cache release-cache --version YYYY.MM.DD.R --out release
```

2 つ目のコマンドは北米版ディスク 1 のイメージを使い、オフラインでビルドします。バージョンは 2026.11.40 までは YYYY.MM.N、2026.12.01.0 からは YYYY.MM.DD.R です。中身の検査に通ると、Linux の tarball、Steam Deck 用のアーカイブ、Ubuntu amd64 の `.deb`、Windows のインストーラーと ZIP を書き出します。どのパッケージにも、両方のエンジンを含む 1 つの実行ファイル `xenogears` が入ります。

<a id="updates"></a>
## アップデート

**ゲーム設定**、ゲーム開始前の **プリセット**、または **F1 → システム → エンジンとアップデート** で、**アップデート確認** を **次の起動時にたずねる**（初期設定）、**1 日 1 回**、**しない** から選べます。Windows のインストーラーでも、セットアップを実行するアカウントについて同じ設定を選べます。初期状態では現在の設定を引き継ぎます。サイレントアップグレードでは設定は変わりません。開発版でも設定は保存されますが、確認は行いません。

`settings.ini` の `update_check=off` でも確認を止められます。1 日 1 回の確認では、GitHub から小さなファイルを 2 つ（アップデートの一覧とその署名）取得します。GitHub から応答がない場合は、プロジェクトのサイト（exodus.agartha.digital）に問い合わせます。リクエストにはあなたやお使いのコピーについての情報を含みません。署名が検証できない一覧は使いません。Linux と FreeBSD では確認にシステムの libcurl（`libcurl.so.4`。FreeBSD では `curl` パッケージ）を使い、ない場合は確認しません。

新しいリリースが出ると、**F1 → システム → エンジンとアップデート** に表示されます。Android アプリ、Linux の tarball、Steam Deck 用のアーカイブ、Windows のインストーラー版と ZIP 版は自分でインストールします（Install and restart）。`.deb`、Arch、Gentoo、FreeBSD のパッケージは新しいリリースが出たことを知らせるだけなので、パッケージマネージャーで更新してください（FreeBSD では新しいリリースの `.pkg` を `pkg install` します）。アップデート後の初回起動では短い通知が表示され、**F1 → システム → エンジンとアップデート** の **変更点（What changed）** から現在動かしているバージョンのリリースページを開けます。アップデートを確認するリリースのセーブステートのスロットは、そうしたほかのリリースでも、古いものでも新しいものでも読み込めます。「This version only」と表示されるスロットは、作ったリリースでしか読み込めません。

以前のリリースには強化エンジン用の 2 つ目の実行ファイルがあり、そのリリースのアップデートは新しいリリースの中にそれを探します。そうしたリリースを強化エンジンで遊んでいて Install and restart が失敗したときは、新しいリリースをダウンロードして、一度だけ手動でインストールしてください。

### APT リポジトリ

リリースは `.deb` 用の APT リポジトリにもなっているので、`apt upgrade` で移植版を最新に保てます。

```bash
sudo install -d /etc/apt/keyrings
sudo curl -fsSLo /etc/apt/keyrings/xenogears-pc-archive-keyring.asc \
    https://github.com/EtherAura/xenogears-pc/releases/latest/download/xenogears-pc-archive-keyring.asc
echo 'deb [signed-by=/etc/apt/keyrings/xenogears-pc-archive-keyring.asc] https://github.com/EtherAura/xenogears-pc/releases/latest/download/ ./' \
    | sudo tee /etc/apt/sources.list.d/xenogears-pc.list
sudo apt update && sudo apt install xenogears-pc
```

`gpg --show-keys /etc/apt/keyrings/xenogears-pc-archive-keyring.asc` で鍵を確認できます。フィンガープリントは `98D8 FE73 4486 2E22 A6CC 4BD1 F8DB C452 62B8 B7A6` です。

## ディスクなしでのビルド

リリースの Linux 向けと Windows 向けの実行ファイルは、ディスクのないマシンでもビルドし直せます。各リリースにはリンク用の表 `xenogears-pc-VERSION-link-tables.tar.gz` が付いています。そのリリースのタグをチェックアウトし、このファイルをダウンロードして、次を実行します。

```bash
bash build-release.sh --tables xenogears-pc-VERSION-link-tables.tar.gz --out release
```

`--only linux` または `--only windows` を付けると、どちらか一方だけをビルドします。必要なのは bubblewrap と、キャッシュするビルド環境の準備と Windows 用ライブラリの固定されたソースの取得を一度だけ行うための Docker（とネットワーク接続）です。ビルドそのものはオフラインで行います。表にあるのはゲームのデータのアドレス、サイズ、オフセット、ハッシュだけで、データそのものは入っていません。どちらの方法でも同じ実行ファイルができ、起動のたびにお手持ちのディスクからゲームを読み込みます。

表は、リリースをビルドする場所で、ディスクから、リリースのビルド環境のコンパイラーで作ったものです。表には、そのビルドが作って検査した各実行ファイルの SHA-256 も添えてあります。そのリリースのソースであれば、同じバイト列ができなければコマンドは失敗します。`--reproduce` を付けると、ソースが表のものと違う場合も失敗します。パッケージは作りません。パッケージの中身の検査にはディスクイメージが必要だからです。リポジトリのワークフロー「Build without a disc」は、リリースごとにこれを実行し、結果をそのリリースの Linux 向け tarball と Windows 向け `.zip` と比べます。

チェックアウトに `asm/` フォルダーがなく、表を `port/link-tables` に展開してあれば、通常の CMake のビルドも表からリンクします（`-DXG_LINK_FROM=tables` で指定できます）。表はビルド環境のコンパイラーに合わせてあるので、別のコンパイラーがオブジェクトのデータを違う並びに置いたところで、ビルドは古いソースデータ計画（stale plan）として止まります。

ディスクがある場合は、`bash build-release.sh --discs bin --write-tables port/link-tables` で自分のチェックアウトに合った表を書き出せます。このコマンドは Linux 向けと Windows 向けの実行ファイルをビルドして検査するだけで、パッケージは作りません。
