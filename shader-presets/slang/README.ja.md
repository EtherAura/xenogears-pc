[English](README.md) | 日本語

# PS1・PS2 用の slang プリセット

ゼノギアス（Xenogears）移植版がおすすめする 9 種類の CRT 設定（**F1 → 画面（Display） → シェーダー（Shaders） → おすすめ（Recommended）**）を、slang プリセット（`.slangp`）を読み込める PS1・PS2 のエミュレーター用のファイルにしたものです。それぞれにくっきり（Sharp）・標準（Standard）・やわらか（Soft）の 3 つがあります。シェーダーの設定はファイルに入っているので、手で設定する必要はありません。

## 入れ方

`shaders_slang` のコレクションがインストールされている必要があります。ここにあるファイルは設定だけで、シェーダー本体はコレクションのものを使います。

1. このフォルダを `shaders_slang` の中、コレクションの `crt` フォルダの隣にコピーします。フォルダ名は変えてもかまいませんが、必ず `shaders_slang` のすぐ下に置いてください。どのファイルも `../crt/` にあるプリセットを参照しています。
2. 下の表のファイルをシェーダーのプリセットとして読み込みます。

```
shaders_slang/
  crt/      the collection's own presets
  slang/    this folder
```

ファイルを読み込めないときは、そのファイルの 1 行目を見てください。`crt` フォルダになければならないプリセットの名前が書いてあります。

移植版で保存した自分の slang プリセットも、このフォルダに入れられます。**F1 → 画面 → シェーダー → おすすめ（Recommended）**でそのプリセットを選び、「slangプリセットを書き出す（Export slang preset）」を使って、移植版が示すファイルをコピーしてください。もとにしたプリセットやシェーダーは、移植版のシェーダーのフォルダの中と同じ場所で `shaders_slang` に入っている必要があります。

## どのファイルがどの見た目か

いちばんくっきりした設定から、いちばんぼやけた設定の順です。どれも平らな画面で、ブラウン管のふちはありません。

| 設定 | くっきり | 標準 | やわらか |
|---|---|---|---|
| CRT-Geom: 丸いビームとドットマスク | `crt-geom-sharp.slangp` | `crt-geom-standard.slangp` | `crt-geom-soft.slangp` |
| CRT-Easymode: きれいな画素に細い走査線とうすいマスク | `crt-easymode-sharp.slangp` | `crt-easymode-standard.slangp` | `crt-easymode-soft.slangp` |
| CRT-Hyllian: 放送用モニターのアパーチャーグリル | `crt-hyllian-sharp.slangp` | `crt-hyllian-standard.slangp` | `crt-hyllian-soft.slangp` |
| CRT-Lottes: 硬い走査線とシャドウマスク | `crt-lottes-sharp.slangp` | `crt-lottes-standard.slangp` | `crt-lottes-soft.slangp` |
| CRT-Royale: RGB モニター、スロットマスク、ハレーションは少なめ | `crt-royale-sharp.slangp` | `crt-royale-standard.slangp` | `crt-royale-soft.slangp` |
| CRT-Guest-Advanced: ハレーションとブルームのある RGB モニター | `crt-guest-advanced-sharp.slangp` | `crt-guest-advanced-standard.slangp` | `crt-guest-advanced-soft.slangp` |
| CRT-Consumer: RGB 接続の家庭用テレビ、やわらかいビーム、少しのグロー | `crt-consumer-sharp.slangp` | `crt-consumer-standard.slangp` | `crt-consumer-soft.slangp` |
| CRT-Guest-Advanced NTSC: コンポジット接続の家庭用テレビ | `crt-guest-advanced-ntsc-sharp.slangp` | `crt-guest-advanced-ntsc-standard.slangp` | `crt-guest-advanced-ntsc-soft.slangp` |
| NewPixie: ぼけたピントと残像、質の悪いケーブルでつないだ古いテレビ | `newpixie-crt-sharp.slangp` | `newpixie-crt-standard.slangp` | `newpixie-crt-soft.slangp` |

## ファイルに入れられないもの

- **PS1 の解像度の絵。** 移植版は、これらのシェーダーに PS1 の解像度の絵を渡します。エミュレーターでは、これはエミュレーター側の設定です。内部解像度を 1x にしてください。
- **テレビの色（TV colour）。** 移植版は、シェーダーの前に絵をテレビの色にできます（**F1 → 画面 → テレビの色**）。この処理は移植版の一部で、これらのファイルには入っていません。

設定は Xenogears に合わせて作ったものです。ほかのゲームで使っても、設定は同じです。
