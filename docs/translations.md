English | [日本語](translations-ja.md)

# Translations and mods

Use your own PlayStation discs. The Linux, Steam Deck and Windows downloads
start **US discs only**. Android and FreeBSD can also start
[Japanese discs](#with-japanese-discs). You can keep the original game’s
rules and read a translation from separate images, or
[play a patched disc directly](#playing-a-patched-disc-directly).
See also [Perfect Works Build](#perfect-works-build).

## Choose a translation

1. Apply the patch to **copies** of the discs it calls for. Most patches
   below need US discs. The Chinese patch needs Japanese discs.
2. On desktop, put the copies beside your originals. In **Discs and
   languages**, keep an original as **Starting disc**. Setup searches
   three levels down. Under **Language → Game text language**, choose the translation
   it found or **Another translation...** to enter paths. **Advanced**
   setup also offers **Movie language** and subtitles. In the US game,
   add your Japanese discs to see **Battle voices**.
3. To change languages during play, open **F1 → Language & text → Language**.
   **Game text language** lists the disc language, the other release if
   found, saved images and installed text packs. **Interface language**
   changes F1 and Extras.

On Android, the disc picker looks one folder down. Put both releases in
the selected folder to use the other language or Japanese audio.
With both Disc 1 images present the app normally starts the US game.

To register a translation later, switch to **Advanced** under **F1 → System
→ This menu → Settings mode**. Open **F1 → Language & text → Translation
sources → Text images**, enter the paths and a name, then choose
**Remember these images**. You can save several pairs, or just one disc.
Choose the saved name under **Game text language**.

Changes are saved immediately. Open a new dialogue, reopen the game menu
or enter another battle to see them. **Individual text settings** lets
you mix sources. **Battle pictures with text** and **Menu pictures with
text** control labels drawn as pictures. A mixture shows as **Custom**.

For **Atelier Français 1.1**, enter the original CUEs or BINs from the
patcher’s `Patched` or `Undub_patched` folder. The port reads the French
text, font and battle wheel directly from them. [See the result](img/translations/field14-fr.png) · [Atelier’s patch and instructions](https://ateliertraduction.forumgaming.fr/t51-mise-a-jour-de-xenogears-en-v1-1)

For **Helsionium's German**, apply the xdelta to copies of both US discs.
Disc 1 is version 1.03-final-cd1fix. Disc 2 is version 1.03-final. Enter
those images under **Text images**, name the pair, and choose that name under
**Game text language**. The port reads the German text and font from them, and plays the
patch’s subtitled movies in the US game. [Helsionium's patch and instructions](https://xenogears.helsionium.eu/deutsch/)

For **737's Chinese** (J2C 1.21, Simplified Chinese), apply its two PPF
patches to copies of your **Japanese** discs: `SLPS_011.60` to Disc 1
(SLPS-01160) and `SLPS_011.61` to Disc 2 (SLPS-01161). Start the game from
your US or Japanese discs as usual. Enter the patched Japanese images under
**Text images**, name the pair, and choose that name under **Game text language**. The
port reads the Chinese text and the patch's own font from them. The patch's
start menu, encounter switch, overhead camera and fast-forward button are
code, which the port does not run. [The patch and its description](https://www.romhack.ing/database/content/entry/PtNv5JQBNs8FWu0CuHnL/xenogears-chinese-translation)

**RGR Studio's Russian**, in Megera's edition, has no patch to apply. It
comes as a pair of discs made from the US release. The Russian translation
database RGdb catalogues it as RUS-01632, edition B, with the CRC-32
checksums `B7BBB193` (Disc 1) and `75885C20` (Disc 2) of the tested images.
Start the game from your US or Japanese discs as usual. Enter copies of the
two images under **Text images**, name the pair, and choose that name under
**Game text language**. The port reads the Russian text and the edition's Cyrillic
font from them. Megera’s discs can also start the US game.
See [Playing a patched disc directly](#playing-a-patched-disc-directly).
[RGdb's entry for the translation](https://rgdb.info/base/rus-01632)

For Japanese text in the US game, supply your Japanese discs and choose
**Japanese** under **Game text language**. Changing the text selects the
source’s subtitle track, or turns separate subtitles off if it has none.
A text pack can supply its own captions. See [Translated movies](#translated-movies).
Set **Battle voices** and **Cutscene audio** separately under
**F1 → Audio → Japanese audio**. Restart after changing battle voices
during play. [Audio settings](gameplay.md#controls-and-audio)

### Accented letters in game text

The port reads the font from the selected text image along with its text.
Helsionium's font supplies German letters such as **ä**, **ö**, **ü** and
**ß**. The status screenshot below shows **Kämpferkappe** and
**Ausrüstung**. 737's Chinese patch keeps its font in another place on the
disc and packs its glyphs more tightly. The port reads that font and
unpacks it. RGR Studio's font puts Cyrillic letters in the places of the
English ones, and the edition's code prints the lower-case letters narrower
than the capitals. The port prints them the same way. Text packs can supply
their own glyphs too. If the game
cannot draw a translated line with the available glyphs, it shows the
original disc's line.

### With Japanese discs

On Android or FreeBSD 15 amd64, you can start the Japanese game and
use a translation made for US discs. On FreeBSD, run `xenogears-pc` for US
discs or `xenogears-pc --jp` for Japanese discs. Only the FreeBSD launcher
uses `--jp`. On other computers, [build the Japanese version](building.md)
with `-DXG_VERSION=JP` in a separate build folder. Register the patched US
discs under **Text images** and choose them under **Game text language**.
The game compares the scripts scene by scene and keeps the Japanese
dialogue where they differ.

Helsionium's German, Romhack Hispano's Spanish and RGR Studio's Russian were
tested this way.

- Dialogue, narration, equipment names, the menu commands and the battle
  wheel showed the translation, as they do with US discs.
- In these tests seven places kept their Japanese dialogue because the
  scripts differed. These were the upper floor of Citan’s house, Nisan’s assembly hall and town
  gate, Aveh Castle's waterway gate, the arena registration in Nortune,
  Shakhan's chamber in the first Gate Generator and Etrenank's waste
  shredder. One world map line absent from the US release also stayed Japanese.
- By default the game shows the names in your save for party members and
  Gears. Changing the text language leaves those names alone. You can
  [change how party names appear](#names) on an existing save.
- One boss battle numbers its messages differently in the Japanese release.
  Its messages stayed in Japanese in these tests.
- Status labels that a translation left in English show in Japanese.
- US translations can supply the words here, but their movies need the US game.

737's Chinese, made from the Japanese release, showed its dialogue,
narration, battle command and status labels with Japanese discs too. These
tests used the Original engine on Linux x86-64.

## Two languages at once

Open **F1 → Language & text → Language** and choose **Second language**
under **Game text language**. It starts off. Choose your game disc’s
language, the other release’s disc image, a text pack or a patched pair saved under **Text
images**. The game and the second language share one pair of text images,
so you can choose them here only when the game is using none.

While someone speaks in a room or in battle, or a place name appears on
the world map, hold R2, T on the keyboard or the A/ア button on the touch
pad. The same line or place name appears in the same window in your second
language. The game pauses. Long lines turn their pages automatically.
Use Left and Right to turn them by hand.
Let go to return to the game's language. If the line is missing or the
room differs between releases, the original stays on screen. This feature
is unavailable in online matches.

To **swap the two languages**, hold Select and press Triangle, or press
Ctrl+T. You can do this between lines too. A note shows the new language.
The game saves both choices in F1. Press again to swap back. When a matching
line is available, the open dialogue changes in place. Reopen the game
menu or start a new battle to
see the new labels. On **Custom**, only the kinds of text that share the
dialogue's source change. Swapping is unavailable during online play.

**Dialogue backlog** opens in your configured language, even for lines
you read after swapping. Press Triangle to switch languages in the log
without changing the current scene. Lines without a translation keep
their original text.

To change the controls in `settings.ini`, use `text_second_key` and
`text_second_button` for one line, or `text_swap_key` and `text_swap_button`
to swap the languages. For a key, use a name like `T` or `Ctrl+T`. For a
button, use `l1`, `r1`, `l2`, `r2` or `select`, or join them with `+`.
The swap also accepts `triangle` and defaults to `select+triangle`.
Set any of these controls to `none` to disable it. Choose a shortcut you
don't already use for another action.

## Playing a patched disc directly

You can also start the game from the patched discs themselves: choose them
in disc setup as you would the original pair. The port then reads the game's
data from them, so the translation's text, names and pictures come with it.
Some patches also change the game's program code, a font routine for example.
The port runs its own code, so at the start it says which of those changes do
not apply, and **F1 → System → Discs and BIOS → Current disc** says it too. Where a patch's
code matters for its text, choosing it under **Game text language** while starting from
the original discs usually looks better.

Two translations print their text with code of their own, and the port prints
it the same way when their discs start the game. Atelier's French prints
proportionally, as it does when chosen under **Game text language**. The patch's own
pictures at the start do not show. RGR Studio's Russian, in Megera's edition,
prints its lower case narrower and keeps its taller dialogue windows.

Starting from a recognized translation sets the language options.
**Game text language** then shows the translation’s name. The movies
get the port's own subtitles in the translation's language, translated from
the Japanese script, except where the translation put subtitles into the
picture. This happens the first time those discs are used, so a choice you
make afterwards stays. Returning to unpatched discs restores your earlier choices.

During an online session, conversations come from each player's own disc
to keep questions and answers in step.
You can use a disc with a translation patched in. If the two discs have
different dialogue timing, use the same image on both sides. A mod that
changes the game itself, such as Perfect Works, requires the same image.
After the match your chosen text and both language shortcuts work again.

## Perfect Works Build

A disc patched with Perfect Works Build 0.11.4 or 0.12.1, made from your own
copy with the team's patcher, plays with Perfect Works' features: its battle
rules, its Basic arena, its menus, its encounter options, fast text, Japanese
controls and its movie subtitles, written in the port's own code. **F1 →
Gameplay → Fixes → Perfect Works** turns them off. In **Advanced** mode,
**Perfect Works fixes** follows the mod’s documentation where its code
differs. The port recognizes `all_*` presets for both versions.
Perfect Works is the [Perfect Works Build team's](https://github.com/PWBuild-Team/Perfect_Works_Build)
work. This port is not affiliated with it and includes none of its text or
code.

A Perfect Works disc with its Japanese controls (Circle confirms) starts with
them. **F1 → Controls → Controller → Control scheme** switches to the US buttons, and the
button pictures in text, menus and battles follow the buttons in use.
**Original word pictures**, under Perfect Works, draws the words the menus and
battles show as pictures as the original release has them, such as Skills
where Perfect Works has Deathblows. It reads them from your unpatched US disc in
the Perfect Works discs' folder, the folder above it or a folder beside theirs.

<a id="names"></a>
## Names

Open **F1 → Language & text → Names**. Under **Party members**, choose a
spelling for any of the nine playable characters. For example, if you started
on a US disc and switched the text to Japanese, choose **Japanese (フェイ)** for
Fei to see his name in Japanese. You can keep playing from the same save. The
setting changes the displayed name and leaves the save intact.

The US and Japanese releases and retranslated discs also let you change
names in the script, including people, places and groups. Use **Names preset**
for all names or change them individually. The game reads the available
spellings from your discs.

- **Disc** keeps the names in your save for party members and the disc's
  spelling for other names. Choose it to undo a change.
- **English** uses the original US discs in the disc folder when playing
  the Japanese release or a retranslated disc.
- **Japanese** uses your Japanese discs when playing the US release or a
  retranslated disc. Put them beside your game discs or select them under
  **Audio → Japanese audio**.
- **Custom** opens the name entry screen. Pick letters with a controller
  (confirm writes one, cancel takes one back, Start finishes) or type them
  on a keyboard (Enter finishes, Esc cancels). Party names can fit up to
  nine narrow or six wide characters, or a mix of both. If the game's font
  lacks a letter, the original name stays.

## Translated movies

Some patches put subtitles directly into the picture. When you choose
their images under **Game text language**, the movie can come from the
patched image. **The region and disc number must match the running
disc.** A US patch’s movies won’t play over a Japanese game.

| Patch | Movies with translated text |
|---|---|
| Italian · SadNES cITy video patches | 11 movies. The video patches are separate downloads, one per disc, with the English voices or with the Japanese voices ("audio giapponese"). Apply the video patch to the same copies as the text patch, the video patch first. [Patches and instructions](https://www.sadnescity.it/traduzioni/xeno/xeno.php) |
| Spanish · Romhack Hispano v1, "con videos" | The same 11 movies. The "sin videos" edition leaves them in English. [Patches and instructions](https://xenogears.romhackhispano.org/traduccion.html) |
| German · Helsionium 1.03-final | 11 movies, the opening's text included. [Patch and instructions](https://xenogears.helsionium.eu/deutsch/) |
| French · Atelier Traduction 1.1 | The opening's text. [Patch and instructions](https://ateliertraduction.forumgaming.fr/t51-mise-a-jour-de-xenogears-en-v1-1) |
| Chinese · 737 J2C 1.21 | None: the movies are the discs' own. |
| Russian · RGR Studio, Megera's edition | None: the movies are the discs' own. [RGdb's entry](https://rgdb.info/base/rus-01632) |

**F1 → Language & text → Subtitles** lists every saved
translation whose movies have subtitles, marked **(in the picture)**. Choose
one to watch its movies with another game text language, or **Off** for the
original movies. A separate subtitle track plays over the original movies,
so the two never show at once.

With **Cutscene audio** set to **Japanese**, subtitles made for the English voices
can come a little early or late. SadNES cITy's video patches with the
Japanese voices are timed for them. The pictures show the same moment with
the Japanese voices both ways: SadNES cITy's subtitle in the picture, and the
port's own Italian caption track over the original movie, in the game's
font. **Subtitles → Japanese translation** is the port's own track for the
Japanese voices. **Caption language** lets you pick a language or follow
the interface. If its language has no track, you get English.

| SadNES cITy, Japanese voices: subtitle in the picture | Original movie, Japanese voices: the port's Italian caption |
|---|---|
| ![Grahf in Disc 1's second movie with SadNES cITy's subtitle “Non te lo lascerò mai avere...” in the picture](img/translations/movie-it-burned.png) | ![The same frame of the original movie with the port's Italian caption “Lui non te lo consegnerò.” in the game's font](img/translations/movie-it-captions.png) |

With subtitles on, **Sound captions** offers **Voices** or **All sounds**.
Turn on **Song lyrics** for the words of songs. For Chinese captions with
737’s patch, choose **Japanese translation** and set **Caption language**
to Chinese.

In **Advanced** setup, **Movie language** offers the voices of your
release with or without subtitles. In the US game, add your original
Japanese discs for Japanese voices. If only one is found, the other disc
keeps its US audio.

## Which translations work?

These examples come from specific scenes tested on the **Original engine
on Linux x86-64**.

| Translation | Observed result |
|---|---|
| Italian · SadNES cITy 1.2.1 | Both discs showed Italian dialogue and equipment text. The battle showed **Attacco** and **Tempo**. Some status labels stayed in English. The patch's program also carries Perfect Works Build's battle fixes and Japanese controls; started from the patched discs, the port plays those as its own code (**F1 → Gameplay → Fixes → Perfect Works** turns them off). [Patch and instructions](https://www.sadnescity.it/traduzioni/xeno/xeno.php) |
| Spanish · Romhack Hispano v1 | The text-and-graphics edition showed Spanish dialogue, menu labels and equipment names on both discs. The battle command read **Atacar**. Some status labels stayed in English. The edition without translated movies ("sin videos") showed the same text. [Patch and instructions](https://xenogears.romhackhispano.org/traduccion.html) |
| German · Helsionium 1.03-final | Disc 1 (1.03-final-cd1fix) showed German dialogue, equipment names and the battle labels **Angriff** and **Zeit**. Disc 2 (1.03-final) showed German narration. Both discs were used directly as text images. [Patch and instructions](https://xenogears.helsionium.eu/deutsch/) |
| Chinese · 737 J2C 1.21 | Patched Japanese images as text images in the US build. Both discs showed Chinese dialogue and narration. The battle command read **攻击**, and the status screen showed Chinese stat labels and equipment names. The battle gauges and the status menu's commands kept their US labels, as they also do with the Japanese discs' text. [Patch and description](https://www.romhack.ing/database/content/entry/PtNv5JQBNs8FWu0CuHnL/xenogears-chinese-translation) |
| Russian · RGR Studio, Megera's edition | The edition's own discs, made from the US release, as text images in the US build. Both discs showed Russian dialogue and narration, and the status screen showed Russian labels such as **Оружие** and **Аксессуары**. The equipment names and the battle wheel stayed in English, as the discs leave them. The edition keeps the game's menu code, which leaves room for four letters before the Gear's name, so **Робот** runs into **Weltall**. [RGdb's entry](https://rgdb.info/base/rus-01632) |
| English · Perfect Works Build 0.11.4 | Use your own images patched with the **`story_mode_script`** preset for the tested text option. Revised English narration appeared on Disc 2. The `all_*` presets also started from the patched discs. The `bug_fixes` and `story_mode` images passed verification, but their dialogue was untested. Selecting a text image leaves gameplay rules under the control of the PC engine. [Perfect Works release](https://github.com/PWBuild-Team/Perfect_Works_Build/releases/tag/0.11.4) |
| French · Atelier Traduction 1.1 | The personal pack showed French dialogue and equipment text on both discs. The Disc 1 battle wheel showed **Attaque** and the gauge **Temps**. [French setup](#choose-a-translation) |
| Japanese voices · Atelier Traduction's Undub 1.01 | Applied to the US discs and to Atelier's French ones, the patched discs start the game. The movies play with the Japanese voices. The patch's own code does not run. [Undub patch](https://romhackplaza.org/romhacks/xenogears-undub-patch-playstation/) |
| Brazilian Portuguese · TransXeno | Compatibility with the team's translation is **unverified**. In a separate two-line Portuguese test pack, accented dialogue appeared when the pack supplied the missing glyphs. With the stock US font, both lines fell back to English. [TransXeno's translation screenshots](https://transxeno.blogspot.com/2010/06/novas-imagens-da-traducao.html) |

Direct starts were also checked with `.cue`/`.bin` and 2048-byte `.iso`
images, at Disc 1’s first dialogue and Disc 2’s opening narration. These
checks used the Japanese build for Chinese and the US build for French,
the two undubs, German, Spanish, Italian, Russian and Perfect Works.

## Screenshot comparisons

The PC screenshots show the same scenes across languages. The comparison screenshot shows the same command wheel from Atelier’s patched disc. The Disc 2 narration contains a story spoiler.

### Disc 1 dialogue

Fei says “Whew! That about does it...” in US retail, “Fiou ! Ça devrait suffire...” with the Atelier pack, “呼～！就先画到这里……” in 737's Chinese and “Фью! Вот и все...” in RGR Studio's Russian.

| US retail | Atelier Français 1.1 pack | 737 Chinese |
|---|---|---|
| ![US retail, Fei’s dialogue](img/translations/field14-us.png) | ![Fei says “Fiou ! Ça devrait suffire...” in French](img/translations/field14-fr-pack.png) | ![Fei says “呼～！就先画到这里……” in Chinese](img/translations/field14-zh.png) |

| SadNES cITy Italian | Romhack Hispano Spanish | Helsionium German |
|---|---|---|
| ![SadNES cITy Italian, Fei’s dialogue](img/translations/field14-it.png) | ![Romhack Hispano Spanish, Fei’s dialogue](img/translations/field14-es.png) | ![Fei’s German dialogue reading “Hui! Das sollte reichen...”](img/translations/field14-de.png) |

| RGR Studio Russian (Megera) |
|---|
| ![Fei says “Фью! Вот и все...” in Russian](img/translations/field14-ru.png) |

### Battle and status

On the Disc 1 battle wheel, the French command **Attaque** and the **Temps** gauge match Atelier’s patched Disc 1 running in Beetle PSX. The Italian command reads **Attacco**, the Spanish command reads **Atacar** and the Chinese command reads **攻击**.

| Atelier pack on PC v2026.11.17 | Atelier patched Disc 1 |
|---|---|
| ![PC battle wheel showing Attaque with Temps and PA above it](img/translations/battle-fr-wheel.png) | ![Atelier’s battle wheel showing Attaque, Temps and PA](img/translations/battle-fr-ps1.png) |

| Italian battle commands | Spanish battle commands | German battle commands |
|---|---|---|
| ![Italian battle commands, battle](img/translations/battle-it.png) | ![Spanish battle commands, battle](img/translations/battle-es.png) | ![German battle wheel with Angriff and a Zeit gauge](img/translations/battle-de.png) |

| Italian status screen | Spanish status screen |
|---|---|
| ![Italian status screen](img/translations/status-it.png) | ![Spanish status screen](img/translations/status-es.png) |

| French status screen | German status screen |
|---|---|
| ![French status screen with Force, Défense and Tenue de Kung Fu](img/translations/status-fr-pack.png) | ![German status screen showing Level, Erfahr. and Nächster Level above equipment names including Kämpferkappe](img/translations/status-de.png) |

| Chinese battle commands | Chinese status screen |
|---|---|
| ![Chinese battle wheel with 攻击](img/translations/battle-zh.png) | ![Chinese status screen with the stat labels 攻击力 and 防御力 and the equipment names 武斗装 and 武斗帽子](img/translations/status-zh.png) |

| Russian status screen |
|---|
| ![Russian status screen with the labels Оружие, Аксессуары and Робот beside English equipment names](img/translations/status-ru.png) |

### Disc 2 narration

The same moment in the narration shows a wording change with the Perfect Works `story_mode_script` preset and translated lines in French, Italian, Spanish, German, Chinese and Russian.

| US retail | Atelier Français 1.1 pack | Perfect Works English |
|---|---|---|
| ![US retail, Disc 2 narration](img/translations/field618-us.png) | ![French Disc 2 narration beginning “J’étais impuissant...”](img/translations/field618-fr-pack.png) | ![Perfect Works English, Disc 2 narration](img/translations/field618-pw-story.png) |

| SadNES cITy Italian | Romhack Hispano Spanish | Helsionium German |
|---|---|---|
| ![SadNES cITy Italian, Disc 2 narration](img/translations/field618-it.png) | ![Romhack Hispano Spanish, Disc 2 narration](img/translations/field618-es.png) | ![German Disc 2 narration beginning “Ich war machtlos...”](img/translations/field618-de.png) |

| 737 Chinese | RGR Studio Russian (Megera) |
|---|---|
| ![Chinese Disc 2 narration beginning “我无能为力……”](img/translations/field618-zh.png) | ![Russian Disc 2 narration beginning “Я был бессилен...”](img/translations/field618-ru.png) |

### Brazilian Portuguese font check

Both runs use the same two-line diagnostic pack. The stock US font falls back to English. Supplying the accented glyphs makes the Portuguese line visible. TransXeno itself was untested.

| Stock US font | Pack with accented glyphs |
|---|---|
| ![Stock US font, Fei’s dialogue](img/translations/field14-pt-demo.png) | ![Pack with accented glyphs, Fei’s dialogue](img/translations/field14-pt-font.png) |

## Troubleshooting

If a line stays in the original language, check the status under its game text row.
The port keeps the running disc's text when it cannot read the source or
when the replacement does not fit the scene's script. On Linux, you can
check both patched images with this command.

```sh
xenogears --verify-discs "/path/to/patched-disc-1.cue" "/path/to/patched-disc-2.cue"
```

A successful check confirms the images' identities and file tables. To
confirm the translation, open a scene with a known wording change.

The US download rejects Japanese discs here, including 737’s Chinese
images. You can still select them under **Text images** in the US game.
A Japanese build can start the patched Japanese discs directly.
