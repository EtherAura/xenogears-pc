English | [日本語](display-ja.md)

# Display

![Lahan at 16:9 and 6x the PS1 resolution](img/display.png)

Lahan at 16:9 and six times the PS1 resolution, with Expanded vertical framing.

F1 opens the settings menu (on a gamepad: Guide, or both stick clicks). A
preview pane beside the section list shows what each section holds, and
changed values show in purple. The mouse is off in the menu by default;
clicking or scrolling with it asks once whether to turn it on. Changes apply
at once and are saved to `settings.ini`.

![F1 > Display](img/display-menu.png)

The four **Enhanced** presets use Auto resolution and 4x smooth edges
(MSAA). On GPUs without hardware pixel ordering, the game smooths edges
using geometry to save GPU time. Depth of field and tilt shift are Strong,
with a Narrow focus range. Lamp halos, leaf shadows, light shafts and Keep
contrast are Medium. Particles stay Subtle. All four presets turn on
**Battle focus**, set **Reflections** to **Medium** and **True blacks** to
**Deep**, and leave your matte and film grain settings unchanged. They use
the original artwork and movies, except for pictures that a [pack](packs.md)
draws already.

If you haven’t set **Auto GPU limit**, applying one of these presets sets
a 12 ms target on a dedicated GPU. Integrated graphics keep their 8 ms
target. Your own limit, including Off, takes precedence. Auto can lower the
internal resolution in demanding scenes. While a [pack](packs.md) is in use it
stays at 2x or more, as long as the game keeps its speed.

## Widescreen

![4:3 TV and 16:9](img/display-aspect.webp)

4:3 TV and 16:9: the wide aspects draw more of the scene at the sides.
F1 > Display > Picture > Aspect (also F3).

![21:9](img/display-ultrawide.webp)

21:9. Aspect also has 4:3 fill, 1:1 square pixels, 16:10, 32:9 and a custom w:h.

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

A second window can stay open beside the game, or fill another display.
It shows the play time and your money. F1 > Display > Second screen.
It starts off, and closing that window turns it off again.

## Resolution and filters

![1x, 2x, 4x and 6x](img/display-resolution.png)

The game drawn at 1x to 12x its resolution, or Auto (from the window's
height). The game itself still works with its 1x picture.
F1 > Display > Quality > Resolution (Shift+F4 toggles 1x; ignored in Photo mode).

![True colour, 15-bit, 15-bit fine and Raw 8-bit](img/display-colour.png)

Above 1x: True colour drops the PS1's dither, 15-bit keeps it at PS1 size,
15-bit fine at the higher resolution.
F1 > Display > Quality > Colour.

![Nearest, Linear, Sharp, Bicubic and xBR](img/display-filter.png)

How the picture is scaled to the window: Nearest, Linear, Sharp, Bicubic or
xBR (edges). F1 > Display > Quality > Filter (also F5).

![Movie shader None and Smooth](img/display-movie-shader.png)

Movies can have a filter and a shader of their own. Smooth (built in)
softens the movies' block edges; while the picture has a shader, the
movies get that instead. F1 > Display > Movies > Movie filter and Movie
shader. Shader takes a `.slangp` or `.slang` preset for the whole picture.

With a shader folder set (F1 > Display > Shaders > Shader folder:
a `shaders_slang` collection or your own; an installed one is found by
itself), Shader preset lists every preset in it by subfolder. ← and →
step through them, See the picture moves the menu out of the way while you
do, and Shift+F5 and Ctrl+F5 step to the next and the previous while you
play. Each preset keeps its own parameters.

Recommended lists nine CRT presets from the crispest to the most blurred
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
`slang-presets` in the save folder (F1 > Memory cards > Save folder).

For MiSTer FPGA, which takes filters of its own instead, there are
[video filters and shadow masks](../shader-presets/mister) that come near the
same looks. A saved preset you made from one of the nine setups can go to MiSTer
FPGA too: [its page](../shader-presets/mister) says how.

## Pre-shader look

In **F1 > Display > Pre-shader look** you can give field sprites larger
pixels and leave text sharp. These effects run before shaders, so a CRT
shader still goes on top. Under F1 > Display > Quality, set Resolution to
at least 2x or turn on Steady 3D (subpixel).

Set each effect for all ten parts at once under **All elements**, or
separately for 3D environments & models, field and battle sprites, dialogue,
menu and battle portraits, the HUD, battle HUD, battle icons and text.

**Pixelate** uses the PS1's grid at 1x (PS1). The 2x (Hi-Bit) and 4x grids
divide each PS1 pixel into 2×2 or 4×4 pixels. **Blur** works with or without
Pixelate. Nearest (Crisp) adds no blur. For a softer picture, try Bilinear
or either strength of Soft blur.

With Pixelate on and Blur set to Nearest (Crisp) for 3D environments &
models, **3D edge snap** fits diagonal edges to the grid too. It turns off
Smooth edges (MSAA) while the grid is coarser than the current resolution.

**PS1 colour** brings back 15-bit colour with the PS1's 4×4 dither pattern
on shaded areas. Subtle mixes it in halfway. Authentic (RGB555 + dither)
applies it in full.

Everything here starts off, leaving the picture exactly as before. Faithful
and the four Enhanced presets turn it all off again. The other built-in
presets keep your choices. The first time you use an option, the game may
pause for a few seconds.

## TV colour

A CRT television did not show the PlayStation's colours as a modern display
does. A set had its own white (about 9300 K on Japanese television and on
most sets' cool setting, bluer than a studio monitor's 6500 K), its own
phosphors, its tint and colour knobs, and a drive for each of its three
beams. TV colour puts the picture through all of that before any shader, so
a CRT preset is given the picture in a set's colours too. Television sets
them all at once: Consumer TV, Studio monitor, or Worn TV, an old set whose
red has faded and green halved, as photographs of CRTs often show them (Shevat's lavender
barrier turns blue). The Faithful and Enhanced presets turn it on.
F1 > Display > TV colour.

## Compare effects

In Enhanced, hold **Shift+F12** during play to see the scene without HD-2D
effects. Release either key to restore your look. Resolution, art packs and
the interface stay the same. **F12** on its own still compares art packs.
Change `effects_compare_key` in settings.ini to choose another shortcut or
set it to `none` to disable it.

## Depth of field

In fields, battles and on the world map, scenery and characters behind
and in front of the party soften, while dialogue, portraits and the HUD
stay sharp. The blur starts gently at both edges of the sharp range and
grows with distance from it. Focus range controls how much stays sharp.
The effect changes only the displayed picture. The
Enhanced engine only (F1 > System > Engine and updates > Engine; on the
Original engine each Effects category also starts with an Engine row and
**Switch to Enhanced...**, and F1 > Effects > HD-2D preset > All effects sets
every effect at once).
F1 > Effects > Depth of field > Depth of field (Off, Subtle, Medium, Strong)
and Focus range (Narrow, Normal, Wide: how deep the sharp range around the
party is).

In fields, while someone speaks, the focus moves to them and the sharp
range narrows a little, so the room around them softens; it eases in and
back out over half a second. F1 > Effects > Depth of field > Dialogue focus
(On by default) turns it off.

In a scripted shot, where the game holds the camera and nobody is
speaking, the characters stay sharp and only the scenery softens: the
focus is then where the script aims the camera, not on them.

Enable **Battle focus** in F1 > Effects > Depth of field to keep the fighter
taking a turn and their targets sharp. A giant stays sharp from its nearest
edge to its farthest, except where part of it comes right up to the camera.
The focus moves over a fifth of a second. Between turns or when the target
is unknown, it follows the camera.
This is easiest to see in Gear battles. It starts off and needs Depth of
field turned on.

## Tilt-shift

In fields and on the world map, the picture blurs toward its edges,
faintly at first and most at the edge, so the scene looks like a
miniature. It adds to the depth of field: where both blur, the stronger
shows. Dialogue,
portraits and the HUD stay sharp. The Enhanced engine only (F1 > System >
Engine and updates > Engine). F1 > Effects > Depth of field > Tilt-shift
(Off, Subtle, Medium, Strong).

## Lighting and glow

In fields, battles and on the world map, Lighting lights the scenery from
above: floors, roofs and table
tops get brighter and undersides darker, corners and the ground under
overhangs get shade, and bright spots such as lamps and fires light what is
near them. Glow makes bright areas glow softly. Both are made from the
picture the game draws and its depth. The rooms carry almost no lights of
their own, so the light comes from above in every room. Dialogue, portraits
and the HUD are not touched, and the game still works with its own picture.
The Enhanced engine only (F1 > System > Engine and updates > Engine).
F1 > Effects > Lighting and shadows > Lighting and Glow (each Off, Subtle,
Medium, Strong).

With Lighting on, the characters take it too: each is lit as if it were
round, brighter on the side toward the sun with a thin warm edge there and
darker on the far side, gets shade at its feet in a corner, and what is near
white on it glows. F1 > Effects > Lighting and shadows > Character light
(On by default) turns it off.

With Lighting, Glow, Lamp halos or Lamp shadows on, fires, torches and lamps
flicker indoors, at night and in battles (not in daylight, where a sunlit roof
could pass for a flame): the light they throw on what is around them and their
glow rise and fall, each fire in its own rhythm, while windows, the sky and
white or blue lights stay steady. They keep their painted brightness under the
lighting's shade and fog, and so does a flame drawn see-through over a wall.
Scenes the game redraws over itself, such as Lahan burning with its heat
shimmer, take every effect too. F1 > Effects > Lighting and shadows > Firelight
(On by default) turns it off.

## Lamp halos

Indoors, at night and in battles, a small soft halo hangs in the air round
lamps, lit windows and fires. What stands nearer the camera than the lamp
hides it, and the black around a cut-away room gets none. A fire's halo
flickers with it (F1 > Effects > Lighting and shadows > Firelight). Dialogue,
portraits and the HUD are not touched. The Enhanced engine only (F1 > System
> Engine and updates > Engine). F1 > Effects > Lighting and shadows > Lamp
halos (Off, Subtle, Medium, Strong).

## Shadows

In fields, battles and on the world map, the scenery casts shadows from a
sun (and the characters too), which is
set from the camera a room starts with and then stays put in the room, so
the shadows don't swing when the camera turns. Walls, furniture and props
cast through the picture's depth; each character's sprite is laid on the
ground away from the sun, beside the game's own shadow under it, darkest at
the feet and fading toward the head's end. Painted
lights such as windows and lamps stay as bright as they are painted. The
Enhanced engine only (F1 > System > Engine and updates > Engine).
F1 > Effects > Lighting and shadows > Shadows (Off, Subtle, Medium, Strong).

## Lamp shadows

Indoors, at night and in battles, a character near a lamp or a fire casts
its shadow away from that light instead of from the sun, the more so the
more light reaches it. A fire's shadows flicker with it. Where the ground is
painted dark, the lamp also lights a pool on it, which the shadow cuts.
Gears cast none of these. Dialogue, portraits and the HUD are not touched.
The Enhanced engine only (F1 > System > Engine and updates > Engine). F1 >
Effects > Lighting and shadows > Lamp shadows (Off, Subtle, Medium, Strong).

## Fog and colour grade

In fields, battles and on the world map, Fog lays a haze that thickens past
the characters, in the colour
of the room's farthest scenery, so distant hills and seas recede.
Small rooms barely change. Colour grade makes shadows a little cool and
highlights a little warm, with a touch more colour and contrast. In fields
outdoors by day and in battles the sky keeps the game's own colour: no haze
lies over it, and its clouds take no warm tint. Dialogue, portraits and the
HUD are not touched. The Enhanced engine only (F1 > System > Engine and
updates > Engine). F1 > Effects > Atmosphere and colour > Fog and Colour
grade (each Off, Subtle, Medium, Strong).

Colour grade also leans gently into each place's own colour, read from the
scenery itself: a sandy place a little warmer, a green one a little greener,
a dark one a little bluer in its shadows, characters included. F1 > Effects >
Atmosphere and colour > Adapt to the area (On by default) turns that off.

## Particles

In fields, battles and on the world map, fine dust drifts where the place is lit
(windows, lamps, sunlit ground) and warm embers where it is dark, chosen by
how bright the place is. Each stays at its place in the room as the camera
moves, behind the scenery and the characters in front of it, and as blurred
as the depth of field makes things at its distance. Dialogue, portraits and
the HUD are not touched. The Enhanced engine only (F1 > System > Engine and
updates > Engine). F1 > Effects > Atmosphere and colour > Particles (Off,
Subtle, Medium, Strong) and Particle size (Small, Medium, Large).

With Particles on, characters also kick up dust where they walk on sand, dirt
or a dusty floor, more when they run: soft clouds a step paler than the
ground, lingering a moment, none on grass, water or snow. F1 > Effects >
Atmosphere and colour > Footstep dust (On by default) turns it off.

Some places can have particles of their own instead: snow over the world map's
snowfields, fireflies in the forests at night, sand on the wind in the desert
and spray round a ship at sea. In fields a short list says which; on the world
map the snow is told by its colour. F1 > Effects > Atmosphere and colour >
Particles by place (Off by default) turns it on, with Particles on.

## Vignette

In fields, battles and on the world map, the picture's edges a little
darker, drawing the eye to the middle: up to 12, 22 or 35% darker at the
corners. Dialogue, portraits and the HUD are not touched. The Enhanced engine
only (F1 > System > Engine and updates > Engine). F1 > Effects > Atmosphere
and colour > Vignette (Off, Subtle, Medium, Strong).

## Keep contrast

With several of the effects above on, a picture can lose some of its range:
haze lifts its darkest parts and shade lowers its brightest. Keep contrast
measures the darkest and brightest parts of each picture, as the game drew it
and as it is shown, and brings the shown ones back toward the game's own:
part of the way (Subtle, Medium) or all of it (Strong), easing as the scene
changes. With every effect off it does nothing. The Enhanced engine only (F1 >
System > Engine and updates > Engine). F1 > Effects > Atmosphere and colour >
Keep contrast (Off, Subtle, Medium, Strong).

## True blacks

In Enhanced, open F1 > Effects > Atmosphere and colour > **True blacks**,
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

Open F1 > Effects > Atmosphere and colour in Enhanced. These effects run
after Keep contrast and leave dialogue, portraits and the HUD unchanged.

## Bokeh

With the depth of field or the tilt-shift on, the lamps, windows and sparks
in the blurred parts of the picture open into soft six-sided discs, as small
lights do through a camera's lens. Only what stands out of its surroundings
does: a bright wall or sky makes none, and neither do the characters. The
Enhanced engine only (F1 > System > Engine and updates > Engine). F1 >
Effects > Depth of field > Bokeh (Off, Subtle, Medium, Strong).

## Metal sheen

Gears, ships and the other models the game lights itself take a highlight
from the room's sun, as metal does. Painted scenery and the characters are
not touched. The Enhanced engine only (F1 > System > Engine and updates >
Engine). F1 > Effects > Atmosphere and colour > Metal sheen (Off, Subtle,
Medium, Strong).

## Water glints

The open sea round a ship and the pools in a room sparkle toward the room's
sun: short glints that gather on the waves and twinkle. The glints find water
by what it is, not by a list of rooms: the far backdrop below the horizon
where it is blue, and what the game draws see-through, lying as water lies,
where the result is blue or green-blue. A beam of light, a glow, smoke or a
character's shadow is none.

At Medium and Strong the water also throws a moving light: rippling bright
lines on the walls and hulls beside it, on the floor of a pool and on
characters who stand in it, by day in the sun's colour, indoors in the
water's own. Subtle has the glints alone. Pools are found the same way,
except in places where lit glass or a screen would pass for one; the rooms at
sea are a short list.

Dialogue, portraits and the HUD are not touched. When GPU ordering (F1 >
Display > Performance > GPU ordering: Auto, Split batches, Ordered fallback)
uses the ordered compute fallback, only the sea sparkles and throws light.
The Enhanced engine only (F1 > System > Engine and updates > Engine). F1 >
Effects > Atmosphere and colour > Water glints (Off, Subtle, Medium, Strong).

## Reflections

In the Enhanced engine, open **F1 > Effects > Atmosphere and colour >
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
and the HUD are not touched. The Enhanced engine only (F1 > System > Engine
and updates > Engine). F1 > Effects > Lighting and shadows > Light shafts
(Off, Subtle, Medium, Strong).

## Sun glare

On the world map and in fields outdoors by day, a soft warm glow spills in
from the sun's side of the picture (the side the shadows fall away from),
with a few faint lens rings across it, as a camera facing the light would
see. It shows only as far as sky or far scenery shows on that side: a wall or
a cliff there blocks it. In fields it is fainter over the sky, which stays
blue. Dialogue, portraits and the HUD are not touched. The Enhanced engine
only (F1 > System > Engine and updates > Engine). F1 > Effects > Lighting and
shadows > Sun glare (Off, Subtle, Medium, Strong).

## Cloud shadows

On the world map and in fields outdoors by day, the soft shadows of large
clouds drift slowly over the ground, from the same sun as the shadows. They
keep their places on the ground as the camera moves and slant across walls;
where a cloud and a cast shadow meet, the darker of the two shows. Rooms,
caves and scenes at night get none. Dialogue, portraits and the HUD are not
touched. The Enhanced engine only (F1 > System > Engine and updates >
Engine). F1 > Effects > Lighting and shadows > Cloud shadows (Off, Subtle,
Medium, Strong).

## Leaf shadows

In forests by day, the shadows of leaves lie on the ground in place of the
clouds': sharp patches that sway and drift slowly, from the same sun as the
shadows. They keep their places on the ground as the camera moves; where one
meets a cast shadow, the darker of the two shows. Dialogue, portraits and the
HUD are not touched. The Enhanced engine only (F1 > System > Engine and
updates > Engine). F1 > Effects > Lighting and shadows > Leaf shadows (Off,
Subtle, Medium, Strong).

## Smoothed motion

![Motion smoothing off and on](img/clip-smooth.webp)

The game runs at 30 fps in most scenes. Motion smoothing draws the
in-between pictures of fields and the world map at 60, 120, 144 or 240 Hz.
At 120, 144 and 240 Hz it also smooths Gear poses in fields and battles.
Host replay adds one game frame of delay. Game logic and sound keep their timing.
F1 > Gameplay > Speed > Speedup, and F1 > Gameplay > 60 Hz & motion > Motion
smoothing and Motion display rate.

The Enhanced engine (F1 > System > Engine and updates > Engine) runs fields,
the world map and battles at 60 fps instead.

## Performance overlay

![The performance overlay](img/display-perf.png)

Frame, CPU, GPU and audio timings. F10; Shift+F10 writes them to a log.
Shift+F2 saves the newest ones in a ZIP.

## Defaults and keys

| Setting | Default |
|---|---|
| Aspect | 4:3 TV |
| Vertical framing | Original |
| Scale | Fit |
| Wide fill | Bars |
| Field compass | Screen edge |
| Resolution | 1x |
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
| Speedup | Off |
| Motion display rate | 60 Hz |

F11 or Alt+Enter: fullscreen. F1 > Display > Quality also has 3D scene
resolution, Smooth edges (MSAA), Exact smooth edges (MSAA), Steady 3D
(subpixel), Straight textures (perspective), Restore thin surfaces, Close
surface gaps and Pause blur. F1 > Display > Performance has Auto GPU limit,
GPU ordering, Display lock, VSync wait, the performance overlay and the
performance log.
