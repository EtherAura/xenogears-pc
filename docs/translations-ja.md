[English](translations.md) | 日本語

# 翻訳されたテキストで遊ぶ

ダウンロードできる北米版は英語で遊べます。お手持ちの元の北米版ディスクからゲームを起動し、翻訳されたテキスト、フォント、ラベルの読み込み元として、パッチを当てたコピーを選んでください。v2026.11.20 以降では、**言語（Language）** で翻訳を選べます。

## 翻訳を選ぶ

**F1 → システム（System） → Language and text → 言語（Language）** を開きます。ディスクの言語、もう一方の地域版（そのディスクが見つかった場合）、登録したイメージの組、インストールしたテキストパックのどれかを選びます。選んだ言語は、会話、バトル、名前、メニューと、そこで絵として描かれた文字に使われます。選択はすぐに保存されます。変更を確かめるには、新しい会話を開くか、メニューを開き直すか、新しいバトルを始めてください。

パッチを当てたイメージを登録するには、**翻訳の読み込み元（Translation sources） → テキストイメージ（Text images）** を開き、イメージのパスと翻訳の名前を入力してから **このディスクを登録（Remember these images）** を選びます。名前を付けた組は複数登録できます。使えるディスクが 1 枚だけの組は、一覧でそのことが示されます。**種類別のテキスト設定（Individual text settings）** では読み込み元を組み合わせられ、そのときセレクターには **カスタム（Custom）** と表示されます。**This menu** の **設定画面の言語（Interface language）** で、F1 メニューとおまけの言語が変わります。

1. 翻訳チームのパッチを、北米版ディスクイメージ 2 枚の**コピー**に当てます。ディスクの設定では、元の 2 枚を選んだままにしておきます。
2. **F1 → システム → Language and text → 翻訳の読み込み元 → テキストイメージ** を開きます。パッチを当てたディスク 1 とディスク 2 のイメージのパスと翻訳の名前を入力し、**このディスクを登録** を選びます。
3. **言語** でその名前を選びます。メニューとバトルの文字を確かめるには、ゲームのメニューを開き直すか、新しいバトルに入ってください。

**Atelier Français 1.1** では、パッチャーの `Patched` または `Undub_patched` フォルダーにある CUE または BIN をそのまま入力します。移植版は、フランス語のテキスト、フォント、バトルのコマンドホイールをそこから直接読み込みます。[Atelier のパッチと手順](https://ateliertraduction.forumgaming.fr/t51-mise-a-jour-de-xenogears-en-v1-1)

**Helsionium のドイツ語**では、xdelta を北米版ディスク 2 枚のコピーに当てます。ディスク 1 はバージョン 1.03-final-cd1fix、ディスク 2 はバージョン 1.03-final です。それらのイメージを **テキストイメージ** に入力して名前を付け、**言語** でその名前を選びます。移植版は、そこからドイツ語のテキストとフォントを読み、パッチが字幕を入れたムービーもそこから再生します。[Helsionium のパッチと手順](https://xenogears.helsionium.eu/deutsch/)

**737 の中国語版**（J2C 1.21、簡体字）では、2 つの PPF パッチを、お手持ちの**日本版**ディスクのコピーに当てます。`SLPS_011.60` はディスク 1（SLPS-01160）に、`SLPS_011.61` はディスク 2（SLPS-01161）に当てます。ゲームはいつもどおり北米版ディスクから起動します。パッチを当てた日本版のイメージを **テキストイメージ** に入力して名前を付け、**言語** でその名前を選びます。移植版は、そこから中国語のテキストとパッチ独自のフォントを読みます。パッチのスタートメニュー、エンカウントの切り替え、真上からのカメラ、早送りボタンはプログラムなので、移植版では動きません。中国語には v2026.11.33 より新しいダウンロード版が必要です。[パッチと説明](https://www.romhack.ing/database/content/entry/PtNv5JQBNs8FWu0CuHnL/xenogears-chinese-translation)

北米版ビルドで日本語のゲームテキストを読むには、お手持ちの日本版ディスクを用意し、**言語** で **日本語（Japanese）** を選びます。インストールしたテキストパックは名前で一覧に出ます。パックには独自のムービー字幕を入れることができます。ムービーに字幕を入れたパッチでは、そのイメージからムービーを再生します。[翻訳されたムービー](#translated-movies) を参照してください。読み込み元に字幕トラックがないときは、セレクターが別付けの字幕をオフにします。日本語版のバトルボイスとムービー音声は、**F1 → サウンド（Audio）** で別に設定します。[サウンドの設定](gameplay-ja.md#controls-and-audio)

### ゲーム内のアクセント付き文字

移植版は、選んだテキストイメージからテキストと一緒にフォントを読み込みます。Helsionium のフォントには、**ä**、**ö**、**ü**、**ß** など、ドイツ語で使う文字が含まれています。下のステータス画面では **Kämpferkappe** と **Ausrüstung** が表示されています。737 の中国語版のパッチは、フォントをディスクの別の場所に置き、グリフをより小さく詰めて収めています。移植版はそのフォントを読み込んで展開します。テキストパックにも独自のグリフを入れられます。翻訳文に必要なグリフがない場合は、元のディスクの文が表示されます。

<a id="translated-movies"></a>
## 翻訳されたムービー

翻訳によっては、ムービーの映像にも字幕を入れています。そのようなイメージの組を **言語** で選ぶと、ムービーはそのイメージから、パッチの字幕付きで再生されます。ゲーム自体はこれまでどおり元のディスクから動きます。v2026.11.39 より新しいダウンロード版が必要です。

| パッチ | 文字が翻訳されたムービー |
|---|---|
| イタリア語 · SadNES cITy のムービーパッチ | 11 本。ムービーパッチはディスクごとに別のダウンロードで、英語音声のものと日本語音声のもの（"audio giapponese"）があります。テキストのパッチと同じコピーに、ムービーパッチを先に当てます。[パッチと手順](https://www.sadnescity.it/traduzioni/xeno/xeno.php) |
| スペイン語 · Romhack Hispano v1、"con videos" | 同じ 11 本。"sin videos" 版ではムービーは英語のままです。[パッチと手順](https://xenogears.romhackhispano.org/traduccion.html) |
| ドイツ語 · Helsionium 1.03-final | オープニングの文字を含む 11 本。[パッチと手順](https://xenogears.helsionium.eu/deutsch/) |
| フランス語 · Atelier Traduction 1.1 | オープニングの文字。[パッチと手順](https://ateliertraduction.forumgaming.fr/t51-mise-a-jour-de-xenogears-en-v1-1) |
| 中国語 · 737 J2C 1.21 | なし。ムービーはディスクのままです。 |

**F1 → システム → Language and text → 字幕（Subtitles）** には、ムービーに字幕のある登録済みの翻訳が **（映像内）** の印付きで並びます。それを選ぶと、ゲームテキストを別の言語にしたまま、その翻訳のムービーを見られます。**オフ（Off）** で元のムービーになります。別付けの字幕トラックは元のムービーに重ねて表示するので、両方が同時に出ることはありません。

**カットシーン音声（Cutscene audio）** を日本語にすると、英語の音声に合わせた字幕は少し早く、または遅く出ることがあります。SadNES cITy の日本語音声のムービーパッチは、日本語の音声に合わせてあります。下の画像は、日本語音声の同じ場面を 2 通りで示しています。SadNES cITy の映像内の字幕と、元のムービーに重ねた移植版独自のイタリア語字幕トラック（ゲームのフォント）です。**字幕 → 日本語の訳（Japanese translation）** は、日本語の音声に合わせた移植版独自の字幕トラックです。**字幕の言語（Caption language）** で、設定画面の言語（イタリア語、スペイン語、ドイツ語、フランス語、ポルトガル語、ロシア語、日本語、中国語）か英語で表示します。どちらも v2026.11.39 より新しいダウンロード版が必要です。

| SadNES cITy、日本語音声：映像内の字幕 | 元のムービー、日本語音声：移植版のイタリア語字幕 |
|---|---|
| ![ディスク 1 の 2 本目のムービーのグラーフ。映像内に SadNES cITy の字幕「Non te lo lascerò mai avere...」](img/translations/movie-it-burned.png) | ![元のムービーの同じコマ。ゲームのフォントで移植版のイタリア語字幕「Lui non te lo consegnerò.」](img/translations/movie-it-captions.png) |

これらの結果は、v2026.11.39 より新しい開発版ビルド（Original エンジン、Linux x86-64）によるものです。

## v2026.11.20 より前のダウンロード版

v2026.11.17 には **言語** のセレクターがなく、Atelier のフランス語のイメージを直接読むこともできません。

イタリア語やスペイン語のように、パッチを当てたイメージからそのまま使える翻訳では、次の手順に従います。

1. 翻訳チームのパッチを、北米版ディスクイメージ 2 枚の**コピー**に当てます。ディスクの設定では、元の 2 枚を選んだままにしておきます。
2. **F1 → システム → Language and text → テキストイメージ** を開きます。パッチを当てたディスク 1 とディスク 2 のイメージのパスを入力し、それぞれ **使う（Use）** を選びます。
3. **会話（Dialogue）**、**バトルの文字（Battle text）**、**ゲームのメニュー（Game menus）**、**名前・アイテム（Names, items）** で **テキストイメージ（Text image）** を選びます。メニューとバトルで絵として描かれた文字には、**文字入りの絵も（Pictures with text too）** を有効にします。それらの文字を確かめるには、ゲームのメニューを開き直すか、新しいバトルに入ってください。

そのセクションの **言語** の行は、F1 メニューとおまけの表示を英語と日本語で切り替えます。北米版ビルドで日本語のゲームテキストを読むには、お手持ちの日本版ディスクを用意し、ゲームテキストの各行で **日本語** を選びます。**ディスク（Disc）** を選ぶと、その行は実行中のゲーム本来のテキストに戻ります。

<a id="french-with-atelier-traduction-11"></a>
### フランス語（Atelier Traduction 1.1）

1. Atelier の 1.1 パッチを、北米版ディスク 2 枚のコピーに当てます。パッチャーが作る `Patched` フォルダーは残しておきます。同時に作られる `Undub_patched` フォルダーもテキストには使えます。[Atelier のパッチと手順](https://ateliertraduction.forumgaming.fr/t51-mise-a-jour-de-xenogears-en-v1-1)
2. 2 つの Python ファイルを同じフォルダーに保存します。北米版のオリジナルエンジンの実行ファイル、元の北米版ディスク 1、パッチャーの出力フォルダーを指定してヘルパーを実行します。例のパスはご自分のものに置き換えてください。一時領域として約 1.5 GB を空けておいてください。ヘルパーはパッチを当てた 2 枚のイメージを確認し、ゲームを使って、フランス語のテキスト、フォント、バトルの文字を収めた個人用パックを書き出します。[フランス語パックのヘルパー](https://raw.githubusercontent.com/EtherAura/xenogears-pc/main/tools/atelier_text_pack.py) · [ディスクリーダー（xenofs.py）](https://raw.githubusercontent.com/EtherAura/xenogears-pc/main/tools/xenofs.py)

   ```sh
   python3 atelier_text_pack.py --game "/path/to/bin/xenogears" --retail "/path/to/original Disc 1.cue" --french "/path/to/Patched"
   ```

3. 元の北米版ディスクからゲームを起動します。**F1 → システム → Language and text** で、会話、バトルの文字、ゲームのメニュー、名前・アイテムに **Atelier Français 1.1** を選びます。メニューとバトルには **文字入りの絵も** を有効にします。

フランス語のコマンドホイールに **Attack** と表示されたままなら、古い `atelier-fr` フォルダーをパックのディレクトリの外へ移し、更新されたヘルパーを実行してから新しいバトルを始めてください。

v2026.11.17 でフランス語の BIN を直接選ぶと、フェイのせりふは英語のままです。このパッチはファイルテーブルの未使用のスロットに追加のデータを入れており、このリリースはそれを無効なファイル項目として読みます。ヘルパーは一時コピーの中でこれらのスロットに対処します。v2026.11.20 以降は Atelier のイメージを見分けて、これらのスロットに自分で対処します。[イメージを直接選んだ結果](img/translations/field14-fr.png)

## どの翻訳が使えるか

以下は **Linux x86-64 版のオリジナルエンジン**での結果です。ドイツ語の会話とバトルは v2026.11.28 で撮影しました。ドイツ語のステータス画面は、上段の表示を修正した開発版で撮影しました。中国語の確認には v2026.11.33 より新しい開発版を使いました。ほかの確認には v2026.11.17 を使いました。[v2026.11.28](https://github.com/EtherAura/xenogears-pc/releases/tag/v2026.11.28) · [v2026.11.17](https://github.com/EtherAura/xenogears-pc/releases/tag/v2026.11.17)

| 翻訳 | 確認結果 |
|---|---|
| イタリア語 · SadNES cITy 1.2.1 | 両ディスクでイタリア語の会話と装備のテキストが表示されました。バトルでは **Attacco** と **Tempo** が表示されました。ステータスのラベルの一部は英語のままでした。[パッチと手順](https://www.sadnescity.it/traduzioni/xeno/xeno.php) |
| スペイン語 · Romhack Hispano v1 | テキストとグラフィックを訳した版で、両ディスクにスペイン語の会話、メニューのラベル、装備の名前が表示されました。バトルのコマンドは **Atacar** でした。ステータスのラベルの一部は英語のままでした。[パッチと手順](https://xenogears.romhackhispano.org/traduccion.html) |
| ドイツ語 · Helsionium 1.03-final | ディスク 1（1.03-final-cd1fix）では、ドイツ語の会話、装備名、バトルの **Angriff** と **Zeit** が表示されました。ディスク 2（1.03-final）では、ドイツ語のナレーションが表示されました。どちらもパッチ済みイメージをテキストの読み込み元として直接使いました。[パッチと手順](https://xenogears.helsionium.eu/deutsch/) |
| 中国語 · 737 J2C 1.21 | パッチを当てた日本版のイメージを、北米版ビルドのテキストイメージとして使いました。両ディスクで中国語の会話とナレーションが表示されました。バトルのコマンドは **攻击** で、ステータス画面には中国語の能力値のラベルと装備名が表示されました。バトルのゲージとステータスメニューのコマンドは北米版のラベルのままでした。日本版ディスクのテキストを使ったときも同じです。[パッチと説明](https://www.romhack.ing/database/content/entry/PtNv5JQBNs8FWu0CuHnL/xenogears-chinese-translation) |
| 英語 · Perfect Works Build 0.11.4 | テストしたテキストを使うには、**`story_mode_script`** プリセットでパッチを当てたご自分のイメージを使ってください。ディスク 2 で、改訂された英語のナレーションが表示されました。6 つの `all_*` プリセットはすべて、両ディスクで検証に失敗しました。`bug_fixes` と `story_mode` のイメージは検証に通りましたが、会話はテストしていません。テキストイメージを選んでも、ゲームプレイのルールは PC 版のエンジンが決めたままです。[Perfect Works のリリース](https://github.com/PWBuild-Team/Perfect_Works_Build/releases/tag/0.11.4) |
| フランス語 · Atelier Traduction 1.1 | 個人用パックで、両ディスクにフランス語の会話と装備のテキストが表示されました。更新されたヘルパーでは、ディスク 1 のバトルのコマンドホイールに **Attaque**、ゲージに **Temps** と表示されます。[フランス語の設定](#french-with-atelier-traduction-11) |
| ブラジルポルトガル語 · TransXeno | このチームの翻訳との互換性は**未確認**です。別に用意した 2 行だけのポルトガル語テストパックでは、足りないグリフをパックが補うと、アクセント付きの会話が表示されました。北米版の標準フォントでは、2 行とも英語に戻りました。[TransXeno の翻訳のスクリーンショット](https://transxeno.blogspot.com/2010/06/novas-imagens-da-traducao.html) |

## スクリーンショットの比較

PC のスクリーンショットでは、同じ場面を言語ごとに見比べられます。PS1 のバトルのスクリーンショットは、Atelier のパッチを当てたディスクで同じコマンドホイールを写したものです。ディスク 2 のナレーションにはストーリーのネタバレがあります。

### ディスク 1 の会話

フェイのせりふは、北米製品版では「Whew! That about does it...」、Atelier のパックでは「Fiou ! Ça devrait suffire...」、737 の中国語版では「呼～！就先画到这里……」です。

| 北米製品版 | Atelier Français 1.1 パック | 737 中国語版 |
|---|---|---|
| ![北米製品版、フェイの会話](img/translations/field14-us.png) | ![フェイがフランス語で「Fiou ! Ça devrait suffire...」と話す](img/translations/field14-fr-pack.png) | ![フェイが中国語で「呼～！就先画到这里……」と話す](img/translations/field14-zh.png) |

| SadNES cITy イタリア語 | Romhack Hispano スペイン語 | Helsionium ドイツ語 |
|---|---|---|
| ![SadNES cITy イタリア語、フェイの会話](img/translations/field14-it.png) | ![Romhack Hispano スペイン語、フェイの会話](img/translations/field14-es.png) | ![フェイのドイツ語のせりふ「Hui! Das sollte reichen...」](img/translations/field14-de.png) |

### バトルとステータス

ディスク 1 のバトルのコマンドホイールでは、フランス語のコマンド **Attaque** と **Temps** のゲージが、Beetle PSX で動かした Atelier のパッチ済みディスク 1 と一致しています。イタリア語のコマンドは **Attacco**、スペイン語のコマンドは **Atacar**、中国語のコマンドは **攻击** です。

| PC v2026.11.17 の Atelier パック | PS1 で動かした Atelier のパッチ済みディスク 1 |
|---|---|
| ![PC のコマンドホイール。Attaque の上に Temps と PA](img/translations/battle-fr-wheel.png) | ![Atelier の PS1 のコマンドホイール。Attaque、Temps、PA](img/translations/battle-fr-ps1.png) |

| イタリア語のバトルコマンド | スペイン語のバトルコマンド | ドイツ語のバトルコマンド |
|---|---|---|
| ![イタリア語のバトルコマンド、バトル画面](img/translations/battle-it.png) | ![スペイン語のバトルコマンド、バトル画面](img/translations/battle-es.png) | ![ドイツ語のコマンドホイールに Angriff、ゲージに Zeit と表示](img/translations/battle-de.png) |

| イタリア語のステータス画面 | スペイン語のステータス画面 |
|---|---|
| ![イタリア語のステータス画面](img/translations/status-it.png) | ![スペイン語のステータス画面](img/translations/status-es.png) |

古いビルドでは、Helsionium のステータス画面で上段の文字が欠けることがあります。その場合は **種類別のテキスト設定 → ゲームのメニュー** の **Pictures with text** を **オフ（Off）** にしてゲームのメニューを開き直すと、北米版のラベルが表示されます。

| フランス語のステータス画面 | ドイツ語のステータス画面 |
|---|---|
| ![Force、Défense、Tenue de Kung Fu が表示されたフランス語のステータス画面](img/translations/status-fr-pack.png) | ![上段に Level、Erfahr.、Nächster Level、装備欄に Kämpferkappe などが表示されたドイツ語のステータス画面](img/translations/status-de.png) |

| 中国語のバトルコマンド | 中国語のステータス画面 |
|---|---|
| ![中国語のコマンドホイールに 攻击 と表示](img/translations/battle-zh.png) | ![能力値のラベル 攻击力、防御力 と装備名 武斗装、武斗帽子 が表示された中国語のステータス画面](img/translations/status-zh.png) |

### ディスク 2 のナレーション

ナレーションの同じ場面で、Perfect Works の `story_mode_script` プリセットによる言い回しの変更と、フランス語、イタリア語、スペイン語、ドイツ語、中国語の訳文を見比べられます。

| 北米製品版 | Atelier Français 1.1 パック | Perfect Works 英語版 |
|---|---|---|
| ![北米製品版、ディスク 2 のナレーション](img/translations/field618-us.png) | ![「J’étais impuissant...」で始まるフランス語のディスク 2 のナレーション](img/translations/field618-fr-pack.png) | ![Perfect Works 英語版、ディスク 2 のナレーション](img/translations/field618-pw-story.png) |

| SadNES cITy イタリア語 | Romhack Hispano スペイン語 | Helsionium ドイツ語 |
|---|---|---|
| ![SadNES cITy イタリア語、ディスク 2 のナレーション](img/translations/field618-it.png) | ![Romhack Hispano スペイン語、ディスク 2 のナレーション](img/translations/field618-es.png) | ![「Ich war machtlos...」で始まるドイツ語のディスク 2 のナレーション](img/translations/field618-de.png) |

| 737 中国語版 |
|---|
| ![「我无能为力……」で始まる中国語のディスク 2 のナレーション](img/translations/field618-zh.png) |

### ブラジルポルトガル語のフォントの確認

どちらも同じ 2 行の診断用パックを使っています。北米版の標準フォントでは英語に戻ります。アクセント付きのグリフを補うと、ポルトガル語の行が表示されます。TransXeno そのものはテストしていません。

| 北米版の標準フォント | アクセント付きグリフ入りのパック |
|---|---|
| ![北米版の標準フォント、フェイの会話](img/translations/field14-pt-demo.png) | ![アクセント付きグリフ入りのパック、フェイの会話](img/translations/field14-pt-font.png) |

## トラブルシューティング

ゲーム内の文が英語のまま表示されるなら、その文の種類に当たるゲームテキストの行の下にある状態表示を確認してください。移植版は、読み込み元を読めないときや、置き換えるテキストがその場面のスクリプトに合わないときは、実行中のディスクのテキストをそのまま使います。Linux では、次のコマンドでパッチを当てた 2 枚のイメージを確認できます。

```sh
xenogears --verify-discs "/path/to/patched-disc-1.cue" "/path/to/patched-disc-2.cue"
```

チェックに通れば、イメージの識別とファイルテーブルは確認できています。翻訳そのものを確かめるには、言い回しが変わっているとわかっている場面を開いてください。

このコマンドは 737 の中国語版のイメージを受け付けません。日本版のディスクであり、パッチがファイルテーブルに独自のプログラムを入れているためです。代わりに **テキストイメージ** に入力してください。ゲームはそこからテキスト、フォント、ラベルだけを読みます。
