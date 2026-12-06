/**
 * @file wolfsnowtrackDecayF.glsl
 * @brief WolfViewer: sliding GPU snow track field, decay + window shift pass (wolfsnowtracks.cpp).
 *
 * $LicenseInfo:firstyear=2026&license=viewerlgpl$
 * WolfViewer — Wolf Territories Grid
 * Copyright (C) 2026 IntelligentWolf Ltd.
 * $/LicenseInfo$
 */

out vec4 frag_color;

uniform sampler2D uPrev;
uniform float uRutDecay;
uniform float uBermDecay;
uniform float uGlazeDecay;
uniform float uTexel;
uniform float uFillRate;
uniform vec2 uShift;

void main()
{
    vec2 uv = gl_FragCoord.xy * uTexel + uShift;
    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0)
    {
        frag_color = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }
    vec4 c = texture(uPrev, uv);
    float rut = max(c.r * uRutDecay - uFillRate, 0.0);
    // Freshly stamped ruts clear overlapping displaced berms cleanly.
    float berm = max(c.g * uBermDecay * (1.0 - c.r * 0.72) - uFillRate, 0.0);
    float glaze = max(c.b * uGlazeDecay - uFillRate, 0.0);
    frag_color = vec4(rut, berm, glaze, 1.0);
}
