English | [日本語](display-ja.md)

# Display

![Lahan at 16:9 and 6x the PS1 resolution](img/display.png)

Lahan at 16:9 and six times the PS1 resolution, with Expanded vertical framing.

Press F1 to open settings. By default, you can also press Guide or click
both sticks together. The settings list shows changed values in purple.
On desktop, click or scroll to enable the mouse when asked.
To see more settings, choose **Advanced** under **F1 > System > This
menu > Settings mode**. Changes go in `settings.ini`. Some need a restart.

![F1 > Display](img/display-menu.png)

You need a driver for **Vulkan 1.1 or later**. On an Adreno 530 and some
similar older phones, HD-2D scene effects, Smooth edges and Motion
smoothing are unavailable. Try 1x or 2x resolution.

In **F1 > Presets**, the four **Enhanced** choices use 16:9 wide, Expanded
framing, Auto resolution, 4x Smooth edges (MSAA) above 1x where
supported, and HDR output where available. They keep pictures already
drawn by a [pack](packs.md).
For HDR you need support from the screen, system and graphics driver.
See **F1 > Display > HDR > HDR output**.

**These presets change gameplay too.** They set random encounters to 25%,
give 4x EXP and gold in random battles and 4x Deathblow practice in all
battles, and turn on Comfort buttons. The Undub choices need Japanese
discs. To change just the picture, open **F1 > Display**. Scene
effects follow the picture settings on the same page.

All four open fullscreen with Advanced menus. Press F1, the Guide button
or both sticks together for settings. Circle confirms. The game uses the
disc's text, with the other region's disc as the second language when
available. Holding confirm shows text at 2x speed. Dialogue backlog and
4x Photo mode are on. Tap Select in battle for the turn order.

Depth of field and Tilt-shift are Strong, with a Narrow focus range and
Battle focus on. Lamp halos, leaf shadows, light shafts, Keep contrast and
Reflections are Medium, Particles Subtle and True blacks Deep. Matte and
film grain keep your settings.

The four Enhanced presets use **Auto** for **GPU budget** unless you’ve
already chosen a setting. Auto resolution aims for at least 2x to keep
[pack](packs.md) pictures sharp. A slow field can drop lower. Menus and
battles try again separately. A demanding battle can drop after about
five seconds at normal speed, and later battles may start lower too.

## Widescreen

![4:3 TV and 16:9](img/display-aspect.webp)

4:3 TV and 16:9 wide. Wider shapes show more of the scene on each side.
F1 > Display > Picture > Aspect (also F3).

![21:9](img/display-ultrawide.webp)

21:9 wide. Aspect also offers 4:3 fill, 1:1 square pixels, 16:10 wide and
32:9 wide. For **Custom w:h**, enter a width and height of 4:3 or wider,
or 1:1, then choose **Use**.

![Original and Expanded vertical framing](img/display-vertical.webp)

Expanded draws the lines the game leaves black above and below its picture,
in fields, battles and the world map.
F1 > Display > Picture > Vertical framing.

![Bars, Zoom and Blur beside a movie](img/display-widefill.webp)

Movies stay 4:3. Wide fill puts bars, a zoomed picture or a blurred one beside
them. F1 > Display > Picture > Wide fill (also F6).

On a wide picture, Field compass places the field's compass at the screen's
edge, inside a 4:3, 16:9 or 21:9 frame, or turns it off.
F1 > Display > Picture > Field compass.

![Fit, Integer and Stretch](img/display-scale.webp)

Fit, Integer and Stretch, here a 4:3 picture in a 16:9 window.
F1 > Display > Picture > Scale (also F4).

## Second screen

On desktop, **F1 > Display > Picture > Second screen** shows your play time and
money in another window or on a second display. It starts off. Closing
the window turns it off again.

## Resolution and filters

![1x, 2x, 4x and 6x](img/display-resolution.png)

Choose **F1 > Display > Quality > Resolution**. Pick 1x to 12x the PS1
resolution, within your graphics chip’s limits. **Fit to display** uses
the window height. **Auto** can also lower resolution when
the GPU is busy. Shift+F4 switches between 1x and your last higher setting
outside Photo mode. To lower just the 3D detail, including Gears, use
**3D scene resolution**. Text and sprites stay sharp.

With Auto resolution, switch to **Advanced** and open
**F1 > Display > Performance > GPU budget**. If the GPU repeatedly takes
longer than this to draw a frame, the game lowers the resolution.

- **Auto** allows 8 ms on integrated graphics or 12 ms on a dedicated GPU.
- **Off** removes this limit. A dedicated GPU starts here before you
  choose a budget or apply an Enhanced preset.
- Choose **1–50 ms** to set your own limit. Lower values reduce resolution
  sooner.

This replaces **Auto GPU limit** and **GPU frame budget**. Your previous
limit, including Off, carries over. Fixed resolutions ignore the budget.

![True colour, 15-bit, 15-bit fine and Raw 8-bit](img/display-colour.png)

Above 1x, True colour removes the PS1’s dot pattern. 15-bit keeps it at
PS1 size and 15-bit fine uses smaller dots. Raw 8-bit leaves the dots out
and can brighten dark areas. F1 > Display > Quality > Colour.

![Nearest, Linear, Sharp, Bicubic and xBR](img/display-filter.png)

F1 > Display > Quality > Filter (also F5) offers Nearest, Linear, Sharp,
Bicubic and xBR (edges). Integer scaling uses Nearest unless you choose xBR.

![Movie shader None and Smooth](img/display-movie-shader.png)

Set **Movie filter** and **Movie shader** under **F1 > Display > Movies**.
Smooth (built in) softens block edges. A shader for the whole picture
takes priority. Choose a `.slangp` or `.slang` file under **Display > Shaders**.

Set **F1 > Display > Shaders > Shader folder** to your own folder or a
`shaders_slang` collection if the game hasn’t found one. **Shader preset**
lists the presets by subfolder. ← and →
step through them, See the picture moves the menu out of the way while you
do, and Shift+F5 and Ctrl+F5 step to the next and the previous while you
play. Each preset keeps its own parameters.

Recommended lists nine CRT presets in order from sharp to soft
(CRT-Geom, CRT-Easymode, CRT-Hyllian, CRT-Lottes, CRT-Royale,
CRT-Guest-Advanced, CRT-Consumer, CRT-Guest-Advanced NTSC and NewPixie)
when the shader folder has them, each in a Sharp, a Standard and a Soft
variant, with settings made for Xenogears: flat, no tube border, the picture
at the PS1's resolution. Use its settings puts them back after you change
them. F1 > Display > Shaders > Recommended.

The same looks are also there as
[slang preset files](../shader-presets/slang) for PS1 and PS2 emulators that
load them. A slang preset you saved yourself can go there too: with it chosen in
Recommended, Export slang preset writes it as a `.slangp` file into
`slang-presets` in the save folder (F1 > Saves > Save folder).

For MiSTer FPGA, which takes filters of its own instead, there are
[video filters and shadow masks](../shader-presets/mister) that come near the
same looks. A saved preset you made from one of the nine setups can go to MiSTer
FPGA too: [its page](../shader-presets/mister) says how.

## Pre-shader look

In **F1 > Display > Pre-shader look** you can give field sprites larger
pixels and leave text sharp. These effects run before shaders, so a CRT
shader still goes on top. Under F1 > Display > Quality, set Resolution to
at least 2x or turn on Steady 3D (subpixel).

**All pixelation**, **All blur** and **All PS1 colour** each apply to all
eleven parts of the picture. Open **Customize by element** to adjust them
separately for 3D environments & models, field and battle sprites, dialogue,
menu and battle portraits, the HUD, battle HUD, battle icons, text and
battle text.

In a battle, **Battle HUD** covers HP, damage numbers and the command ring.
**Battle text** covers names, lists, messages and Enemy info.

**Pixelate** uses the PS1's grid at 1x (PS1). The 2x (Hi-Bit) and 4x grids
divide each PS1 pixel into 2×2 or 4×4 pixels. **Blur** works with or without
Pixelate. Nearest (Crisp) adds no blur. For a softer picture, try Bilinear
or either strength of Soft blur.

In **Customize by element**, turn on Pixelate for **3D environments &
models** and set Blur to **Nearest (Crisp)** to use **3D edge snap**.
It fits diagonal edges to the grid and turns off Smooth edges (MSAA)
while the grid is coarser than the current resolution.

**PS1 colour** brings back 15-bit colour with the PS1's 4×4 dither pattern
on shaded areas. Subtle mixes it in halfway. Authentic (RGB555 + dither)
applies it in full.

These effects start off. The four Enhanced presets set **Blur** to
**Bilinear** for dialogue, menu and battle portraits and for the Battle HUD.
Battle portraits include enemies in the turn order. Battle text stays crisp,
and the other effects here stay off.
To keep faces sharp, choose **Nearest (Crisp)** for the portraits. Faithful, Crisp Widescreen, Performance and Phone performance
turn all these effects off. Enhanced 60 Hz and Streaming keep your choices.

The first time you use an effect, its shaders compile in the background.
The game keeps running while the picture briefly stays unchanged.

## TV colour

**F1 > Display > TV colour** adjusts colours before any shader. Under
**Television**, try Consumer TV for a cool white (9300 K), Studio monitor
for a warmer white (6500 K), or Worn TV for faded red and half-strength
green. Faithful and the four Enhanced presets select Consumer TV.

## Photo mode

Turn on **F1 > Controls > View > Photo mode**. In a room, battle or on the
world map, press P, hold Select and press Circle, or tap Photo on the
touch pad. The game pauses and hides menus and dialogue. Add a frame or
caption, try a filter or pose a character. The Original engine keeps the
game’s camera limits. Enhanced gives you more freedom in most scenes.

**Photo size** offers screen size, 2x or 4x. A shader on the whole picture
keeps photos at screen size. Photos go to your pictures folder, or the
gallery on Android. Photo mode is unavailable in menus, movies and online
play.

## Compare effects

The scene effects below, from Depth of field to Leaf shadows, need the
**Enhanced** engine. Choose it under
**F1 > System > Engine and updates > Engine**. **F1 > Display > Effects > HD-2D
preset** changes many effects together. **Medium** matches the
Enhanced presets. It sets Depth of field and Tilt-shift to Strong, Particles
to Subtle, Metal sheen to Off and the other grouped effects to Medium.
**Subtle** lowers each of those settings one step and **Strong** raises it
one step, stopping at Off or Strong. Set Reflections, True blacks, matte
and film grain separately.

Hold **Shift+F12** during play to hide scene effects. Release either key to
bring them back. Resolution, art packs and the interface stay the same.
**F12** alone compares art packs. Change `effects_compare_key` in
`settings.ini` to choose another shortcut or set it to `none` to disable it.

## Depth of field

In fields, battles and on the world map, scenery and characters behind
and in front of the party soften, while dialogue, portraits and the HUD
stay sharp. The blur starts gently at both edges of the sharp range and
grows with distance. In **F1 > Display > Depth of field**, set **Depth of
field** to Off, Subtle, Medium or Strong. **Focus range** sets how much
stays sharp (Narrow, Normal or Wide).

In fields, while someone speaks, the focus moves to them and the sharp
range narrows a little, so the room around them softens. It eases in and
back out over half a second. F1 > Display > Depth of field > Dialogue focus
(On by default) turns it off.

In a scripted shot, where the game holds the camera and nobody is
speaking, the characters stay sharp and only the scenery softens: the
focus is then where the script aims the camera, not on them.

Enable **Battle focus** in F1 > Display > Depth of field to keep the fighter
taking a turn and their targets sharp. A giant stays sharp from its nearest
edge to its farthest, except where part of it comes right up to the camera.
The focus moves over about a fifth of a second. Between turns or when the target
is unknown, it follows the camera.
This is easiest to see in Gear battles. It starts off and needs Depth of
field turned on.

## Tilt-shift

In fields and on the world map, the picture blurs toward its edges,
faintly at first and most at the edge, so the scene looks like a
miniature. It adds to the depth of field: where both blur, the stronger
shows. Dialogue,
portraits and the HUD stay sharp.
F1 > Display > Depth of field > Tilt-shift
(Off, Subtle, Medium, Strong).

## Lighting and glow

In fields, battles and on the world map, Lighting lights the scenery from
above: floors, roofs and table
tops get brighter and undersides darker, corners and the ground under
overhangs get shade, and bright spots such as lamps and fires light what is
near them. Glow makes bright areas glow softly. Both are made from the
picture the game draws and its depth. Dialogue, portraits and the HUD stay
unchanged.
F1 > Display > Lighting and shadows > Lighting and Glow (each Off, Subtle,
Medium, Strong).

With Lighting on, the characters take it too: each is lit as if it were
round, brighter on the side toward the sun with a thin warm edge there and
darker on the far side, gets shade at its feet in a corner, and what is near
white on it glows. F1 > Display > Lighting and shadows > Character light
(On by default) turns it off.

With Lighting, Glow, Lamp halos or Lamp shadows on, fires, torches and lamps
flicker indoors, at night and in battles (not in daylight, where a sunlit roof
could pass for a flame). The light they throw on what is around them and their
glow rise and fall, each fire in its own rhythm, while windows, the sky and
white or blue lights stay steady. They keep their painted brightness under the
lighting's shade and fog, and so does a flame drawn see-through over a wall.
F1 > Display > Lighting and shadows > Firelight
(On by default) turns it off.

## Lamp halos

Indoors, at night and in battles, a small soft halo hangs in the air round
lamps, lit windows and fires. What stands nearer the camera than the lamp
hides it, and the black around a cut-away room gets none. A fire's halo
flickers with it (F1 > Display > Lighting and shadows > Firelight). Dialogue,
portraits and the HUD are not touched.
F1 > Display > Lighting and shadows > Lamp
halos (Off, Subtle, Medium, Strong).

## Shadows

In fields, battles and on the world map, the scenery casts shadows from a
sun (and the characters too), which is
set from the camera a room starts with and then stays put in the room, so
the shadows don't swing when the camera turns. Walls, furniture and props
cast through the picture's depth; each character's sprite is laid on the
ground away from the sun, beside the game's own shadow under it, darkest at
the feet and fading toward the head's end. Painted
lights such as windows and lamps stay as bright as they are painted.
F1 > Display > Lighting and shadows > Shadows (Off, Subtle, Medium, Strong).

## Lamp shadows

Indoors, at night and in battles, a character near a lamp or a fire casts
its shadow away from that light instead of from the sun, the more so the
more light reaches it. A fire's shadows flicker with it. Where the ground is
painted dark, the lamp also lights a pool on it, which the shadow cuts.
Gears cast none of these. Dialogue, portraits and the HUD are not touched.
F1 >
Display > Lighting and shadows > Lamp shadows (Off, Subtle, Medium, Strong).

## Fog and colour grade

In fields, battles and on the world map, Fog lays a haze that thickens past
the characters, in the colour
of the room's farthest scenery, so distant hills and seas recede.
Small rooms barely change. Colour grade makes shadows a little cool and
highlights a little warm, with a touch more colour and contrast. In fields
outdoors by day and in battles the sky keeps the game's own colour: no haze
lies over it, and its clouds take no warm tint. Dialogue, portraits and the
HUD are not touched.
F1 > Display > Atmosphere and colour > Fog and Colour
grade (each Off, Subtle, Medium, Strong).

Colour grade also leans gently into each place's own colour, read from the
scenery itself: a sandy place a little warmer, a green one a little greener,
a dark one a little bluer in its shadows, characters included. F1 > Display >
Atmosphere and colour > Adapt to the area (On by default) turns that off.

## Particles

In fields, battles and on the world map, fine dust drifts where the place is lit
(windows, lamps, sunlit ground) and warm embers where it is dark, chosen by
how bright the place is. Each stays at its place in the room as the camera
moves, behind the scenery and the characters in front of it, and as blurred
as the depth of field makes things at its distance. Dialogue, portraits and
the HUD are not touched.
In **F1 > Display > Atmosphere and colour > Particles**, choose Subtle,
Medium or Strong to show the **Particle size** setting (Small, Medium,
Large).

With Particles on, characters also kick up dust where they walk on sand, dirt
or a dusty floor, more when they run: soft clouds a step paler than the
ground, lingering a moment, none on grass, water or snow. F1 > Display >
Atmosphere and colour > Footstep dust (On by default) turns it off.

Some places can have particles of their own instead: snow over the world map's
snowfields, fireflies in the forests at night, sand on the wind in the desert
and spray round a ship at sea. In fields a short list says which; on the world
map the snow is told by its colour. F1 > Display > Atmosphere and colour >
Particles by place (Off by default) turns it on, with Particles on.

## Vignette

In fields, battles and on the world map, the picture's edges a little
darker, drawing the eye to the middle: up to 12, 22 or 35% darker at the
corners. Dialogue, portraits and the HUD are not touched.
F1 > Display > Atmosphere
and colour > Vignette (Off, Subtle, Medium, Strong).

## Keep contrast

With several of the effects above on, a picture can lose some of its range:
haze lifts its darkest parts and shade lowers its brightest. Keep contrast
measures the darkest and brightest parts of each picture, as the game drew it
and as it is shown, and brings the shown ones back toward the game's own:
part of the way (Subtle, Medium) or all of it (Strong), easing as the scene
changes. With every effect off it does nothing.
F1 > Display > Atmosphere and colour >
Keep contrast (Off, Subtle, Medium, Strong).

## True blacks

In Enhanced, open F1 > Display > Atmosphere and colour > **True blacks**,
next to Keep contrast. The default is **Off**. Choose **Gentle** to deepen
the darkest shadows while keeping more detail, or **Deep** to lower them
by one full step on the PS1 colour scale. The effect fades out towards the
midtones. Both settings preserve pure black, even with matte or film grain
on. The game draws dialogue, portraits and the HUD afterwards. The darker
scene can show through translucent controls.

## Matte and film grain

**Matte environments** softens highlights and lifts and cools the deepest
shadows in the scenery. **Matte characters** softens bright edges and
highlights on sprites while preserving their colours and dark outlines.
Set them independently in fields, battles and on the world map. Gears and
other 3D models use the environment setting. Older settings apply the same
level to both until you change one.

Matte also softens fine edges within each layer. **Film grain environments**
and **Film grain characters** add a fixed pattern after the blur. Each
defaults to **Follow matte**, which scales the grain with that layer's matte
and leaves it out when the matte is off. Choose Off for a smooth finish, or
set Subtle, Medium or Strong for grain independent of matte. Older Film grain
settings apply to both layers until changed.

Open F1 > Display > Atmosphere and colour in Enhanced. These effects run
after Keep contrast and leave dialogue, portraits and the HUD unchanged.

## Bokeh

With the depth of field or the tilt-shift on, the lamps, windows and sparks
in the blurred parts of the picture open into soft six-sided discs, as small
lights do through a camera's lens. Only what stands out of its surroundings
does: a bright wall or sky makes none, and neither do the characters.
F1 >
Display > Depth of field > Bokeh (Off, Subtle, Medium, Strong).

## Metal sheen

Gears, ships and the other models the game lights itself take a highlight
from the room's sun, as metal does. Painted scenery and the characters are
not touched.
F1 > Display > Atmosphere and colour > Metal sheen (Off, Subtle,
Medium, Strong).

## Water glints

The open sea round a ship and the pools in a room sparkle toward the room's
sun: short glints that gather on the waves and twinkle. The game looks for
blue below the horizon or flat, translucent surfaces in blue or blue-green.

At Medium and Strong the water also throws a moving light: rippling bright
lines on the walls and hulls beside it, on the floor of a pool and on
characters who stand in it, by day in the sun's colour, indoors in the
water's own. Subtle has the glints alone. Pools are found the same way,
except in places where lit glass or a screen would pass for one; the rooms at
sea are a short list.

Dialogue, portraits and the HUD are not touched. When GPU ordering (F1 >
Display > Performance > GPU ordering: Auto, Split batches, Ordered fallback)
uses the ordered compute fallback, only the sea sparkles and throws light.
F1 >
Display > Atmosphere and colour > Water glints (Off, Subtle, Medium, Strong).

## Reflections

In the Enhanced engine, open **F1 > Display > Atmosphere and colour >
Reflections** and choose Off, Subtle, Medium or Strong. It starts off.
More than two hundred rooms and scenes have something that reflects. Try
Strong in the Lahan tavern and walk past the furniture. The boards pick up
a soft reflection that fades with distance, and so do the polished floors
of Aveh Castle, Shevat and Solaris. In pools and fountains, and on the open
sea around a ship, the reflected picture ripples with the water.

Other ground stays as it was. A reflection can show nearby objects and
characters visible on screen. Water glints and Reflections work
independently.

## Light shafts

In rooms, woods and towns, light spills in shafts from what is much brighter
than the place around it (windows, openings, the sky behind), in soft bands
along the sun's way, and gentle sunbeams slant down from the top of the
picture over the scenery. Out in the open (at sea, up in the sky, in the
desert and the snow, on the world map) there are none. Dialogue, portraits
and the HUD are not touched.
F1 > Display > Lighting and shadows > Light shafts
(Off, Subtle, Medium, Strong).

## Sun glare

On the world map and in fields outdoors by day, a soft warm glow spills in
from the sun's side of the picture (the side the shadows fall away from),
with a few faint lens rings across it, as a camera facing the light would
see. It shows only as far as sky or far scenery shows on that side: a wall or
a cliff there blocks it. In fields it is fainter over the sky, which stays
blue. Dialogue, portraits and the HUD are not touched.
F1 > Display > Lighting and
shadows > Sun glare (Off, Subtle, Medium, Strong).

## Cloud shadows

On the world map and in fields outdoors by day, the soft shadows of large
clouds drift slowly over the ground, from the same sun as the shadows. They
keep their places on the ground as the camera moves and slant across walls;
where a cloud and a cast shadow meet, the darker of the two shows. Rooms,
caves and scenes at night get none. Dialogue, portraits and the HUD are not
touched.
F1 > Display > Lighting and shadows > Cloud shadows (Off, Subtle,
Medium, Strong).

## Leaf shadows

In forests by day, the shadows of leaves lie on the ground in place of the
clouds': sharp patches that sway and drift slowly, from the same sun as the
shadows. They keep their places on the ground as the camera moves; where one
meets a cast shadow, the darker of the two shows. Dialogue, portraits and the
HUD are not touched.
F1 > Display > Lighting and shadows > Leaf shadows (Off,
Subtle, Medium, Strong).

## Smoothed motion

![Motion smoothing off and on](img/clip-smooth.webp)

In **F1 > Gameplay > 60 Hz & motion**, Enhanced defaults to **60 Hz fields**,
**60 Hz world map** and **60 Hz battles**. They smooth walking and camera
movement, travel on the world map and Gears in battle. World map story
scenes keep 30 fps. To keep slower rooms at their original frame rates,
set **20 and 15 fps rooms** to **Authored rate** and restart. **F1 > Presets
> Enhanced 60 Hz** turns on all four 60 Hz settings.

**Motion smoothing** needs **F1 > Gameplay > Speed > Speedup**. It adds
pictures between frames in fields and on the world map. Gameplay and audio
keep their timing, but the picture comes later, usually by 33 ms and up
to 67 ms in slower scenes. Under **60 Hz & motion**, **Motion display rate**
offers Native (59.8 Hz), 60, 120, 144 or 240 Hz. The three highest rates
can also smooth Gear poses in fields and battles.

With the fields, slower rooms and world map all at 60 Hz, Native and 60 Hz
show the game’s own pictures without that delay. Shader presets and
unsupported scenes keep the original rate.

## Performance overlay

![The performance overlay](img/display-perf.png)

F10 shows frame, CPU, GPU and audio timings. Shift+F10 starts or stops a
log. Shift+F2 saves a diagnostic ZIP without logs. It includes recent
timings only if the overlay or log is on.

In **Advanced** mode, open **F1 > Display > Performance > Diagnostics**
to record a performance log, save a diagnostic ZIP or check the audio
queue, target and underruns. The **Performance overlay** switch stays
on the **Performance** page.

## Defaults and keys

These are the settings before applying a preset.

| Setting | Default |
|---|---|
| Aspect | 4:3 TV |
| Vertical framing | Original |
| Scale | Fit |
| Wide fill | Bars |
| Field compass | Screen edge |
| HDR output | Off |
| Resolution | 1x (PS1 resolution) |
| Smooth edges (MSAA) | Off |
| Colour | True colour |
| Filter | Nearest |
| Depth of field | Off |
| Focus range | Normal |
| Dialogue focus | On |
| Battle focus | Off |
| Tilt-shift | Off |
| Lighting | Off |
| Firelight | On |
| Character light | On |
| Glow | Off |
| Lamp halos | Off |
| Shadows | Off |
| Lamp shadows | Off |
| Fog | Off |
| Colour grade | Off |
| Adapt to the area | On |
| Particles | Off |
| Particle size | Small |
| Footstep dust | On |
| Particles by place | Off |
| Vignette | Off |
| Keep contrast | Off |
| True blacks | Off |
| Matte environments | Off |
| Matte characters | Off |
| Film grain environments | Follow matte |
| Film grain characters | Follow matte |
| Bokeh | Off |
| Metal sheen | Off |
| Water glints | Off |
| Reflections | Off |
| Light shafts | Off |
| Sun glare | Off |
| Cloud shadows | Off |
| Leaf shadows | Off |
| Photo mode | Off |
| Photo size | Screen size |
| Speedup | Off |
| Motion smoothing | On (needs Speedup) |
| Motion display rate | 60 Hz |

On desktop, F11 or Alt+Enter toggles fullscreen.

Under **F1 > Display > Quality > Smooth edges (MSAA)**, choose Off, 2x or
4x. Some GPUs use a faster way to smooth edges. On those GPUs, **Advanced**
mode also offers **2x (Exact)** and **4x (Exact)** where supported. These
use multisampling and can slow the game down. Other GPUs already use
multisampling at 2x and 4x.

In both **Simple** and **Advanced** mode, **F1 > Display > Quality** has
**Steady 3D (subpixel)** to reduce wobble as the camera moves. With it on
in **Advanced** mode, open **Geometry details** for **Straight textures
(perspective)**, **Restore thin surfaces** and **Close surface gaps**.
Anisotropic filtering and Pause blur stay on the Quality page.

In **Advanced** mode, **F1 > Display > Performance** also has Large surfaces
and GPU ordering. Open **Frame timing** on that page for two controls.

- **CPU wait** chooses how the game waits between frames. **Sleep between
  frames** saves power. **Spin (steady clock)** keeps one CPU core busy
  for steadier timing. Both leave display synchronization unchanged.
- **Display lock** matches the game's speed to the screen when its refresh
  rate is close to 59.83 Hz. Turn it on to adjust **Lock tolerance**.
