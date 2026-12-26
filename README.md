# Workshop (Geometry Dash mod)

One Geode mod that adds a **Workshop** button to the main menu (left side) with a set of tools, plus a few settings
in the normal Geode mod settings. Windows, Geometry Dash **2.2091**, Geode **6.0.0**.

## Install

1. Install [Geode](https://geode-sdk.org).
2. Download `yclobb.workshop.geode` from [Releases](../../releases).
3. Put it in `Geometry Dash/geode/mods/` and restart the game.

## The tools (Workshop menu)

Open with the Workshop button on the main menu. Left/Right arrows switch pages.

### Image Colour
Turns an image into your icon's **colour**: every colour layer of the icon (Col 1, Col 2, Glow) is filled with the
image, and the dark outline can be recoloured with your own colour and opacity.
Pick an image, crop a square, set the outline on page 2, press **Use**. Save looks as **presets** and whole
**icon sets**; **Export / Import** to share them as a file.

### Button Editor
Move, resize, hide, recolour or fade menu buttons. Opens on the main, Create and Search menus; **Ctrl+Shift+E** opens
it on whatever screen is open. Click a button
to select it (green), drag to move, **Bigger / Smaller**, **Hide/Show** (red = hidden), **Colour**, **Fade**.
Saved per screen and reapplied every time the screen opens. **Reset btn / Reset all** undo it.
In-level touch buttons use GD's own button editor.

### Texture Packs
Drop `.zip` packs or pack folders into the packs folder (**Open folder**), press **Refresh**, order the list
(**top of the list wins**) and **Apply**: textures reload in game, no restart. A pack can include a `songs.json`
(list of song IDs) that gets downloaded at launch.

### Menu Background
Replace the main menu background with an **image**, a **solid colour** or a **gradient** (up to 8 colour stops).
**Dim** darkens it so buttons stay readable, **Speed** sets how fast the ground and icon move (0 = frozen),
**Ground / Icon** hide them, **All menus** uses the background on the other menus too.

### Chance Events
Little rules for fun runs: *"WHEN trigger, chance % -> action, then wait cooldown"*.
Triggers: every second, on jump, on death, on attempt start. Actions: flashbang, jumpscare (with your own image),
screen shake, earthquake, blackout. Only while playing a level. Turned off by Safe Mode.

### Graphics
Post-effects on the level (the HUD is drawn after them, so the % text stays clean). Presets:

| Preset | What it is |
|---|---|
| Off | no effects |
| Light | light sharpen + a little vibrance, almost free |
| Recommended | light sharpen, soft glow on bright things, mild atmosphere, dynamic trail |
| Ultra | the same, stronger |
| Cinematic | a chosen mix: 1.5x supersampling, glow + wide halo, a little lens flare and god rays, film look, beat pulse, white soften, vignette |
| Vivid | strong colour |
| Neon | for dark neon levels: big glow, halo, streaks, star glints |
| Dreamy | soft glow, wide halo, lens flare, motion blur |
| Film | film curve, vignette, fine grain, chromatic edge |

Every effect can also be set by hand (each has an info button in game):

- **Resolution** 0.8x-4x: below 1x = more FPS but softer; above 1x = supersampling, smoother edges, much heavier.
- **Sharpen (CAS)**: crisper edges without the over-sharpened look.
- **Glow / Glow threshold / glow mode**: bright pixels bleed light. The glow goes *around* bright things, not onto
  them, so the moon keeps its craters and white sections don't turn into a flat sheet. Anti-flash is always on: when
  a big part of the screen gets bright, glow backs off.
- **Exposure**, **Vibrance**, **Atmosphere** (tints toward the section's own colours), **Highlight rolloff**.
- **Dynamic trail**: your trail grows and glows with speed.
- **Motion blur**, **Ghost trail**: blur / fading copies of fast things.
- **Film look**, **Split tone**, **Hue pop** + **Pop colour**: colour grading; hue pop boosts one colour family.
- **Clarity**: local contrast for surface texture.
- **Beat pulse**: glow swells with the music.
- **White soften**: big white areas get a little less bright with soft edges; small white things (text, outlines) are left alone.
- **Focus blur** + **Focus shape** (Lens = sharp oval around the player, Bands = sharp middle strip) + **Sharp band** (size).
- **Wide halo**, **Lens flare**, **Lens streaks**, **God rays**, **Star glints**, **Lens dirt**.
- **Vignette**, **Letterbox**, **Film grain**, **Chromatic edge**, **Smooth upscale**.
- **A/B split**: effects only left of a line, to compare with and without while playing.
- **Better triggers**: colour and pulse trigger fades blend through natural colours instead of going grey in the
  middle (same start, end and timing), and lens circles get soft edges. Never touches gameplay.

### Gradients
Gradient colours for your **icon trail**, **ship fire**, **wave trail**, the **level progress bar** and the
progress bars on level pages. Drag stops, tap the bar to add one (up to 8). **Still** paints the gradient head to
tail; **Scrolling** makes the colours flow along the trail (with a speed).

### FPS Optimizer
- **Target FPS** (30 to 9600).
- **Autopilot**: every second in a level it measures your real FPS. Too slow: it drops supersampling, then fades the
  Graphics effects, then lowers resolution, then turns particles off. With 3 s of headroom it gives them back.
  **Up to 200%**: on strong GPUs it supersamples while there's headroom.
- **No particles**, **Low detail** (every level loads as if its Low Detail box were ticked; your saved choice is
  untouched), **No shaders** (skips shader-trigger effects).
- **Draw every Nth frame**: the game still updates every frame, only drawing is skipped.

## Settings (Geode mod settings)

- **Safe Mode**: one switch that pauses everything a list or record could object to (all Graphics effects,
  gradients, White Cap, spotlight, colour spoof, chance events, keep running when minimised).
- **Smooth level start**: fixes the icon flashing its normal colours, freezing or spawning off when a level loads.
- **Use Image Icon**: on/off for Image Colour.
- **Keep running / Mute when minimised**.
- **White Cap**: caps the brightest colours (flashes, pulses) at a comfortable level, for light sensitivity.
- **Focused Brightness (spotlight)**: dims the screen edges around your icon, with radius, darkness and look-ahead.
- **Per-gamemode colours**: separate primary / secondary / glow for each gamemode.
- **Level P1/P2 colour spoof**: changes the colours the level uses for P1/P2-coloured objects (custom, or synced
  to your gamemode colours at every portal).
- **Batch song download**: type song IDs, they download in the background.
- **Random page / Level roulette** buttons on level searches (random pages never repeat in a session).

## Tips

- **Start with Light.** It's nearly free and makes most levels look cleaner. Go up to Recommended / Ultra / Cinematic
  only if you have FPS to spare.
- **Cinematic is heavy.** In a test run of one level, Off ran at about 104 FPS, Light 76, Ultra 62 and an early
  Cinematic at 2x resolution about 32. Cinematic now uses 1.5x; drop Resolution to 1x if it's still too slow.
- **Use A/B split** to see what an effect really does before keeping it.
- **Turn on Safe Mode before recording a run for a list.** Also turn off Focus blur, Letterbox and heavy blur on
  hard levels: they soften or hide gameplay near the screen edges.
- **Low FPS?** Turn on Autopilot with your monitor's refresh rate as the target. If lowering resolution doesn't help,
  your PC is CPU-bound and Autopilot puts it back to 100% by itself. Leave *Draw every Nth frame* at 1: in testing, 2
  made frame times worse.
- **Light sensitive?** Turn on White Cap (Beat pulse switches itself off with it).
- **Texture packs:** the pack at the top of the list wins.
- **Better triggers** changes the in-between colours of creators' fades, so it's opt-in.

## Note on how this was made

Most of this code was written with an AI coding assistant. It is **not** on the Geode Index and won't be submitted
there (the Index doesn't accept mostly AI-written mods). Use at your own risk and back up your save first.

## Build

Needs the Geode SDK (`GEODE_SDK` environment variable), the Geode CLI on `PATH`, Visual Studio 2022 Build Tools and
LLVM (clang-cl). Run `build.bat`; the `.geode` ends up in `build/`. `set INSTALL=1` first to also install it.

`tools/`: `fx-render.py` renders the real post-effect shaders on screenshots (Python, glfw, PyOpenGL, numpy, Pillow),
`glsl-check.py` compile-checks the shaders, `lchtest.cpp` tests the trigger colour maths.
