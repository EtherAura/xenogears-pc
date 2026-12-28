[English](README.md) | 日本語

# MiSTer FPGA 用のフィルターとシャドウマスク

ゼノギアス（Xenogears）移植版がおすすめする 9 種類の CRT 設定（**F1 → 画面（Display） → シェーダー（Shaders） → おすすめ（Recommended）**）を、MiSTer FPGA 自身のビデオフィルターでできるだけ近づけたものです。MiSTer FPGA は slang プリセットを読み込めないので、見た目ごとに水平フィルターと垂直フィルター、そしてほとんどの設定にはシャドウマスクを用意しています。それぞれにくっきり（Sharp）・標準（Standard）・やわらか（Soft）の 3 つがあります。

どれも近似です。プリセットの数値から計算したもので、実機では確認していません。

## 入れ方

1. `Filters` の中のファイルを MiSTer の `Filters` フォルダに、`Shadow_Masks` の中のファイルを `Shadow_Masks` フォルダにコピーします。
2. MiSTer の映像の設定で、同じ見た目の水平フィルター、垂直フィルター、シャドウマスクを選びます。同じ見た目のファイルは、名前の始まりが同じです。

走査線は垂直フィルターに入っています。画面の高さがゲームの絵の整数倍のとき、いちばんむらなく出ます。

ファイルはただのテキストなので、お使いのディスプレイに合わせて数値を変えられます。

## 自分で保存したプリセット

使えるのは、9 種類の設定のどれかをもとにして作ったプリセットだけです。それ以外の保存したプリセットには MiSTer のフィルターがなく、slang プリセットのファイルとしてだけ書き出せます。

移植版が書き出すのは slang プリセットのファイルで、そこからフィルターを作るのは移植版のソースに入っている小さなツールです。Python 3 とソースのコピーが必要です。

1. 移植版の **F1 → 画面 → シェーダー → おすすめ（Recommended）**で自分のプリセットを選び、「slangプリセットを書き出す（Export slang preset）」を使います。書き出した `.slangp` ファイルの場所は移植版が示します。
2. ソースのフォルダで、自分のファイルのパスと新しいフォルダの名前を指定して、次のように実行します。

   ```
   python tools/mister_filters.py --preset "My look.slangp" --folder my-filters
   ```

3. できたフォルダの `Filters` と `Shadow_Masks` の中のファイルを、上と同じように MiSTer にコピーします。ファイルにはプリセットの名前が付いています。CRT-Consumer や NewPixie をもとにしたプリセットには、シャドウマスクはありません。名前の文字が MiSTer で表示されないときは、ファイルの名前を変えてください。

書き出したファイルには、もとのプリセットと同じ数値の設定は入っていません。ツールは、必要な設定がファイルにないと、その名前を示して何も書き出しません。その場合は、`DOTMASK = "0.5"` のような行を、自分のプリセットでのその設定の数値で `.slangp` ファイルの最後に書き足し、もう一度実行してください。9 種類の設定のどれかを選んだあとに変えていない設定なら、このフォルダの隣の `slang` フォルダにある同じ見た目のファイルから、その行をコピーできます。

別の種類のマスクなど、このフィルターでは表せない数値があるときも、ツールは理由を示して止まります。

## どのファイルがどの見た目か

いちばんくっきりした設定から、いちばんぼやけた設定の順です。

| 見た目 | 水平フィルター | 垂直フィルター | シャドウマスク |
|---|---|---|---|
| CRT-Geom（くっきり） | `crt-geom-sharp-horizontal.txt` | `crt-geom-sharp-vertical.txt` | `crt-geom-sharp-mask.txt` |
| CRT-Geom（標準） | `crt-geom-standard-horizontal.txt` | `crt-geom-standard-vertical.txt` | `crt-geom-standard-mask.txt` |
| CRT-Geom（やわらか） | `crt-geom-soft-horizontal.txt` | `crt-geom-soft-vertical.txt` | `crt-geom-soft-mask.txt` |
| CRT-Easymode（くっきり） | `crt-easymode-sharp-horizontal.txt` | `crt-easymode-sharp-vertical.txt` | `crt-easymode-sharp-mask.txt` |
| CRT-Easymode（標準） | `crt-easymode-standard-horizontal.txt` | `crt-easymode-standard-vertical.txt` | `crt-easymode-standard-mask.txt` |
| CRT-Easymode（やわらか） | `crt-easymode-soft-horizontal.txt` | `crt-easymode-soft-vertical.txt` | `crt-easymode-soft-mask.txt` |
| CRT-Hyllian（くっきり） | `crt-hyllian-sharp-horizontal.txt` | `crt-hyllian-sharp-vertical.txt` | `crt-hyllian-sharp-mask.txt` |
| CRT-Hyllian（標準） | `crt-hyllian-standard-horizontal.txt` | `crt-hyllian-standard-vertical.txt` | `crt-hyllian-standard-mask.txt` |
| CRT-Hyllian（やわらか） | `crt-hyllian-soft-horizontal.txt` | `crt-hyllian-soft-vertical.txt` | `crt-hyllian-soft-mask.txt` |
| CRT-Lottes（くっきり） | `crt-lottes-sharp-horizontal.txt` | `crt-lottes-sharp-vertical.txt` | `crt-lottes-sharp-mask.txt` |
| CRT-Lottes（標準） | `crt-lottes-standard-horizontal.txt` | `crt-lottes-standard-vertical.txt` | `crt-lottes-standard-mask.txt` |
| CRT-Lottes（やわらか） | `crt-lottes-soft-horizontal.txt` | `crt-lottes-soft-vertical.txt` | `crt-lottes-soft-mask.txt` |
| CRT-Royale（くっきり） | `crt-royale-sharp-horizontal.txt` | `crt-royale-sharp-vertical.txt` | `crt-royale-sharp-mask.txt` |
| CRT-Royale（標準） | `crt-royale-standard-horizontal.txt` | `crt-royale-standard-vertical.txt` | `crt-royale-standard-mask.txt` |
| CRT-Royale（やわらか） | `crt-royale-soft-horizontal.txt` | `crt-royale-soft-vertical.txt` | `crt-royale-soft-mask.txt` |
| CRT-Guest-Advanced（くっきり） | `crt-guest-advanced-sharp-horizontal.txt` | `crt-guest-advanced-sharp-vertical.txt` | `crt-guest-advanced-sharp-mask.txt` |
| CRT-Guest-Advanced（標準） | `crt-guest-advanced-standard-horizontal.txt` | `crt-guest-advanced-standard-vertical.txt` | `crt-guest-advanced-standard-mask.txt` |
| CRT-Guest-Advanced（やわらか） | `crt-guest-advanced-soft-horizontal.txt` | `crt-guest-advanced-soft-vertical.txt` | `crt-guest-advanced-soft-mask.txt` |
| CRT-Consumer（くっきり） | `crt-consumer-sharp-horizontal.txt` | `crt-consumer-sharp-vertical.txt` | なし |
| CRT-Consumer（標準） | `crt-consumer-standard-horizontal.txt` | `crt-consumer-standard-vertical.txt` | なし |
| CRT-Consumer（やわらか） | `crt-consumer-soft-horizontal.txt` | `crt-consumer-soft-vertical.txt` | なし |
| CRT-Guest-Advanced NTSC（くっきり） | `crt-guest-advanced-ntsc-sharp-horizontal.txt` | `crt-guest-advanced-ntsc-sharp-vertical.txt` | `crt-guest-advanced-ntsc-sharp-mask.txt` |
| CRT-Guest-Advanced NTSC（標準） | `crt-guest-advanced-ntsc-standard-horizontal.txt` | `crt-guest-advanced-ntsc-standard-vertical.txt` | `crt-guest-advanced-ntsc-standard-mask.txt` |
| CRT-Guest-Advanced NTSC（やわらか） | `crt-guest-advanced-ntsc-soft-horizontal.txt` | `crt-guest-advanced-ntsc-soft-vertical.txt` | `crt-guest-advanced-ntsc-soft-mask.txt` |
| NewPixie（くっきり） | `newpixie-crt-sharp-horizontal.txt` | `newpixie-crt-sharp-vertical.txt` | なし |
| NewPixie（標準） | `newpixie-crt-standard-horizontal.txt` | `newpixie-crt-standard-vertical.txt` | なし |
| NewPixie（やわらか） | `newpixie-crt-soft-horizontal.txt` | `newpixie-crt-soft-vertical.txt` | なし |

## このフィルターでは再現できないもの

- **ハレーション、ブルーム、グロー。** 絵の明るいところから光が広がることはありません。プリセットにこれらがある場合は、走査線のすきまが少し明るくなるだけです。
- **明るさで太くなるビーム。** シェーダーでは、明るい線は暗い線より太くなります。ここでは、どの線も同じ太さです。
- **コンポジットの色。** フィルターは赤・緑・青を同じように扱うので、色がとなりににじんだり、輪郭に色のふちが付いたりはしません。
- **コンバージェンスのずれ。** 同じ理由で、ひとつの色だけをほかの色からずらすことはできません。
- **残像（ゴースト）。** フィルターが届くのはすぐ近くの画素までで、ゴーストの位置には届きません。
- **明るさ。** 走査線とマスクは絵を暗くします。シェーダーはそれを補いますが、これらのファイルで補えるのはその一部です。
- **テレビの色（TV colour）。** 移植版は、シェーダーの前に絵をテレビの色にできます（**F1 → 画面 → テレビの色**）。この処理は移植版の一部で、これらのファイルには入っていません。

設定ごとに足りないもの:

| 設定 | 足りないもの |
|---|---|
| CRT-Geom | 明るさで太くなるビーム |
| CRT-Easymode | 明るさで太くなるビーム。明るさの補正の一部。ビームの太さはプリセットの設定にないので、こちらで決めた値です |
| CRT-Hyllian | 明るさで太くなるビーム。グリルの強さとビームの太さはプリセットの設定にないので、こちらで決めた値です |
| CRT-Lottes | 標準とやわらかのブルーム。明るさの補正の一部 |
| CRT-Royale | 標準とやわらかのハレーション、拡散、ブルーム。明るさで太くなるビーム。スロットマスクの強さはこちらで決めた値です |
| CRT-Guest-Advanced | 標準とやわらかのハレーション、ブルーム、グロー（この見た目の大きな部分です）。明るさで太くなるビーム。ビームの太さとマスクの模様はこちらで決めたものです |
| CRT-Consumer | 標準とやわらかのコンバージェンスのずれ。グロー。ビームの太さはこちらで決めた値です。プリセットの設定にマスクがないので、マスクはありません |
| CRT-Guest-Advanced NTSC | この見た目の中心である色のにじみと色のふち（あるのはケーブルによるぼけだけです）。標準とやわらかのハレーション、ブルーム、グロー。明るさで太くなるビーム |
| NewPixie | 残像。シェーダーと同じ広さのぼけ。プリセットの設定にマスクがないので、マスクはありません。やわらかでは走査線がつながって見えなくなります |

設定は Xenogears に合わせて作ったものです。ほかのゲームで使っても、設定は同じです。
