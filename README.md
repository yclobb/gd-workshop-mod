# Workshop (Geometry Dash mod)

One Geode mod that adds a **Workshop** button to the main menu with a set of tools:

- **Image Colour**: fill your icons with an image (as Col 1 / Col 2 / Glow), with presets.
- **Graphics**: post-effects for levels with presets (Off, Light, Ultra, Cinematic, Vivid, Neon, Dreamy, Film, ...):
  sharpen, glow that stays around bright objects instead of washing them out, anti-flash, white soften, split tone,
  hue pop, focus blur (lens or bands), supersampling 0.8x-4x, and more. The HUD is drawn after the effects.
- **FPS Optimizer**: target FPS, dynamic resolution autopilot, particles / LDM / shader switches.
- **Smoother trigger fades**, **Gradients**, **Button Editor**, **Texture Packs**, **Menu Background**, **Chance Events**.
- Settings: Safe Mode (one switch that turns off anything a list/record might object to), smooth level start fix,
  white cap for light sensitivity, spotlight, per-gamemode colours, P1/P2 colour spoof, batch song download,
  random page / roulette buttons on level search, keep running + mute when minimised.

Platform: **Windows**, Geometry Dash **2.2091**, Geode **6.0.0**.

## Install

1. Install [Geode](https://geode-sdk.org).
2. Download `yclobb.workshop.geode` from the [Releases](../../releases) page.
3. Put it in `Geometry Dash/geode/mods/` (or drag it onto the game with Geode installed) and restart the game.

## Note on how this was made

Most of this code was written with an AI coding assistant. It is **not** on the Geode Index and won't be submitted
there (the Index does not accept mostly AI-written mods). Use it at your own risk; back up your save first.
Graphics effects and Cinematic at high supersampling are GPU-heavy.

## Build

Needs the Geode SDK (`GEODE_SDK` environment variable), the Geode CLI on `PATH`, Visual Studio 2022 Build Tools and
LLVM (clang-cl). Then run `build.bat`; the `.geode` ends up in `build/`. `set INSTALL=1` before it to also install
into your game.

`tools/` holds offline helpers: `fx-render.py` renders the real post-effect shaders on screenshots (Python, glfw,
PyOpenGL, numpy, Pillow), `glsl-check.py` compile-checks the shaders, `lchtest.cpp` tests the trigger colour maths.
