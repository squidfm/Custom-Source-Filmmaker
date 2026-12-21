# Source Filmmaker, 64-bit

A new Source Filmmaker on top of the Source SDK 2013 / TF2 code. It runs inside the
64-bit TF2 engine and opens and saves the same session files as the original.

## Layout

| Where | What |
|---|---|
| `src/sfm/` | Session files and animation. No engine code, has its own tests. |
| `src/game/client/sfm/` | Shows a session in the engine: models, lights, camera, sound, rendering, window. |
| `game/mod_sfm/` | The mod folder. |

Changes to Valve's own files are a few lines inside `#ifdef SFM_DLL` / `[$SFM]`, so the normal
`mod_tf` build is unaffected and new SDK versions can be merged.

## Building (Windows)

Needs what the main README lists: Visual Studio 2022, Python 3.13, Source SDK Base 2013 Multiplayer and TF2.

1. In `src`, run `createsfmproject.bat`.
2. Open `sfm.sln`, pick **Release / win64**, build.
3. Double-click `game\mod_sfm_win64.exe`.

GitHub also builds every pull request; the result is attached to the run as `mod_sfm-windows-x64`.
Unpack it anywhere and run `mod_sfm_win64.exe`. Steam, TF2 and Source SDK Base 2013 Multiplayer have to be installed.

## Using it

It starts straight into the workspace. TF2 only supplies the engine: no menu, no HUD, no server.

| Window | |
|---|---|
| Primary and Secondary Viewport | Each looks through the work camera, the shot camera or any other one. Select, move and rotate objects and bones here. |
| Animation Set Editor | Everything in the shot, grouped; presets, left/right balance, sliders. **+** opens the model browser or adds a camera or light. |
| Timeline | Clip editor (F2), motion editor (F3), graph editor (F4). |
| Element Viewer | The session as it is stored. Double-click a value to change it. |
| Console | |

Tabs can be dragged between docks, and *Windows* has two ready layouts. *Help > Controls* lists mouse and keys.
Sessions are saved in `mod_sfm/elements/sessions`, exported images in `mod_sfm/renders`. For more content put
folders or VPKs into `mod_sfm/custom`.

Everything the menus do is also a command, `sfm_ui <command>`. For scripts there are `sfm_new <map> [seconds]`,
`sfm_open`, `sfm_save`, `sfm_play`, `sfm_seek`, `sfm_addmodel` and `sfm_render <name> [w] [h] [fps] [samples] [shutter]`.

Launch options: `-sfm_maxshadowedlights N` (default 32), `-sfm_shadowres N` (default 2048), `-w` and `-h`.
Picture quality settings are in `mod_sfm/cfg/sfm.cfg`.

## Not there yet

- Recording gameplay (the record button is switched off)
- Rig constraints (IK, point, orient, parent, aim)
- Graph editor tangents. Curves with tangents play as plain curves.
- Particle systems, sprites and material overlays
- Volumetric lights, ambient occlusion, depth of field
- The presets Paste, Drop, Stagger, Hold, Release, Steady, Ramp, Spline and Round
- Moving or trimming sounds in the clip editor, and importing them

What a session uses and this can't play is listed in the console when it's opened.

## Tests

    cd src/sfm/tests
    g++ -std=c++11 -g -fsanitize=address,undefined ../*.cpp sfm_tests.cpp -o sfm_tests && ./sfm_tests

`sfm_tests write out.dmx` writes a sample session. The original SFM's `dmxconvert.exe` reads it, and
`sfm_tests compare a.dmx b.dmx` checks that nothing changed on the way through.
