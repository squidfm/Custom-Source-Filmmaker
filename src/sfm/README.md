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
| Animation Set Editor | Everything in the shot, grouped; presets, left/right balance, sliders. **+** opens the model browser or adds a camera or light. In front of the names: an eye for visible, an arrow for selectable in a viewport, a box to lock a transform where it is. Drag a transform onto another one to lock it to that. |
| Timeline | Clip editor (F2), motion editor (F3), graph editor (F4). |
| Element Viewer | The session as it is stored. Double-click a value to change it, right-click to add one. |
| Console | |

Right-clicking an object, in a viewport or in the animation set editor, brings up what can be done with it: override
materials, import a sequence of the model or an SMD or DMX animation, run a rig script, show it in the element viewer.

| Key | |
|---|---|
| Drag in a viewport, with W A S D Z X | Look around and fly. Shift faster, Ctrl slower |
| Mouse wheel | Field of view. With Ctrl: fly speed |
| Left, Right | Previous, next frame |
| Up, Down | Previous, next cut |
| M | Keys at the playhead for everything selected |
| B | Split the shot at the playhead (clip editor) |
| Q, T, R | Select, move, rotate |

Tabs can be dragged between docks, and *Windows* has two ready layouts. *Help > Controls* lists mouse and keys.
Sessions are saved in `mod_sfm/elements/sessions`, exported images in `mod_sfm/renders`. For more content put
folders or VPKs into `mod_sfm/custom`.

Everything the menus do is also a command, `sfm_ui <command>`. For scripts there are `sfm_new <map> [seconds]`,
`sfm_open`, `sfm_save`, `sfm_play`, `sfm_seek`, `sfm_addmodel` and `sfm_render <name> [w] [h] [fps] [samples] [shutter]`.

Launch options: `-sfm_maxshadowedlights N` (default 32), `-sfm_shadowres N` (default 2048), `-w` and `-h`.
Picture quality settings are in `mod_sfm/cfg/sfm.cfg`.

## Not there yet

- Recording gameplay (the record button is switched off)
- Twist constraints of rigs, and IK over more than two bones
- Graph editor tangents. Curves with tangents play as plain curves.
- Particle systems, sprites and material overlays
- Volumetric lights. Ambient occlusion: its sliders are there and are saved, but it isn't drawn
- Depth of field is only in exported images (with 2 or more samples), not in the viewports
- The presets Paste, Drop, Stagger, Hold, Release, Steady, Ramp, Spline and Round
- Moving or trimming sounds in the clip editor, and importing them

What a session uses and this can't play is listed in the console when it's opened.

## Rig scripts

Scripts for the original SFM run as they are. They are looked for in `mod_sfm/scripts/sfm/animset` and, if the original
is installed, in its `usermod`, `workshop` and `platform` folders. Its models and materials are used too;
`sfm_mountsfm 0` turns that off.

- They can only change the session. Files, other programs, the network and windows of their own (PySide) are out of reach.
- If a script fails, everything it did is taken back, and the console says where it stopped.
- `sfm`, `sfmUtils` and `vs` are written anew in `script_api.py`, with the functions that common rigs use. After changing
  it, run `tests/embed.py`.

## Tests

    cd src/sfm/tests
    gcc -c -I../micropython ../micropython/py/*.c ../micropython/shared/runtime/*.c ../micropython/port/*.c
    g++ -std=c++11 -g -fsanitize=address,undefined ../*.cpp sfm_tests.cpp *.o -o sfm_tests && ./sfm_tests

`sfm_tests write out.dmx` writes a sample session. The original SFM's `dmxconvert.exe` reads it, and
`sfm_tests compare a.dmx b.dmx` checks that nothing changed on the way through.
