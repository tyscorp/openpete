#ifndef OPENPETE_HD_BILINEAR_GLSL
#define OPENPETE_HD_BILINEAR_GLSL

/* The manual bilinear filter of an RGBA8 image sampled with texelFetch.
 * t is the image-relative coordinate in [0,1]^2 of an image `size` texels
 * across whose top-left texel sits at `base`; t is clamped half a texel
 * inside the image (clamp-to-edge that never reads a neighbour in an
 * atlas), the four texels around base + t * size - 0.5 are mixed by its
 * fraction, computed in that order in atlas coordinates. Used by the
 * terrain cache's fold atlas entries (terrain_shade.glsl) and the walked
 * path's mod textures (hd_tex.frag, hd_tex_cutout.frag, base 0); with an
 * integer base the two take the same texels, and the weights agree up to
 * the float rounding of the base's addition. */
vec4 op_hd_bilinear(sampler2D img, ivec2 base, vec2 size, vec2 t)
{
    vec2 ht = 0.5 / size;
    vec2 tx = (vec2(base) + clamp(t, ht, 1.0 - ht) * size) - 0.5;
    vec2 fw = fract(tx);
    ivec2 b = ivec2(floor(tx));
    vec4 s00 = texelFetch(img, b, 0);
    vec4 s10 = texelFetch(img, b + ivec2(1, 0), 0);
    vec4 s01 = texelFetch(img, b + ivec2(0, 1), 0);
    vec4 s11 = texelFetch(img, b + ivec2(1, 1), 0);
    return mix(mix(s00, s10, fw.x), mix(s01, s11, fw.x), fw.y);
}

#endif /* OPENPETE_HD_BILINEAR_GLSL */
