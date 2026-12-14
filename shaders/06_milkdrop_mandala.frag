#version 120
// 06_milkdrop_mandala.frag (v0.3 HDR)
// 1024x1024 16-bit HDR MilkDrop-style 8-fold Sacred Geometry & Liquid Glass Mandala.
// Uses monotonic audio clocks (uBassTime/uMidTime/uTrebleTime) for liquid motion.

uniform float iTime;
uniform float iTimeDelta;
uniform vec2 iResolution;
uniform sampler2D iChannel0;
uniform sampler2D uPrevFrame;
uniform float uBass, uMid, uTreble, uEnergy, uBeat;
uniform float uBassTime, uMidTime, uTrebleTime, uBeatTime;

varying vec2 vUv;

mat2 rot2(float a) {
    float c = cos(a), s = sin(a);
    return mat2(c, -s, s, c);
}

vec3 palette(float t) {
    vec3 a = vec3(0.48, 0.42, 0.52);
    vec3 b = vec3(0.50, 0.46, 0.48);
    vec3 c = vec3(1.0, 1.0, 1.0);
    vec3 d = vec3(0.12, 0.42, 0.78);
    return a + b * cos(6.2831853 * (c * t + d));
}

void main() {
    float dt = clamp(iTimeDelta, 0.001, 0.05);
    float step60 = dt * 60.0;
    vec2 p = vUv - 0.5;
    float r = length(p);
    float a = atan(p.y, p.x);

    // 1. Liquid glass radial refraction warp
    float breath = 0.011 + 0.016 * uBass + 0.022 * uBeat;
    float zoom = 1.0 - breath * step60;
    float spin = (0.0055 * cos(uMidTime * 0.24) + 0.010 * (uTreble - uBass)) * step60;

    float ripple = sin(a * 8.0 - uMidTime * 1.4) * (0.0016 + uMid * 0.0026) * step60;
    vec2 wp = rot2(spin) * (p * zoom) + normalize(p + vec2(1e-4)) * ripple;

    // Chromatic prismatic HDR feedback trail
    vec2 prevUv = wp + 0.5;
    vec2 tangent = vec2(-p.y, p.x) / max(r, 0.001);
    vec2 disp = tangent * (0.0011 + uBeat * 0.0028);
    vec3 prev;
    prev.r = texture2D(uPrevFrame, prevUv + disp).r;
    prev.g = texture2D(uPrevFrame, prevUv).g;
    prev.b = texture2D(uPrevFrame, prevUv - disp).b;

    vec3 col = prev * pow(0.950, step60);

    // 2. 8-fold mirrored sacred geometry domain
    float sec = 3.14159265 / 4.0;
    float ka = abs(mod(a + 3.14159265 + uMidTime * 0.10, sec) - sec * 0.5);
    vec2 kp = vec2(cos(ka), sin(ka)) * r;

    float freqU = clamp(r * 1.45, 0.01, 0.85);
    float spec = texture2D(iChannel0, vec2(freqU, 0.25)).r;
    float wave = (texture2D(iChannel0, vec2(clamp(ka / (sec * 0.5), 0.01, 0.99), 0.75)).r - 0.5) * 2.0;

    // Interlocking Flower-of-Life circles orbiting smoothly via uBassTime
    float petals = 0.0;
    for (int i = 0; i < 3; i++) {
        float fi = float(i);
        float cDist = 0.10 + fi * 0.09 + 0.032 * sin(uBassTime * (0.55 + fi * 0.22));
        vec2 center = vec2(cDist, 0.0);
        float rad = 0.075 + 0.03 * fi + spec * 0.042 + uBeat * 0.022;
        float dCirc = abs(length(kp - center) - rad);
        petals += 0.0009 / (dCirc + 0.0011);
    }

    vec2 sp = rot2(uMidTime * 0.14) * kp;
    float dStar = abs(abs(sp.x) * 0.7071 + abs(sp.y) * 0.7071 - (0.19 + uBass * 0.055 + wave * 0.022));
    float starGlow = 0.00115 / (dStar + 0.0014);

    float dSpoke = abs(kp.y - wave * 0.024 * r * 3.0);
    float spokeGlow = (0.00068 / (dSpoke + 0.0012)) * smoothstep(0.45, 0.04, r) * (0.25 + uTreble * 1.4);

    vec3 cA = palette(uMidTime * 0.04 + r * 1.3);
    vec3 cB = palette(uMidTime * 0.04 + 0.45 - r * 0.9);

    col += mix(cA, vec3(1.0), 0.3) * petals * (0.068 + uEnergy * 0.12 + uBeat * 0.11);
    col += mix(cB, vec3(1.0), 0.4) * starGlow * (0.10 + uBass * 0.19 + uBeat * 0.25);
    col += cB * spokeGlow * 0.16;

    float heart = 0.0014 / (r * r + 0.0012) * (0.06 + uBeat * 0.28);
    col += mix(cA, vec3(1.0), 0.65) * heart;

    col = min(col, vec3(4.5));
    gl_FragColor = vec4(col, 1.0);
}
