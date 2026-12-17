#version 120
// 3D Outrun / Synthwave sky with pulsing retro sun and 360-degree horizon FFT equalizer.

uniform float iTime;
uniform sampler2D iChannel0;
uniform float uBass, uMid, uTreble, uEnergy, uBeat, uBassTime, uAlpha;

varying vec3 vRay;

float hash21(vec2 p) {
    p = fract(p * vec2(127.1, 311.7));
    p += dot(p, p + 19.19);
    return fract(p.x * p.y);
}

// 0 below the edge, 1 above it, with a transition one pixel wide. `px` is the change of x
// per pixel, taken before any branch because derivatives are undefined inside one.
float edge(float x, float px) {
    return clamp(x / max(px, 1e-6) + 0.5, 0.0, 1.0);
}

void main() {
    vec3 d = normalize(vRay);
    float pixel = length(fwidth(d)); // size of one pixel in radians
    float az = atan(d.y, d.x);
    float el = asin(clamp(d.z, -1.0, 1.0));

    // Synthwave sky gradient: hot magenta horizon -> royal purple -> deep indigo zenith
    float z = clamp(d.z, 0.0, 1.0);
    vec3 horizonCol = mix(vec3(0.95, 0.15, 0.55), vec3(1.0, 0.45, 0.15), uBass * 0.5);
    vec3 midCol = vec3(0.24, 0.04, 0.38);
    vec3 topCol = vec3(0.02, 0.01, 0.08);
    vec3 col = mix(horizonCol * 0.42, midCol, smoothstep(0.0, 0.28, z));
    col = mix(col, topCol, smoothstep(0.22, 0.78, z));

    // Below horizon: neon perspective grid. Where the lines get thinner than a pixel they
    // fade to their average brightness instead of breaking up.
    vec2 g = d.xy / (max(-d.z, 0.0) + 0.08);
    g.y += mod(iTime * 0.5 + uBassTime * 0.35, 1.0 / 1.4);
    vec2 gpx = fwidth(d.xy / (max(-d.z, 0.0) + 0.08)) * 1.4;
    vec2 gridDist = abs(fract(g * 1.4 - 0.5) - 0.5);
    vec2 width = max(vec2(0.03), gpx);
    vec2 lines = (1.0 - smoothstep(width * 0.5, width * 1.5, gridDist)) * (0.03 / width);
    lines = mix(lines, vec2(0.06), clamp(gpx * 2.0 - 0.5, 0.0, 1.0));
    vec3 ground = vec3(0.04, 0.01, 0.09) +
        vec3(0.0, 0.9, 1.0) * max(lines.x, lines.y) * exp(min(d.z, 0.0) * 6.0) * (0.45 + uBass * 0.7);
    col = mix(ground, col, edge(d.z, pixel));

    // Stars high up
    if (d.z > 0.08) {
        vec2 sp = d.xy / (d.z + 0.25);
        vec2 cell = floor(sp * 55.0);
        vec2 loc = fract(sp * 55.0) - 0.5;
        float r = hash21(cell);
        if (r > 0.96) {
            float st = exp(-dot(loc, loc) * 55.0) * smoothstep(0.08, 0.35, d.z);
            col += vec3(0.8, 0.9, 1.0) * st * (0.6 + uTreble * 0.9);
        }
    }

    // Retro striped sun anchored in the sky (rotates very slowly)
    vec3 sunDir = normalize(vec3(cos(iTime * 0.02), sin(iTime * 0.02), 0.26));
    float sunAng = acos(clamp(dot(d, sunDir), -1.0, 1.0));
    float sunRad = 0.20 + uBass * 0.03 + uBeat * 0.025;

    // Outer sun halo
    col += vec3(1.0, 0.22, 0.55) * exp(-sunAng * 5.5) * (0.45 + uBass * 0.6 + uBeat * 0.4);

    // Horizontal synthwave scanline cutouts across the lower half of the sun
    float sunY = (d.z - (sunDir.z - sunRad)) / (2.0 * sunRad);
    float stripes = sin((sunY - iTime * 0.05) * 42.0);
    float cut = 1.0 - smoothstep(0.12, 0.58, sunY);
    float stripePx = 42.0 * pixel / (2.0 * sunRad);
    float mask = edge(stripes + 0.25 - cut * 0.75, stripePx) * edge(sunRad - sunAng, pixel);
    vec3 sunCol = mix(vec3(1.0, 0.12, 0.48), vec3(1.0, 0.92, 0.28), clamp(sunY, 0.0, 1.0));
    col = mix(col, sunCol * (1.0 + uBeat * 0.35), mask);

    // 360-degree circular FFT mountain/equalizer ring along the horizon (seamless)
    float symU = clamp(abs(az) / 3.14159265, 0.0, 1.0);
    float freqBin = symU * 0.72;
    float spec = texture2D(iChannel0, vec2(freqBin, 0.25)).r;
    float barHeight = 0.03 + spec * (0.20 + uEnergy * 0.12);

    float bar = edge(el + 0.02, pixel) * edge(barHeight - el, pixel);
    float crest = exp(-abs(el - barHeight) * 90.0);
    vec3 fill = mix(vec3(0.06, 0.02, 0.16), vec3(0.0, 0.75, 1.0), clamp(el / barHeight, 0.0, 1.0));
    col = mix(col, mix(col, fill, 0.65) + vec3(0.1, 1.0, 0.95) * crest * (1.0 + uBeat * 0.8), bar);

    // Live horizon waveform glow line
    float wave = (texture2D(iChannel0, vec2(symU, 0.75)).r - 0.5) * 2.0;
    float waveLine = exp(-abs(el - 0.02 - wave * 0.07) * 85.0);
    col += vec3(1.0, 0.25, 0.85) * waveLine * (0.4 + uEnergy * 1.0);

    gl_FragColor = vec4(col, uAlpha);
}
