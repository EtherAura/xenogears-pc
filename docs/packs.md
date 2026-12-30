English | [日本語](packs-ja.md)

# Packs

Packs change the pictures on screen and leave your discs untouched. Install
your own packs and use **F1 > Display > Quality > Resolution** above 1x to
see the extra detail.

In **F1 > Packs > Pack folders**, choose **Browse...** and **Use** for the
library you want. Off remembers the folder. Each row shows what’s in use
or why it isn’t showing. **Use it for all pictures**, when available,
assigns the pack to every kind of picture it supports. If you have several
portrait sets, choose one yourself.

For **F1 > Packs > Memory** and **For pack makers**, select **Advanced**
under **F1 > System > This menu > Settings mode**. Memory has **Sprite
preload** and **Pack GPU memory**. Restart after changing the memory limit.

## Choosing what uses a pack

Open **F1 > Display > Textures and art**. Each row starts at Original and
offers Linear, Edge and Texture pack. Choices marked **(no pack)** need
a matching library.

- **3D textures** and **Sprites** also offer Cel 8x for field textures
  and sprites respectively. Enhanced can draw a pose as one whole figure.
  Sprite packs can replace the game’s palette with up to 256 colours
  including transparency.
- **HUD**, **Battle HUD**, **Battle icons** and **Text** can enlarge the
  original art with Upscaled 2x or Upscaled 4x. The first three also offer
  Cel 2x, Cel 4x and Cel 8x. Text has Enhanced text for a glyph pack.
- **Dialogue portraits**, **Menu portraits** and **Battle portraits** can
  each use a different set. Compare them in **Extras > Media > Visual
  library > Gallery > Pictures**.

Press F12 to compare with the original art. Press it again to return.

## Installing a pack

| Library | Default folder beside the executable | F1 > Packs > Pack folders |
|---|---|---|
| Texture pack | `texture-packs` | Texture pack |
| Beetle PSX HW pack | none | Beetle PSX pack |
| HUD artwork | `ui-packs` | HUD packs |
| Portrait sets | `portrait-packs` | Portrait packs |
| Field sprites | `sprite-packs` | Sprite packs |
| Glyphs | `glyph-packs` | Glyph packs |

On Android, use **Copy in a pack** in Pack folders for texture, HUD,
portrait, sprite or glyph packs. Reload the pack or restart the game.

Texture, sprite and glyph packs contain a folder for each release they
cover, `SLUS-00664` (US) or `SLPS-01160` (Japanese). Each portrait set
uses the same layout. If your release’s folder is missing, the game tries
the other folder. Pictures without a match stay original. HUD packs put
the release folder inside `cel-2x`, `cel-4x` or `cel-8x`. HUD art and movies
need the folder for your release.

## Making a texture pack

In **Advanced** mode, open **F1 > Packs > For pack makers > Discovery**.
Choose an empty folder, select **Start** and play. The game records up to
65,536 different textures per run. The same group has
Uncompressed discovery PNGs and Compare replacements.

- `<texel-key>-<palette-key>.png`: an RGBA picture for one palette;
- `<texel-key>.indices.png`: a greyscale index map (R = G = B = the palette
  index), which follows the game's live palette.

Copy the ones you edit into your pack's version folder. A replacement is the
original size times a whole number from 1 to 8, at most 2048 pixels a side.
Alpha below 64 is clear, 64 to 191 sets the PS1's semi-transparency flag,
192 and up is opaque. `pack.ini` can give `name=` and `author=`. Inside the release
folder, use two digits for the movie stream and five for the frame, as in
`movies/d1s03/00001.png`. An AV1 movie goes in `movies/d1s03.webm` or
`movies/d1s03.mkv`.

## Sprite pack palettes

Put `palettes.tsv` in the sprite pack folder. Start each line with the part
name from `parts.tsv` or `poses.tsv`, followed by 15 to 255 space-separated
`RRGGBB` values. Parts that share a cel or pose key must use the same
palette. To override it for one pose, put the colours on a single line
starting with `palette` in its `.pose` file.

Use an opaque greyscale `.indices.png`. Index 0 is transparent in the game
and 1 is the first colour you listed. The game skips a picture if any index
falls outside its palette.

## Beetle PSX HW packs

Packs made for Beetle PSX HW work as well. Choose the pack's
`<game>-texture-replacements` folder, or the folder you unpacked it into, in
F1 > Packs > Pack folders > Beetle PSX pack. If you choose it under
Texture pack by mistake, the game moves it to the right row.

If no picture uses Texture pack yet, choosing this folder assigns it to
pictures still using the original art, including Linear and Edge. Otherwise
your choices stay. Choose **Use it for all pictures** to include the rest.
The pack can replace menus, battle displays and portraits too. Its text
images don’t match the port’s lettering.

When two packs have the same picture, check **Our texture pack first** or
**Beetle pack first** in the Beetle PSX pack row. Assigning pictures to
the latter can put it first automatically.

Pictures may take a moment to appear after a state loads or you pick a pack
during play. If they stay original, check the row’s status. At 1x, choosing
a pack in this row or using **Use it for all pictures** tries to raise
Resolution to 4x (2x on Android), as far as graphics memory permits.
You can change it back under **F1 > Display > Quality**.

**Auto** aims for at least 2x while a pack is in use. Even if a field drops
to 1x, menus and battles can start at 2x. At normal speed a demanding
battle can drop back after about five seconds. Later fights may then start
at 1x. To keep the detail, choose 2x or higher yourself.

If you chose the pack in an older version of the port and some pictures are
still on Original, the first start after the update gives them the pack and
says so. This happens once: a kind you set back to Original stays there.

The four Enhanced difficulty presets keep pictures already using a pack.
Faithful sets them back to Original. Choose **Use it for all pictures**
again afterwards.

## Portrait sets

```
portrait-packs/
  my-set/
    portrait.ini          name=My set
    SLUS-00664/<texel-key>-<palette-key>.png
```

Use square RGBA PNGs at 1 to 8 times the original size. Dialogue portraits
are 64×64, menu portraits 48×48, and menu thumbnails and battle portraits
24×24. Alpha 0 is clear, 128 sets the semi-transparency flag and 255 is opaque.
