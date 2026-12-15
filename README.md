# MarmaladeSkies

Audio-reactive GLSL sky plugin for Starsiege: Tribes 1.40 (AfterHope 1.41 `Tribes.exe`, OpenGL only).

The plugin reads system audio from Windows through WASAPI loopback. Music from Spotify, a web browser, or any player drives the sky. The plugin requests game audio exclusion by default. If process loopback is unavailable, it uses system loopback, which includes game sounds. Run `MarmaladeSkies::Info();` to check the active mode.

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
| `MarmaladeSkies::SetGain(f);` / `SetSpeed(f);` | Set audio gain or nonnegative animation speed (default `1.0`). |
| `MarmaladeSkies::SetProjection(0\|1\|2);` | For feedback and 2D Shadertoy shaders: `0` = 3D dome, `1` = 3D cube, `2` = screen. |
| `MarmaladeSkies::ExcludeGameAudio(0\|1);` | Exclude `Tribes.exe` audio (`1` = on, default). |
| `MarmaladeSkies::Save();` / `SavePrefs();` | Save active shader and settings to `plugins\MarmaladeSkies.ini`. |
| `MarmaladeSkies::Load();` / `LoadPrefs();` | Reload `plugins\MarmaladeSkies.ini` + `$pref::MarmaladeSkies::*` overrides live. |
| `MarmaladeSkies::ResetPrefs();` | Reset runtime settings to built-in defaults. |
| `MarmaladeSkies::Info();` | Show OpenGL version, FBO format, audio status, and current shader. |

## Saving preferences & `config\autoexec.cs`

On startup, `MarmaladeSkies` loads `plugins\MarmaladeSkies.ini` (if present) and then overlays any `$pref::MarmaladeSkies::*` variables set in `config\ClientPrefs.cs` or `config\autoexec.cs`:

1. **In-game save:** Pick a shader and settings, then run `MarmaladeSkies::Save();` to persist them to `plugins\MarmaladeSkies.ini`.
2. **`config\autoexec.cs`:** Pin preferences using standard Tribes `$pref::` variables:
   ```cs
   $pref::MarmaladeSkies::Enabled = true;
   $pref::MarmaladeSkies::Shader = "02_milkdrop_fluid_warp"; // name, substring, or 1-based index
   $pref::MarmaladeSkies::AutoCycle = 0;
   $pref::MarmaladeSkies::Fade = 2.0;
   $pref::MarmaladeSkies::HorizonBlend = 0.35;
   // Optional overrides: Alpha, Blend (0|1), Haze ("r g b" or "map"), Gain, Speed, Projection (0|1|2), ExcludeGameAudio
   ```
   After editing `autoexec.cs` in-game, apply live with `exec("autoexec"); MarmaladeSkies::Load();`.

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

Each shader starts at `iFrame == 0` when selected or reloaded, and after context recreation. During a crossfade the outgoing shader keeps advancing on its own frame count.

### Multipass Shadertoy folders (development build)

Each multipass sky lives in its own folder under `plugins\MarmaladeSkies\`. Use a unique folder name like `MySky`. Save each Shadertoy tab as plain text with its original name and a `.txt` extension. Include `Image.txt`, at least one of `Buffer A.txt` through `Buffer D.txt`, and `Common.txt` if the shader uses shared code.

Add `channels.txt` alongside the tabs. For example, this map uses four buffers and an 864×488 render surface.

```text
size 864 488
#     iChannel0 through iChannel3, left to right
A     - D B A
B     A B - K
C     B - - -
D     - C B -
Image A B C D
```

Use the **input thumbnails on each tab** to fill in its four columns. Omit rows for absent buffers. Every referenced buffer needs its own row and source file.

| Symbol | Input |
|---|---|
| `A`, `B`, `C`, `D` | That buffer's RGBA32F texture, linearly filtered with clamped edges |
| `M` | MarmaladeSkies audio texture (512×2) |
| `K` | Idle keyboard texture (256×3, no keys pressed) |
| `-` | Unused input, sampled as zero |

Passes run in A–D order, then Image. Earlier buffers supply this frame's result. A pass reading itself or a later buffer sees the previous frame, starting from zero. All passes share one frame number. During a crossfade each sky keeps its own history.

Run `MarmaladeSkies::Reload();`, then `MarmaladeSkies::SetShader("MySky");`. Use `MarmaladeSkies::SetProjection(2);` for the original screen layout or `SetProjection(0);` for the sky dome. `MarmaladeSkies::Info();` reports the pass count, render size and frame number.

Optional lines in `channels.txt` control animation and camera behavior.

- `refresh 30` caps the buffer and Image passes at 30 updates per second (allowed range 1–240). The renderer projects the last complete Image every game frame. The buffer frame counter advances only on updates, and `iTimeDelta` includes the intervening time. Omit this line to update every game frame.
- `world 16` places the center of a spherical shader 16 degrees above the horizon along your heading when it first draws. This overrides `SetProjection` for that shader. Turning and zooming use the live camera. Reselecting after a switch, reloading, or recreating the GL context sets a fresh heading. Use an elevation strictly between −90 and 90 degrees.
- `loop 240` plays 240 pre-rendered Image frames. With `refresh 30` this gives an eight-second loop at normal speed. Camera projection and `Display.glsl` still run every game frame. The recorded passes cannot react to live inputs. Omit `loop` to run them live.

World mode requires a shader that generates rays. Add `Sky.glsl` in the same folder. Include the literal line `#include "Common.txt"` once in this file. The loader substitutes the Common tab there. For the built-in projection, use a 2:1 surface and adapt the shader's ray construction to call `msSkyRay(uv)` with normalized texture coordinates. It returns a unit direction with forward along −Z and up along +Y. Use the same mapping for ray prepasses and final shading.

For fine detail outside a cached region, a world preset can provide `Display.glsl`. Define `vec3 msDisplay(vec3 ray, sampler2D skyImage)` to return RGB for each screen pixel. The function receives a live unit direction in the same local basis and the completed Image texture. It runs every game frame, even when `refresh` limits buffer updates. Use `iResolution.xy` for the viewport size and `iChannelResolution[0].xy` for the cached image size. If `Sky.glsl` uses a custom mapping, invert it here. The renderer applies haze and opacity afterward.

This path requires GLSL 4.20 compatibility and RGBA32F framebuffer support. Each dimension can be 1–2048 pixels. Large shaders compile on load and reload, and rendering costs depend on the chosen size. Mouse input stays idle. External images, cubemaps, video, mipmaps and per-channel sampler options are unsupported. Existing single-file shaders keep their original inputs.

### Pre-rendering an expensive sky

Add both `refresh` and `loop` to the source folder's channel map. From the project root, run `build.cmd multipass "path\to\MySky" bake`. This warms up the graph for one second, blends the end into the beginning for up to half a second, and writes or replaces `Image.rgba` beside the tabs. Rebuild it after changing the source, size, rate or frame count. Copy the generated file with the folder. Missing or incorrectly sized files cause the loader to skip that sky.

Each frame uses four bytes per pixel (RGBA8, bottom row first). Use at least two frames and keep the file below 2 GiB. At 864×488, 240 frames take about 386 MiB. Playback reads one frame on each animation update and skips missed frames. Slow storage can affect frame pacing.

## Build

Run `build.cmd` with Visual Studio C++ x86 tools installed.

Run `build.cmd multipass` to build the development DLL under `Release\multipass\` and run the hidden OpenGL tests. To exercise an additional shader folder, run `build.cmd multipass "path\to\MySky"` from the project root. For a live graph the test reads float outputs on frames 0, 1 and 7 and expects visible Image color by frame 7. For a loop it checks texture uploads, cached frames, skipping and wrapping.

Run `build.cmd check` from a checkout with the 14 bundled shaders to build into `Release\MarmaladeSkies.dll` and run the audio and hidden OpenGL compatibility checks. The optional `Release\audio_check.exe --device` exercises live WASAPI startup, simulated endpoint notification, and rapid restarts without changing Windows audio settings.

## License

MIT, see [LICENSE](LICENSE).
