/**
 * @file refcap.frag
 * @brief The eight highest-ranked rows of mat-chain-cap applied lowest first, written as one function.
 */
#version 450
#extension GL_GOOGLE_include_directive : require
#include "openpete_psx_material.glsl"

/** @brief The eight rows' params, lowest-ranked first, as std140. */
layout(set = 3, binding = 1, std140) uniform op_instance {
    vec4 t[8];
};

/** @brief One tint step. */
vec4 step_tint(vec4 c, vec4 s)
{
    return vec4(mix(c.rgb, s.rgb, clamp(s.a, 0.0, 1.0)), c.a);
}

/** @brief Eight tint steps. */
vec4 op_material(vec4 base)
{
    vec4 c = base;
    for (int i = 0; i < 8; i++) c = step_tint(c, t[i]);
    return c;
}
