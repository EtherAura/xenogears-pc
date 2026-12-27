English | [日本語](README.ja.md)

# Slang presets for PS1 and PS2

The nine CRT setups the Xenogears port recommends (F1 > Display > Shaders >
Recommended), as files for PS1 and PS2 emulators that load slang presets
(`.slangp`). Each setup comes in Sharp, Standard and Soft. The shader's
settings are in the file, so you have none of them to set by hand.

## Install

You need the `shaders_slang` collection installed. These files hold settings
only: the shaders themselves are the collection's.

1. Copy this folder into `shaders_slang`, beside the collection's own `crt`
   folder. You can rename it, but keep it directly in `shaders_slang`: every
   file here points to a preset in `../crt/`.
2. Load one of the files below as the shader preset.

```
shaders_slang/
  crt/      the collection's own presets
  slang/    this folder
```

If a file does not load, look at its first line: it names the preset that must
be in the `crt` folder.

A slang preset you saved in the port can go in this folder too: choose it in
F1 > Display > Shaders > Recommended, use Export slang preset, and copy the file
the port names. The preset or shader you made it from has to be at the same
place in `shaders_slang` as in the port's shader folder.

## Which file is which look

From the crispest setup to the most blurred. All of them are flat, with no tube
border.

| Setup | Sharp | Standard | Soft |
|---|---|---|---|
| CRT-Geom: round beams and a dot mask | `crt-geom-sharp.slangp` | `crt-geom-standard.slangp` | `crt-geom-soft.slangp` |
| CRT-Easymode: fine scanlines and a faint mask over clean pixels | `crt-easymode-sharp.slangp` | `crt-easymode-standard.slangp` | `crt-easymode-soft.slangp` |
| CRT-Hyllian: a broadcast monitor's aperture grille | `crt-hyllian-sharp.slangp` | `crt-hyllian-standard.slangp` | `crt-hyllian-soft.slangp` |
| CRT-Lottes: hard scanlines and a shadow mask | `crt-lottes-sharp.slangp` | `crt-lottes-standard.slangp` | `crt-lottes-soft.slangp` |
| CRT-Royale: an RGB monitor, a slot mask, little halation | `crt-royale-sharp.slangp` | `crt-royale-standard.slangp` | `crt-royale-soft.slangp` |
| CRT-Guest-Advanced: an RGB monitor with halation and bloom | `crt-guest-advanced-sharp.slangp` | `crt-guest-advanced-standard.slangp` | `crt-guest-advanced-soft.slangp` |
| CRT-Consumer: a consumer TV over RGB, soft beams, some glow | `crt-consumer-sharp.slangp` | `crt-consumer-standard.slangp` | `crt-consumer-soft.slangp` |
| CRT-Guest-Advanced NTSC: a consumer TV over composite video | `crt-guest-advanced-ntsc-sharp.slangp` | `crt-guest-advanced-ntsc-standard.slangp` | `crt-guest-advanced-ntsc-soft.slangp` |
| NewPixie: soft focus and ghosting, a worn set on a poor cable | `newpixie-crt-sharp.slangp` | `newpixie-crt-standard.slangp` | `newpixie-crt-soft.slangp` |

## What a file cannot carry

- **The picture at the PS1's resolution.** The port gives these shaders the
  picture at that resolution. In an emulator that is a setting of its own: set
  its internal resolution to 1x.
- **TV colour.** The port can give the picture a television's colours before
  the shader (F1 > Display > TV colour). That stage is part of the port and is
  not in these files.

The settings were made for Xenogears. They are the same for any other game you
use them with.
