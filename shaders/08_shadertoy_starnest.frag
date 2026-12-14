// 08_shadertoy_starnest.frag
// Written in native Shadertoy `mainImage` format (GLSL 330 compatibility wrapper).
// Inspired by Kali's iconic "Star Nest" volumetric fractal starfield — driven by live
// audio FFT, monotonic bass drift, and seamless 360-degree Tribes 3D camera rays!

mat2 rot2(float a) {
    float c = cos(a), s = sin(a);
    return mat2(c, -s, s, c);
}

vec3 aces(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
    vec3 dir = normalize(vRay);
    dir.xy = rot2(iTime * 0.018) * dir.xy;

    // Monotonic cosmic drift surging forward smoothly on bass hits
    vec3 from = vec3(
        1.0 + sin(uMidTime * 0.06) * 0.6,
        0.5 + cos(uMidTime * 0.05) * 0.6,
        uBassTime * 0.14
    );

    float s = 0.12;
    float fade = 1.0;
    vec3 v = vec3(0.0);

    // 14 volumetric fractal star-nest layers (high-FPS, rich depth parallax)
    for (int r = 0; r < 14; r++) {
        vec3 p = from + s * dir * 0.55;
        p = abs(vec3(0.85) - mod(p, vec3(1.7))); // tiling fold

        float pa = 0.0;
        float a = 0.0;
        for (int i = 0; i < 12; i++) {
            p = abs(p) / max(dot(p, p), 0.025) - (0.52 + 0.018 * sin(uMidTime * 0.25));
            a += abs(length(p) - pa);
            pa = length(p);
        }

        float dm = max(0.0, 0.35 - a * a * 0.0012);
        a *= a * a;
        if (r > 5) fade *= 1.0 - dm;

        float bin = float(r) / 14.0;
        float spec = texture(iChannel0, vec2(bin * 0.72, 0.25)).r;

        v += vec3(s, s * s, s * s * s * s) * a * (0.0011 + spec * 0.0022 + uBeat * 0.0012) * fade;
        fade *= 0.76;
        s += 0.11;
    }

    // Subtle color saturation & cosmic tinting
    float lum = length(v);
    vec3 col = mix(vec3(lum), v, 0.85) * 0.015;
    col *= mix(vec3(0.85, 0.95, 1.15), vec3(1.15, 0.82, 1.1), clamp(uMid, 0.0, 1.0));
    col = aces(col);

    // Smooth horizon fog blend into Tribes map haze
    float fog = exp(-max(normalize(vRay).z, 0.0) * 6.5) * uHorizonBlend;
    col = mix(col, uHazeColor, clamp(fog, 0.0, 1.0));

    fragColor = vec4(col, 1.0);
}
