# MarmaladeSkies

Audio-reactive GLSL sky plugin for Starsiege: Tribes 1.40 (AfterHope 1.41 `Tribes.exe`, OpenGL only).

The plugin reads system audio from Windows through WASAPI loopback. Music from Spotify, a web browser, or any player drives the sky. On Windows 10 21H2 and Windows 11, the plugin excludes audio from `Tribes.exe` by default.

[![MarmaladeSkies showcase](https://img.youtube.com/vi/qJawWEWzt8I/maxresdefault.jpg)](https://youtu.be/qJawWEWzt8I)

## Install

1. Get `MarmaladeSkies.dll` and the `shaders` folder from [Releases](https://github.com/shadoh420/MarmaladeSkies/releases), or build the DLL with `build.cmd`.
2. Copy `MarmaladeSkies.dll` to your Tribes `plugins\` folder.
3. Copy the files in `shaders\` (and the `legacy\` folder) to `plugins\MarmaladeSkies\`.
4. Start Tribes 1.40 in OpenGL mode and play music in any app.

## Shaders

Main shaders in `plugins\MarmaladeSkies\`:

- `01_fractal_cathedral.frag` — 3D fractal tunnel
- `02_milkdrop_fluid_warp.frag` — 2D fluid warp feedback
- `03_galactic_supernova.frag` — 3D galaxy, accretion disk, and stars
- `04_cyber_warp_grid.frag` — 3D neon grid
- `05_electric_storm.frag` — 3D storm clouds and lightning
- `06_milkdrop_mandala.frag` — 2D sacred geometry feedback
- `07_solar_corona.frag` — 3D solar plasma loops
- `08_shadertoy_starnest.frag` — 3D starfield (Shadertoy format)

Six older shaders are in `plugins\MarmaladeSkies\legacy\`. The plugin loads them as `legacy/<name>`.

## Console commands

| Command | Effect |
|---|---|
| `MarmaladeSkies::Enable();` / `Disable();` / `Toggle();` | Turn the sky on or off. |
| `MarmaladeSkies::Next();` / `Prev();` / `Random();` | Change the active shader. |
| `MarmaladeSkies::AutoCycle(sec);` | Change shaders every `sec` seconds (`0` = off). |
| `MarmaladeSkies::SetFade(sec);` | Set crossfade time in seconds (default `2.0`). |
| `MarmaladeSkies::List();` | List all loaded shaders. |
| `MarmaladeSkies::SetShader(nameOrIndex);` | Select a shader by index or partial name. |
| `MarmaladeSkies::Reload();` | Reload `.frag` files from `plugins\MarmaladeSkies\`. |
| `MarmaladeSkies::SetHorizonBlend(0..1);` | Blend the sky into map fog at the horizon (default `0.35`). |
| `MarmaladeSkies::SetHaze(r, g, b);` / `ResetHaze();` | Set or reset the map fog color (`0..255`). |
| `MarmaladeSkies::SetAlpha(0..1);` | Set sky opacity. |
| `MarmaladeSkies::SetBlend(0\|1);` | `0` = normal, `1` = additive. |
| `MarmaladeSkies::SetGain(f);` / `SetSpeed(f);` | Set audio gain or animation speed (default `1.0`). |
| `MarmaladeSkies::SetProjection(0\|1\|2);` | For feedback and 2D Shadertoy shaders: `0` = 3D dome, `1` = 3D cube, `2` = screen. |
| `MarmaladeSkies::ExcludeGameAudio(0\|1);` | Exclude `Tribes.exe` audio (`1` = on, default). |
| `MarmaladeSkies::Info();` | Show OpenGL version, FBO format, audio status, and current shader. |

## Custom shaders

Put `.frag` files in `plugins\MarmaladeSkies\` and run `MarmaladeSkies::Reload();`.

The plugin supports standard GLSL (`void main()`) and Shadertoy (`void mainImage(out vec4 fragColor, in vec2 fragCoord)`). Shadertoy shaders that do not read `vRay` project onto the 3D sky dome automatically. Available inputs:

- `vRay` (`vec3`) — world-space camera ray (`+Z` is up)
- `vUv` (`vec2`), `vNdc` (`vec2`) — screen or FBO coordinates
- `iTime`, `iTimeDelta`, `iFrame`, `iResolution`, `iMouse`, `iDate`, `iSampleRate`
- `iChannel0` (`sampler2D`) — `512x2` audio texture (`y=0.25` FFT, `y=0.75` waveform)
- `uBass`, `uMid`, `uTreble`, `uEnergy`, `uBeat` — audio levels (`0..1`)
- `uBassTime`, `uMidTime`, `uTrebleTime`, `uBeatTime` — audio-driven clocks that move only forward
- `uHazeColor` (`vec3`), `uHorizonBlend` (`float`), `uAlpha` (`float`)
- `uPrevFrame` (`sampler2D`) — optional; enables `1024x1024` HDR feedback mode

## Build

Run `build.cmd` with Visual Studio C++ x86 tools installed.

## License

MIT, see [LICENSE](LICENSE).
