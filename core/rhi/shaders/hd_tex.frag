#version 450
#extension GL_GOOGLE_include_directive : require
#include "psx_key_contest.glsl"   /* op_vz_from_depth */
#include "hd_bilinear.glsl"
#include "psx_src_tint.glsl"

/* HD texture replacement: samples a host RGBA8 replacement texture instead
 * of the PSX VRAM decode. UVs arrive in PSX texel units (same vertex path as
 * psx_scene); the push-constant rect maps the replaced texel box onto
 * [0,1]^2 of the HD image. Modulation mirrors psx_scene.frag (texel *
 * colour / 128, rgb only); alpha is the replacement's own (real per-texel
 * alpha, drawn on an RHI_BLEND_ALPHA pipe instead of the PSX black-sentinel
 * discard). */

layout(set = 0, binding = 0) uniform sampler2D u_hd;

layout(push_constant) uniform HdRect {
    float u0, v0, uw, vh;   /* replaced texel box within the texture page */
    vec4 fogA, fogB;        /* per-channel fog transform; identity = (1,1,1)/(0,0,0) */
    vec4 fogAN, fogBN;      /* deepest-ladder-row affine; fogAN.a > 0 enables the
                             * CONTINUOUS model (see fog block in main) */
    vec4 fogLad;            /* x,y: per-fragment ramp t = clamp(w*x + y, 0, 1);
                             * z = 1: a mod texture (texel classes below) */
} pc;

layout(location = 0) in vec2 vUVq;    /* texel coords x ratio (divide by vQ) */
layout(location = 1) in vec4 vColorq; /* per-vertex modulate x ratio (divide by vQ) */
layout(location = 2) in float vQ;     /* perspective ratio (see psx_scene.vert) */

layout(location = 0) out vec4 outColor;
/* 1 on a walked terrain face under the source tint (psx_src_tint.glsl). */
layout(location = 10) flat in float vSrcWalk;

/* gl_FragCoord.z convention (see psx_scene_key.frag): the mod-texture
 * fade's view-Z and the _cover variant's discard decode by it. */
layout(constant_id = 0) const bool DEPTH_REVERSED = false;
#ifdef OP_PORTAL_COVER
/* The _cover variant (blended terrain): portal_cover_scene.glsl. */
#include "portal_cover_scene.glsl"
#endif

void main()
{
#ifdef OP_PORTAL_COVER
    /* A blended terrain fragment the portal preview covers. */
    if (op_portal_cover_frag(DEPTH_REVERSED)) discard;
#endif
    vec2 vUV = vUVq / vQ;
    vec4 vColor = vColorq / vQ;
    vec2 t = vec2((vUV.x - pc.u0) / pc.uw, (vUV.y - pc.v0) / pc.vh);
    bool modtex = pc.fogLad.z > 0.5;
    /* A mod texture filters as the terrain cache's fold does
     * (hd_bilinear.glsl), so the walked and the retained draw of one face
     * take the same texels and weights. */
    vec4 c = modtex ? op_hd_bilinear(u_hd, ivec2(0), vec2(textureSize(u_hd, 0)), clamp(t, 0.0, 1.0))
                    : texture(u_hd, clamp(t, 0.0, 1.0));
    /* A mod texture's alpha maps onto the PSX texel classes, the terrain
     * cache's rule (terrain_shade.glsl ter_modtex_shade): below 0.5
     * transparent, below 0.75 the STP texel (alpha 0.5: (B+F)/2 on the
     * alpha pipe), above opaque; the additive, subtractive and
     * quarter-additive pipes read no alpha and blend every texel drawn. */
    if (modtex) {
        if (c.a < 0.5) discard;
        c.a = c.a < 0.75 ? 0.5 : 1.0;
    }
    if (c.a < 0.004) discard;
    /* Terrain fog: unreplaced draws get it from a greyer palette row, which a
     * host RGBA replacement has no way to reach - so re-apply it here as the
     * affine transform derived from that texture's own two CLUT rows. Applied
     * before the vertex modulate, matching the palette-swap ordering. A
     * texture-pack run here takes the flat affine alone: ladder-eligible
     * faces are opaque terrain and never route here. A mod texture's fade
     * also takes the continuous fogAN/fogLad model (fogAN.a > 0), as on the
     * cutout pipe (hd_tex_cutout.frag). */
    if (modtex && pc.fogAN.a > 0.0) {
        float w = op_vz_from_depth(gl_FragCoord.z, DEPTH_REVERSED);
        float tt = clamp(w * pc.fogLad.x + pc.fogLad.y, 0.0, 1.0);
        c.rgb = clamp(c.rgb * mix(vec3(1.0), pc.fogAN.rgb, tt) + pc.fogBN.rgb * tt, 0.0, 1.0);
    } else {
        c.rgb = clamp(c.rgb * pc.fogA.rgb + pc.fogB.rgb, 0.0, 1.0);
    }
    vec3 rgb = clamp(c.rgb * vColor.rgb * (255.0 / 128.0), 0.0, 1.0);
    outColor = op_src_tint_scene(vec4(rgb, c.a), vSrcWalk);
}
