# MarmaladeSkies

Audio-reactive 3D GLSL sky visualizer plugin for **Starsiege: Tribes 1.40** (AfterHope 1.41 `Tribes.exe`, OpenGL renderer).

Works with **any** music playing on Windows (Spotify, YouTube in a browser, Foobar, Winamp, etc.) via WASAPI loopback—no in-game audio player required. On Windows 10 21H2+ / Windows 11, `Tribes.exe`'s own sound effects are excluded by default so the sky dances to your music rather than spinfusor blasts (toggleable).

## Install

1. Build `MarmaladeSkies.dll` with `build.cmd` (or grab a prebuilt DLL from Releases) and copy it into your Tribes `plugins\` folder.
2. Copy the contents of `shaders\` (including the `legacy\` subfolder) into `plugins\MarmaladeSkies\`.
3. Launch Tribes 1.40 (OpenGL renderer) and play music in any app.

## Features

- **Real-time WASAPI loopback + 1024-point FFT** with auto-gain control, beat detection, and monotonic audio-integrated clocks (`uBassTime`, `uMidTime`, `uTrebleTime`, `uBeatTime`) so beats surge animations smoothly forward instead of snapping backwards.
- **Exact 3D camera rays** reconstructed from `TS::Camera` so 360° sky shaders track yaw, pitch, roll, and sniper zoom seamlessly.
- **16-bit half-float HDR feedback FBOs** (`1024×1024 GL_RGBA16F`, automatic `GL_RGBA8` fallback) for MilkDrop-style warp/trail shaders (`uPrevFrame`), projected via conformal stereographic 3D dome, 3D kaleidoscope cube, or screen-space backdrop with ACES filmic tonemapping.
- **Horizon fog harmony**: reads Tribes' live map fog/haze color (`uHazeColor`) so skies blend naturally into distant hills, plus `MarmaladeSkies::SetHaze(r, g, b)` to darken daytime map fog to match dark neon/space skies.
- **Smooth preset crossfading** (default 2.0s) across 3D, Shadertoy, and feedback shaders.
- **Direct Shadertoy compatibility**: drop any `void mainImage(out vec4 fragColor, in vec2 fragCoord)` audio shader into `plugins\MarmaladeSkies\` and hot-reload live with `MarmaladeSkies::Reload();`.
- **Safe OpenGL integration**: hooks `Sky::render` cleanly (compatible with stock skies, night maps / `StarFix140`, and `xSky`), uses reserved high-range texture IDs so it never collides with Tribes' HUD texture cache, and preserves your active shader across Alt-Tab.

## Included Shaders

### Flagship Shaders (`plugins\MarmaladeSkies\`)
- `01_fractal_cathedral.frag` — 3D raymarched infinite kaleidoscopic fractal cathedral (KIFS)
- `02_milkdrop_fluid_warp.frag` — 16-bit HDR MilkDrop-style curl-fluid advection, chromatic laser ribbons & orbiting plasma emitters (feedback)
- `03_galactic_supernova.frag` — 360° volumetric spiral galaxy, black hole accretion disk, polar jets & 3-layer starfield
- `04_cyber_warp_grid.frag` — 3D raymarched infinite Tron/Rez quantum lattice with racing FFT data streams
- `05_electric_storm.frag` — 3D volumetric storm clouds with internal sheet lightning & branching fractal lightning bolts
- `06_milkdrop_mandala.frag` — 16-bit HDR MilkDrop-style 8-fold sacred geometry & liquid-glass mandala (feedback)
- `07_solar_corona.frag` — 3D volumetric solar magnetic plasma loops & coronal flares
- `08_shadertoy_starnest.frag` — Volumetric fractal star-nest written in native Shadertoy `mainImage` format

### Legacy Shaders (`plugins\MarmaladeSkies\legacy\`)
Loaded automatically after the main shaders as `legacy/<name>`:
- `legacy/01_milkdrop_vortex`
- `legacy/02_aurora_cosmos`
- `legacy/03_synthwave_horizon`
- `legacy/04_hyperspace_tunnel`
- `legacy/05_milkdrop_kaleido`
- `legacy/06_spectrum_rings`

## Console Commands

| Command | Effect |
|---|---|
| `MarmaladeSkies::Enable();` / `Disable();` / `Toggle();` | Turn the visualizer sky on or off |
| `MarmaladeSkies::Next();` / `Prev();` / `Random();` | Switch shaders (with smooth crossfade) |
| `MarmaladeSkies::AutoCycle(seconds);` | Auto-cycle shaders every N seconds (`0` = off) |
| `MarmaladeSkies::SetFade(seconds);` | Crossfade duration in seconds (default `2.0`, `0` = instant) |
| `MarmaladeSkies::List();` | List all loaded shaders (main + legacy) and index numbers |
| `MarmaladeSkies::SetShader(nameOrIndex);` | Jump to a shader by index or partial name (e.g. `MarmaladeSkies::SetShader("starnest");`) |
| `MarmaladeSkies::Reload();` | Hot-reload all `.frag` files from `plugins\MarmaladeSkies\` |
| `MarmaladeSkies::SetHorizonBlend(0.0..1.0);` | Strength of smooth horizon blend into Tribes map fog (default `0.35`, `0` = off) |
| `MarmaladeSkies::SetHaze(r, g, b);` / `ResetHaze();` | Override map fog/haze color (`0..255`, e.g. `MarmaladeSkies::SetHaze(12, 10, 28);`) |
| `MarmaladeSkies::SetAlpha(0.0..1.0);` | Opacity (e.g. `0.6` blends over the stock sky or `xSky`) |
| `MarmaladeSkies::SetBlend(0\|1);` | `0` = normal/opaque, `1` = additive glow over the stock sky |
| `MarmaladeSkies::SetGain(float);` | Audio reactivity multiplier (default `1.0`) |
| `MarmaladeSkies::SetSpeed(float);` | Animation speed multiplier (default `1.0`) |
| `MarmaladeSkies::SetProjection(0\|1\|2);` | For feedback (`uPrevFrame`) shaders: `0` = conformal 3D dome, `1` = 3D kaleidoscope cube, `2` = screen-space |
| `MarmaladeSkies::ExcludeGameAudio(0\|1);` | Exclude `Tribes.exe` SFX from audio capture (default `1`, Win10 21H2+/Win11) |
| `MarmaladeSkies::Info();` | Show OpenGL version, FBO format, audio loopback mode, live levels, and current shader |

## Writing Custom Shaders

Drop any `.frag` file into `plugins\MarmaladeSkies\` and run `MarmaladeSkies::Reload();`.

Both native **Shadertoy** (`void mainImage(out vec4 fragColor, in vec2 fragCoord)`) and classic GLSL (`void main()`) shaders are supported. Available inputs:

- `vRay` (`vec3`) — world-space camera ray direction (`+Z` is up)
- `vUv` (`vec2`), `vNdc` (`vec2`) — `0..1` UV and `-1..1` NDC
- `iTime`, `iTimeDelta`, `iFrame`, `iResolution`, `iMouse`
- `iChannel0` (`sampler2D`) — `512×2` audio texture (`y = 0.25` FFT spectrum, `y = 0.75` waveform)
- `uBass`, `uMid`, `uTreble`, `uEnergy`, `uBeat` — auto-gain-leveled band levels and beat pulse (`0..1`)
- `uBassTime`, `uMidTime`, `uTrebleTime`, `uBeatTime` — monotonic audio-integrated clocks
- `uHazeColor` (`vec3`), `uHorizonBlend` (`float`), `uAlpha` (`float`)
- `uPrevFrame` (`sampler2D`) — optional; declaring this switches the shader into `1024×1024` HDR ping-pong feedback mode

## Build

Run `build.cmd` (requires Visual Studio with C++ x86 tools).

## License

MIT, see [LICENSE](LICENSE).
