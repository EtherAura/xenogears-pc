English | [日本語](packs-ja.md)

# Packs

Packs replace the game's pictures on screen. The game's data is not touched,
and the port ships no artwork: you install packs yourself. They are drawn
above 1x (F1 > Display > Quality > Resolution).

F1 > Packs > Pack folders: one folder for each library, with Browse, Use,
Reload, and an Off/On switch that remembers your chosen folder when turned
off. Each row's status says whether the pack is active or why it does not show
yet (such as Resolution still at 1x, or no kind of picture using it yet), and
when a pack is found but unused, **Use it for all pictures** assigns it to
every kind of picture it covers. F1 > Packs > Memory holds Sprite preload and
Pack GPU memory.

## Choosing what uses a pack

Each kind of picture has its own choice: 3D textures, Sprites, HUD, Battle
HUD, Text, Battle icons, Dialogue portraits, Menu portraits, Battle portraits.
All start at Original. F1 > Display > Textures and art.

3D textures: Original and Cel 8x (the field texture library).

Under Sprites, choose Original, Linear, Edge, Texture pack or Cel 8x (the
field sprite library). The Enhanced engine draws each pose from the library
as one whole figure. Cels and poses use the game's live palette unless the
sprite pack supplies its own, with up to 256 colours including transparency.

Battle HUD: Original, Edge, Upscaled 4x (the game's own art, enlarged) and
Cel 4x (the HUD library).

Text: Original, Upscaled 4x and Enhanced text (the glyph library).

Portrait sets are chosen per kind (dialogue, menu, battle). The gallery
compares a set with the original. Extras > Media > Visual library > Gallery >
Pictures.

F12 hides every replacement in place, to compare with the original art.

## Installing a pack

| Library | Default folder beside the executable | F1 > Packs > Pack folders |
|---|---|---|
| Texture pack | `texture-packs` | Texture pack |
| Beetle PSX HW pack | none | Beetle PSX pack |
| HUD artwork | `ui-packs` | HUD packs |
| Portrait sets | `portrait-packs` | Portrait packs |
| Field sprites | `sprite-packs` | Sprite packs |
| Glyphs | `glyph-packs` | Glyph packs |

A pack folder holds a version folder: `SLUS-00664` (US) or `SLPS-01160`
(Japanese). Texture, sprite, portrait and glyph pictures are named by the
texture they replace, so when a pack has only one of the two, the other disc
uses it too: the releases share every field, sprite and portrait, and a
picture only one release has stays original. HUD artwork and movie frames are
read only from their own disc's folder. Put the pack in the default folder, or
choose it in F1 > Packs > Pack folders, then set the kinds of picture that
should use it in F1 > Display > Textures and art (or choose **Use it for all
pictures**).

## Making a texture pack

F1 > Packs > For pack makers > Discovery: choose an empty folder and play.
The same category also has Uncompressed discovery PNGs, Compare replacements,
and each library's loaded pack details and reload button. Each texture the
game draws is written there once:

- `<texel-key>-<palette-key>.png`: an RGBA picture for one palette;
- `<texel-key>.indices.png`: a greyscale index map (R = G = B = the palette
  index), which follows the game's live palette.

Copy the ones you edit into your pack's version folder. A replacement is the
original size times a whole number from 1 to 8, at most 2048 pixels a side.
Alpha below 64 is clear, 64 to 191 sets the PS1's semi-transparency flag,
192 and up is opaque. `pack.ini` can give `name=` and `author=`. Movie frames
go in `movies/d<disc>s<stream>/<frame>.png`, or an AV1 `d<disc>s<stream>.webm`.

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
F1 > Packs > Pack folders > Beetle PSX pack. If no picture uses a pack yet,
every kind of picture that shows the original uses this one from then on.
Otherwise your choices stay: the pack is drawn wherever F1 > Display > Textures
and art is set to Texture pack (portraits: their Texture pack choice), the row
lists the kinds it is not used for, and **Use it for all pictures** gives it to
those too. Where both packs have a picture, ours is drawn first; Beetle pack
first swaps them. Text pictures from Beetle packs (menu names, dialogue) don't
match the port's and are not drawn.

The pack's pictures appear shortly after you load a save state or choose the
pack during play. If they stay original, look at the row's status: Resolution
must be above 1x, and the kind of picture must use the pack. Choosing the pack
while Resolution is 1x raises it to 4x (2x on phones, less where the graphics
card has no room for it). A note says so, and you can set it back in F1 >
Display > Quality.

At 1x a pack's pictures have as few pixels as the original ones and look like
them. Resolution on Auto therefore stays at 2x or more while a pack is in use.
It goes to 1x only when the graphics card can't keep the game at full speed at
2x, for example in battles at a high battle speed, and comes back when the card
has room again. To see the pack anyway, set Resolution to 2x or more yourself.

If you chose the pack in an older version of the port and some pictures are
still on Original, the first start after the update gives them the pack and
says so. This happens once: a kind you set back to Original stays there.

An Enhanced preset leaves the pictures a pack draws as they are. Faithful sets
every kind of picture back to Original; choose **Use it for all pictures**
again afterwards.

## Portrait sets

```
portrait-packs/
  my-set/
    portrait.ini          name=My set
    SLUS-00664/<texel-key>-<palette-key>.png
```

Square RGBA PNGs, 1 to 8 times the original 64x64. Alpha 0 is clear, 128 the
semi-transparency flag, 255 opaque.
