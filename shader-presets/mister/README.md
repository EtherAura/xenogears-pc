English | [日本語](README.ja.md)

# Filters and shadow masks for MiSTer FPGA

The nine CRT setups the Xenogears port recommends (F1 > Display > Shaders >
Recommended), as near as MiSTer FPGA's own video filters come to them. MiSTer
FPGA does not load slang presets, so each look is a horizontal filter, a
vertical filter and, for most, a shadow mask. Each setup comes in Sharp,
Standard and Soft.

These are approximations. They were calculated from the numbers in the presets
and were not checked on the hardware.

## Install

1. Copy the files in `Filters` into the `Filters` folder of your MiSTer, and
   the files in `Shadow_Masks` into its `Shadow_Masks` folder.
2. In the MiSTer's video settings, choose the horizontal filter, the vertical
   filter and the shadow mask of one look. Their names start the same.

The scanlines are in the vertical filter. They come out most even when the
picture is a whole number of times as high as the game's.

The files are plain text, so you can change a number to suit your display.

## A preset you saved yourself

This works only for a preset you made from one of the nine setups. Any other
saved preset has no MiSTer filter: it goes out as a slang preset file only.

The port exports a slang preset file, and a small tool in the port's source
makes the filters from it. You need Python 3 and a copy of the source.

1. In the port, choose your preset in F1 > Display > Shaders > Recommended and
   use Export slang preset. The port names the `.slangp` file it wrote.
2. In the folder with the source, run this with the path of your file and the
   name of a new folder:

   ```
   python tools/mister_filters.py --preset "My look.slangp" --folder my-filters
   ```

3. Copy the files from the `Filters` and `Shadow_Masks` folders in there to your
   MiSTer, as above. They have your preset's name. A preset made from
   CRT-Consumer or NewPixie has no shadow mask. If your MiSTer does not show
   the letters of the name, rename the files.

The exported file leaves out every setting that has the same number as in the
original preset. If the tool needs one of those, it names it and writes nothing.
Add it to the end of your `.slangp` file as a line like `DOTMASK = "0.5"`, with
the number the setting has in your preset, and run the tool again. For a setting
you did not change after choosing one of the nine setups, that look's file in
the `slang` folder beside this one has the line to copy.

The tool also stops, and says why, at a number these filters cannot follow, such
as another kind of mask.

## Which files make which look

From the crispest setup to the most blurred.

| Look | Horizontal filter | Vertical filter | Shadow mask |
|---|---|---|---|
| CRT-Geom (Sharp) | `crt-geom-sharp-horizontal.txt` | `crt-geom-sharp-vertical.txt` | `crt-geom-sharp-mask.txt` |
| CRT-Geom (Standard) | `crt-geom-standard-horizontal.txt` | `crt-geom-standard-vertical.txt` | `crt-geom-standard-mask.txt` |
| CRT-Geom (Soft) | `crt-geom-soft-horizontal.txt` | `crt-geom-soft-vertical.txt` | `crt-geom-soft-mask.txt` |
| CRT-Easymode (Sharp) | `crt-easymode-sharp-horizontal.txt` | `crt-easymode-sharp-vertical.txt` | `crt-easymode-sharp-mask.txt` |
| CRT-Easymode (Standard) | `crt-easymode-standard-horizontal.txt` | `crt-easymode-standard-vertical.txt` | `crt-easymode-standard-mask.txt` |
| CRT-Easymode (Soft) | `crt-easymode-soft-horizontal.txt` | `crt-easymode-soft-vertical.txt` | `crt-easymode-soft-mask.txt` |
| CRT-Hyllian (Sharp) | `crt-hyllian-sharp-horizontal.txt` | `crt-hyllian-sharp-vertical.txt` | `crt-hyllian-sharp-mask.txt` |
| CRT-Hyllian (Standard) | `crt-hyllian-standard-horizontal.txt` | `crt-hyllian-standard-vertical.txt` | `crt-hyllian-standard-mask.txt` |
| CRT-Hyllian (Soft) | `crt-hyllian-soft-horizontal.txt` | `crt-hyllian-soft-vertical.txt` | `crt-hyllian-soft-mask.txt` |
| CRT-Lottes (Sharp) | `crt-lottes-sharp-horizontal.txt` | `crt-lottes-sharp-vertical.txt` | `crt-lottes-sharp-mask.txt` |
| CRT-Lottes (Standard) | `crt-lottes-standard-horizontal.txt` | `crt-lottes-standard-vertical.txt` | `crt-lottes-standard-mask.txt` |
| CRT-Lottes (Soft) | `crt-lottes-soft-horizontal.txt` | `crt-lottes-soft-vertical.txt` | `crt-lottes-soft-mask.txt` |
| CRT-Royale (Sharp) | `crt-royale-sharp-horizontal.txt` | `crt-royale-sharp-vertical.txt` | `crt-royale-sharp-mask.txt` |
| CRT-Royale (Standard) | `crt-royale-standard-horizontal.txt` | `crt-royale-standard-vertical.txt` | `crt-royale-standard-mask.txt` |
| CRT-Royale (Soft) | `crt-royale-soft-horizontal.txt` | `crt-royale-soft-vertical.txt` | `crt-royale-soft-mask.txt` |
| CRT-Guest-Advanced (Sharp) | `crt-guest-advanced-sharp-horizontal.txt` | `crt-guest-advanced-sharp-vertical.txt` | `crt-guest-advanced-sharp-mask.txt` |
| CRT-Guest-Advanced (Standard) | `crt-guest-advanced-standard-horizontal.txt` | `crt-guest-advanced-standard-vertical.txt` | `crt-guest-advanced-standard-mask.txt` |
| CRT-Guest-Advanced (Soft) | `crt-guest-advanced-soft-horizontal.txt` | `crt-guest-advanced-soft-vertical.txt` | `crt-guest-advanced-soft-mask.txt` |
| CRT-Consumer (Sharp) | `crt-consumer-sharp-horizontal.txt` | `crt-consumer-sharp-vertical.txt` | none |
| CRT-Consumer (Standard) | `crt-consumer-standard-horizontal.txt` | `crt-consumer-standard-vertical.txt` | none |
| CRT-Consumer (Soft) | `crt-consumer-soft-horizontal.txt` | `crt-consumer-soft-vertical.txt` | none |
| CRT-Guest-Advanced NTSC (Sharp) | `crt-guest-advanced-ntsc-sharp-horizontal.txt` | `crt-guest-advanced-ntsc-sharp-vertical.txt` | `crt-guest-advanced-ntsc-sharp-mask.txt` |
| CRT-Guest-Advanced NTSC (Standard) | `crt-guest-advanced-ntsc-standard-horizontal.txt` | `crt-guest-advanced-ntsc-standard-vertical.txt` | `crt-guest-advanced-ntsc-standard-mask.txt` |
| CRT-Guest-Advanced NTSC (Soft) | `crt-guest-advanced-ntsc-soft-horizontal.txt` | `crt-guest-advanced-ntsc-soft-vertical.txt` | `crt-guest-advanced-ntsc-soft-mask.txt` |
| NewPixie (Sharp) | `newpixie-crt-sharp-horizontal.txt` | `newpixie-crt-sharp-vertical.txt` | none |
| NewPixie (Standard) | `newpixie-crt-standard-horizontal.txt` | `newpixie-crt-standard-vertical.txt` | none |
| NewPixie (Soft) | `newpixie-crt-soft-horizontal.txt` | `newpixie-crt-soft-vertical.txt` | none |

## What these filters cannot match

- **Halation, bloom and glow.** Light does not spread from the bright parts of
  the picture. Where a preset has any of them, the gaps between the lines are a
  little less dark, and that is all.
- **Beams that widen with brightness.** In the shaders a bright line is thicker
  than a dark one. Here every line has the same thickness.
- **Composite colour.** A filter treats red, green and blue alike, so colours do
  not bleed into their neighbours and edges get no coloured fringes.
- **Convergence error.** For the same reason no colour can be moved against the
  others.
- **Ghosting.** A filter only reaches the nearest pixels, not as far as a ghost.
- **Brightness.** Scanlines and a mask darken the picture. The shaders make up
  for more of that than these files can.
- **TV colour.** The port can give the picture a television's colours before the
  shader (F1 > Display > TV colour). That stage is part of the port and is not in
  these files.

By setup:

| Setup | What is missing |
|---|---|
| CRT-Geom | Beams that widen with brightness |
| CRT-Easymode | Beams that widen with brightness; part of its extra brightness; the width of its beams is our choice, as the preset's settings do not give it |
| CRT-Hyllian | Beams that widen with brightness; the strength of its grille and the width of its beams are our choice, as the preset's settings do not give them |
| CRT-Lottes | Bloom in Standard and Soft; part of its extra brightness |
| CRT-Royale | Halation, diffusion and bloom in Standard and Soft; beams that widen with brightness; the strength of its slot mask is our choice |
| CRT-Guest-Advanced | Halation, bloom and glow in Standard and Soft, which are much of its look; beams that widen with brightness; the width of its beams and the pattern of its mask are our choice |
| CRT-Consumer | The convergence error in Standard and Soft; the glow; the width of its beams is our choice, and there is no mask, as the preset's settings name none |
| CRT-Guest-Advanced NTSC | Colour bleeding and fringing, the heart of this look: only the blur of the cable is there; halation, bloom and glow in Standard and Soft; beams that widen with brightness |
| NewPixie | Ghosting; a blur as wide as the shader's; there is no mask, as the preset's settings name none. In Soft the lines run together |

The settings were made for Xenogears. They are the same for any other game you
use them with.
