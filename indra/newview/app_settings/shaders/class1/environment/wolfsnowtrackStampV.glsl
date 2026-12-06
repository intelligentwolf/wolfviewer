/**
 * @file wolfsnowtrackStampV.glsl
 * @brief WolfViewer: sliding GPU snow track field, oriented stamp quad vertex shader.
 *
 * $LicenseInfo:firstyear=2026&license=viewerlgpl$
 * WolfViewer — Wolf Territories Grid
 * Copyright (C) 2026 IntelligentWolf Ltd.
 * $/LicenseInfo$
 */

in vec3 position;
out vec2 vLocal;

uniform vec2 uCenter;
uniform vec2 uAxisX;
uniform vec2 uAxisY;

void main()
{
    vLocal = position.xy;
    vec2 f = uCenter + position.x * uAxisX + position.y * uAxisY;
    gl_Position = vec4(f * 2.0 - 1.0, 0.0, 1.0);
}
