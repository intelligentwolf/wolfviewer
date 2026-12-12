/**
 * @file starsV.glsl
 *
 * $LicenseInfo:firstyear=2007&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2007, Linden Research, Inc.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 *
 * Linden Research, Inc., 945 Battery Street, San Francisco, CA  94111  USA
 * $/LicenseInfo$
 */

uniform mat4 texture_matrix0;
uniform mat4 modelview_projection_matrix;
uniform float time;

in vec3 position;
in vec4 diffuse_color;
in vec2 texcoord0;

out vec4 vertex_color;
out vec2 vary_texcoord0;
out float vary_twinkle;

void main()
{
    //transform vertex
    vec4 pos = modelview_projection_matrix * vec4(position, 1.0);


    // smash to far clip plane to
    // avoid rendering on top of moon (do NOT write to gl_FragDepth, it's slow)
    pos.z = pos.w;

    gl_Position = pos;

    // [WolfViewer 2026-12-11 Ticket #1318] Calm overhead stars with subtle low-horizon atmospheric
    // scintillation (Dravins et al. 1997, PASP 109, 173). `diffuse_color` is identical across all 6
    // vertices of each star quad and constant across 5 s sidereal updates, while the low-frequency
    // `dir` term (<0.08 rad across a 32 m quad on the 15 km dome) decorrelates same-colour stars
    // without intra-sprite sub-pixel centroid shifting or frame-to-frame strobing.
    vec3 dir = position / max(length(position), 1.0);
    float seed = dot(diffuse_color, vec4(19.31, 47.17, 31.73, 83.29))
               + dot(dir, vec3(23.1, 17.7, 29.3));
    float phase1 = seed;
    float phase2 = seed * 1.618034 + dot(dir, vec3(-19.3, 27.1, 13.7));
    float phase3 = seed * 0.754878 + dot(dir, vec3(14.9, -21.7, 18.3));
    float wave = 0.50 * sin(time * 1.37 + phase1)
               + 0.32 * sin(time * 2.23 + phase2)
               + 0.18 * sin(time * 3.47 + phase3);
    float elev = clamp(dir.z, 0.0, 1.0);
    float horizon = 1.0 - smoothstep(0.02, 0.35, elev);
    float amp = 0.015 + 0.095 * horizon * horizon;
    vary_twinkle = 0.75 * (1.0 + amp * wave);
    vary_texcoord0 = (texture_matrix0 * vec4(texcoord0,0,1)).xy;
    vertex_color = diffuse_color;
}
