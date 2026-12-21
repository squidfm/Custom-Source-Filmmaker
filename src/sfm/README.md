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
3. Run `game\start_sfm.bat`. Options are passed on, e.g. `start_sfm.bat +map ctf_2fort`.

GitHub also builds every pull request; the result is attached to the run as `mod_sfm-windows-x64`.
Unpack it anywhere and run `start_sfm.bat`. Steam has to be running.

## Using it

Type `sfm` in the console for the filmmaker window. Everything in it is also a command:

| Command | |
|---|---|
| `sfm_new [seconds]` | New session on this map |
| `sfm_open <file>` / `sfm_save [name]` | Sessions are saved to `elements/sessions` |
| `sfm_play`, `sfm_seek <seconds>` | |
| `sfm_camera` | Look through the session camera, or fly around |
| `sfm_key_camera` | Key the camera from where you are |
| `sfm_addmodel <models/x.mdl>`, `sfm_addlight` | |
| `sfm_render <name> [fps] [samples] [shutter]` | TGA images in `renders/<name>`; samples > 1 gives motion blur |

Launch option `-sfm_maxshadowedlights N` sets how many lights can cast shadows at once (default 32).

## What works, and what doesn't yet

The session part is covered by tests. The engine part compiles and loads but **has not been run in
the engine yet**. Check first: lights and their shadows, and whether the camera's field of view matches
the original SFM.

Plays: shots, cameras, models (bones, flexes, eyes, skins, bodygroups), projected lights with
shadows, sounds, expressions and connections between controls.

Not yet, reported in the console when a session uses them:

- Rig constraints (IK, point, orient, parent, aim)
- Graph editor tangents. Curves with tangents play as plain curves.
- Particle systems, sprites and material overlays
- Volumetric lights, ambient occlusion, depth of field

There is no graph editor, motion editor or animation set editor yet, and no undo.

## Tests

    cd src/sfm/tests
    g++ -std=c++11 -g -fsanitize=address,undefined ../*.cpp sfm_tests.cpp -o sfm_tests && ./sfm_tests

`sfm_tests write out.dmx` writes a sample session. The original SFM's `dmxconvert.exe` reads it, and
`sfm_tests compare a.dmx b.dmx` checks that nothing changed on the way through.
