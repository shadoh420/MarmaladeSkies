#version 120
// 02_milkdrop_fluid_warp.frag (v0.3 HDR)
// MilkDrop 2-inspired 16-bit HDR curl-fluid advection + chromatic trails + laser ribbons
// + orbiting plasma emitters. Monotonic audio clocks prevent any backwards phase snap.
// Projected via conformal stereographic dome (or cube/screen) with ACES tonemapping.

uniform float iTime;
uniform float iTimeDelta;
uniform vec2 iResolution;
uniform sampler2D iChannel0;
uniform sampler2D uPrevFrame;
uniform float uBass, uMid, uTreble, uEnergy, uBeat;
uniform float uBassTime, uMidTime, uTrebleTime, uBeatTime;

varying vec2 vUv;

vec3 hsv2rgb(vec3 c) {
    vec4 K = vec4(1.0, 2.0 / 3.0, 1.0 / 3.0, 3.0);
    vec3 p = abs(fract(c.xxx + K.xyz) * 6.0 - K.www);
    return c.z * mix(K.xxx, clamp(p - K.xxx, 0.0, 1.0), c.y);
}

mat2 rot2(float a) {
    float c = cos(a), s = sin(a);
    return mat2(c, -s, s, c);
}

vec2 curlFlow(vec2 p, float t) {
    float a = sin(p.x * 7.5 + t * 0.65) * cos(p.y * 7.5 - t * 0.55);
    float b = cos(p.x * 13.0 - t * 0.85) * sin(p.y * 13.0 + t * 0.75);
    return vec2(
        cos(p.y * 7.5 - t * 0.55) * sin(p.x * 7.5 + t * 0.65) - 0.45 * b,
        -sin(p.y * 7.5 - t * 0.55) * cos(p.x * 7.5 + t * 0.65) + 0.45 * a
    );
}

void main() {
    float dt = clamp(iTimeDelta, 0.001, 0.05);
    float step60 = dt * 60.0;
    vec2 px = 1.0 / max(iResolution, vec2(256.0));
    vec2 p = vUv - 0.5;
    float r = length(p);
    float a = atan(p.y, p.x);

    // 1. MilkDrop warp: smooth outward zoom + gentle swirl + curl fluid advection
    float zoom = 1.0 - (0.010 + uBass * 0.022 + uBeat * 0.026) * step60;
    float swirl = (0.0065 * sin(uMidTime * 0.22) + 0.012 * (uMid - uBass) * exp(-r * 3.0)) * step60;
    vec2 wp = rot2(swirl) * (p * zoom);
    wp += curlFlow(p, uMidTime) * (0.0014 + uMid * 0.0026 + uBeat * 0.0020) * step60;

    // 2. Chromatic advection + crisp unsharp-mask (16-bit HDR preserves buttery smooth fades!)
    vec2 prevUv = wp + 0.5;
    vec2 radialDir = p / max(r, 0.001);
    vec2 chroma = radialDir * (0.0012 + uBeat * 0.0030 + uTreble * 0.0012);

    vec3 centerCol;
    centerCol.r = texture2D(uPrevFrame, prevUv + chroma).r;
    centerCol.g = texture2D(uPrevFrame, prevUv).g;
    centerCol.b = texture2D(uPrevFrame, prevUv - chroma).b;

    vec3 blur = 0.25 * (
        texture2D(uPrevFrame, prevUv + vec2(px.x, 0.0)).rgb +
        texture2D(uPrevFrame, prevUv - vec2(px.x, 0.0)).rgb +
        texture2D(uPrevFrame, prevUv + vec2(0.0, px.y)).rgb +
        texture2D(uPrevFrame, prevUv - vec2(0.0, px.y)).rgb
    );
    vec3 prev = max(centerCol * 1.22 - blur * 0.22, vec3(0.0));

    // Smooth HDR decay (zero 8-bit dark banding in GL_RGBA16F!)
    float decay = pow(0.952, step60);
    vec3 col = prev * decay;

    // 3. 12-fold symmetric FFT sunburst laser ribbon
    float sector = 3.14159265 / 6.0;
    float foldA = abs(mod(a + 3.14159265 + uMidTime * 0.12, sector) - sector * 0.5) / (sector * 0.5);
    float spec = texture2D(iChannel0, vec2(clamp(foldA * 0.72, 0.01, 0.85), 0.25)).r;
    float wave = (texture2D(iChannel0, vec2(clamp(foldA, 0.01, 0.99), 0.75)).r - 0.5) * 2.0;

    float r1 = 0.15 + 0.095 * spec + 0.055 * wave * (0.6 + uEnergy) + 0.025 * sin(a * 6.0 + uBassTime * 1.1);
    float d1 = abs(r - r1);
    float laser1 = 0.0015 / (d1 + 0.0011);
    vec3 c1 = hsv2rgb(vec3(fract(uMidTime * 0.035 + 0.18 * cos(a * 2.0)), 0.88, 1.0));
    col += mix(c1, vec3(1.0), clamp(laser1 * 0.22, 0.0, 0.75)) * laser1 * (0.14 + uBass * 0.24 + uBeat * 0.28);

    // 4. Outer treble filigree ring
    float r2 = 0.32 + 0.045 * cos(a * 12.0 - uTrebleTime * 1.3) + 0.055 * uTreble;
    float d2 = abs(r - r2);
    float laser2 = 0.0010 / (d2 + 0.0014);
    vec3 c2 = hsv2rgb(vec3(fract(uMidTime * 0.035 + 0.52 + 0.14 * sin(a * 3.0)), 0.9, 1.0));
    col += c2 * laser2 * (0.07 + uTreble * 0.34 + uMid * 0.14);

    // 5. Orbiting HDR plasma emitters painting fluid ink ribbons
    for (int i = 0; i < 4; i++) {
        float fi = float(i);
        float orbAng = uBassTime * (0.55 + fi * 0.18) + fi * 1.5707963;
        float orbR = 0.12 + 0.13 * sin(uMidTime * (0.45 + fi * 0.14));
        vec2 orbPos = vec2(cos(orbAng), sin(orbAng)) * orbR;
        float dOrb = length(p - orbPos);
        float glow = 0.00042 / (dOrb * dOrb + 0.00032);
        vec3 oc = hsv2rgb(vec3(fract(uMidTime * 0.05 + fi * 0.25), 0.85, 1.0));
        col += mix(oc, vec3(1.0), 0.35) * glow * (0.08 + uEnergy * 0.18 + uBeat * 0.25);
    }

    // 6. Beat-triggered expanding shockwave (monotonically advancing via uBeatTime)
    float pulse = fract(uBeatTime * 0.32);
    float shock = 0.0013 / (abs(r - pulse * 0.48) + 0.0022) * (1.0 - pulse) * (0.25 + uBeat * 1.2);
    col += vec3(0.85, 0.95, 1.0) * shock * 0.18;

    // Keep HDR headroom bounded cleanly before ACES tonemapping in the projection pass
    col = min(col, vec3(4.5));

    gl_FragColor = vec4(col, 1.0);
}
