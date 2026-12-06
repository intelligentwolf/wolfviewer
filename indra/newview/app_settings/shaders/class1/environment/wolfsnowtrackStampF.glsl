/**
 * @file wolfsnowtrackStampF.glsl
 * @brief WolfViewer: snow footprints, twin ski tracks, snowboard carves, sledge runners & snow disc trails.
 *
 * $LicenseInfo:firstyear=2026&license=viewerlgpl$
 * WolfViewer — Wolf Territories Grid
 * Copyright (C) 2026 IntelligentWolf Ltd.
 * $/LicenseInfo$
 */

out vec4 frag_color;

in vec2 vLocal;

uniform int uStampKind;     // 0=boot print, 1=skis, 2=snowboard, 3=sledge runners, 4=snow disc
uniform float uStrength;    // 0..1 intensity
uniform float uWidthRatio;  // normalized offset / carve width factor

void main()
{
    vec2 p = vLocal * 2.0; // -1..1 across and along the oriented stamp quad
    float rut = 0.0;
    float berm = 0.0;
    float glaze = 0.0;

    if (uStampKind == 0)
    {
        // Foot / boot sole: rounded oval with subtle arch narrowing + toe/heel tread + raised rim
        float arch = 1.0 - 0.22 * exp(-p.y * p.y * 8.0) - 0.14 * max(-p.y, 0.0);
        float d = length(vec2(p.x / max(arch, 0.4), p.y));
        float sole = 1.0 - smoothstep(0.44, 0.66, d);
        float tread = 0.85 + 0.15 * sin(p.y * 18.0);
        rut = sole * tread;
        berm = smoothstep(0.36, 0.64, d) * (1.0 - smoothstep(0.68, 0.96, d));
        glaze = sole * 0.28;
    }
    else if (uStampKind == 1)
    {
        // Twin parallel ski tracks (+-uWidthRatio across) with compacted ice glaze & outer snow berms
        float endFade = 1.0 - smoothstep(0.75, 1.0, abs(p.y));
        float sep = clamp(uWidthRatio, 0.18, 0.55);
        float ax = abs(p.x);
        float distFromSki = abs(ax - sep);
        float groove = (1.0 - smoothstep(0.06, 0.18, distFromSki)) * endFade;
        float sideBerm = smoothstep(0.11, 0.22, distFromSki) * (1.0 - smoothstep(0.24, 0.44, distFromSki)) * endFade;
        rut = groove;
        berm = sideBerm * 0.9;
        glaze = groove * 0.85;
    }
    else if (uStampKind == 2)
    {
        // Snowboard: single wide carved trench with stronger outer berm
        float endFade = 1.0 - smoothstep(0.75, 1.0, abs(p.y));
        float halfW = clamp(uWidthRatio, 0.25, 0.62);
        float ax = abs(p.x);
        rut = (1.0 - smoothstep(halfW * 0.55, halfW, ax)) * endFade;
        berm = smoothstep(halfW * 0.65, halfW * 1.05, ax) * (1.0 - smoothstep(halfW * 1.15, halfW * 1.75, ax)) * endFade;
        glaze = rut * 0.65;
    }
    else if (uStampKind == 3)
    {
        // Sledge: twin narrow runner grooves with crisp polished glaze
        float endFade = 1.0 - smoothstep(0.75, 1.0, abs(p.y));
        float sep = clamp(uWidthRatio, 0.28, 0.60);
        float distFromRunner = abs(abs(p.x) - sep);
        float groove = (1.0 - smoothstep(0.04, 0.12, distFromRunner)) * endFade;
        berm = smoothstep(0.08, 0.18, distFromRunner) * (1.0 - smoothstep(0.20, 0.36, distFromRunner)) * endFade * 0.65;
        rut = groove * 0.92;
        glaze = groove * 0.95;
    }
    else
    {
        // Snow disc: wide dish furrow with piled outer snow berms
        float endFade = 1.0 - smoothstep(0.70, 1.0, abs(p.y));
        float ax = abs(p.x);
        rut = (1.0 - smoothstep(0.32, 0.66, ax)) * endFade * 0.88;
        berm = smoothstep(0.45, 0.72, ax) * (1.0 - smoothstep(0.75, 1.0, ax)) * endFade;
        glaze = rut * 0.45;
    }

    frag_color = clamp(vec4(rut, berm, glaze, 1.0) * vec4(vec3(uStrength), 1.0), vec4(0.0), vec4(1.0));
}
