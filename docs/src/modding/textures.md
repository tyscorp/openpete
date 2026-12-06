# Textures

`assets/textures/<name>.png` replaces one texture in the native renderer.
Nothing here reaches guest RAM: every substitution happens on the host
side, so a texture-only mod is non-mutative.

When several enabled mods ship the same file, the mod listed later in
`enabled.txt` wins. Mod roots outrank the base asset directory and the
player's own data directory.

Two name forms match:

| Form | Matches |
|---|---|
| `<label>-<thash>-<bx>x<by>+<bw>x<bh>-<phash>-<bpp>bpp.png` | One texture by content: the upload hash, the texel box within the upload, the palette hash, and the bit depth. The label is the draw's scene category and is ignored by the matcher. |
| `<name>.png` | A symbolic identity the game layer annotates: the 512x256 title-screen UI atlas is `title_ui` on Spyro 1 and `ui_atlas` on Spyro 2 and 3. |

To obtain the content names, run the game with
`OPENPETE_TEXPACK_DUMP_DIR=<dir>` set: every texture drawn is decoded from
VRAM and written once under its content name. Screen-space 2D draws are
written with each texel replicated to square pixels, so a dump can be
edited at its displayed aspect and dropped back in unchanged. World
textures are written at 1:1.

A replacement image is sampled at its own resolution, so a larger PNG is
an HD replacement. Fogged replacement texels blend toward the level's
fog colours; a pack whose art re-grades a level retargets that blend with
`api->texpack_fog_shift`.

`assets/textures/own/<hexid>.png` registers a texture under an ID the
mod chooses, for models the mod installs itself. The directory is read
once, when the mod loads.

`api->texture_register(self, id, rgba, w, h)` is the code form, for
pixels the mod builds at run time (decoded from a disc, generated, or
read from its own data). It copies `w` x `h` RGBA8 pixels, rows top to
bottom, at most 1024 on a side, and is legal from any context, including
a thread the mod starts: the renderer draws either the previous image
or the whole new one. Registering an ID again replaces the image for
every face that selects it.

A face selects an own texture with [tpage](glossary.md#tpage) mode bits
(`attr >> 7 & 3`) equal to 3, a mode the PSX reserves, and the ID in the
[CLUT](glossary.md#clut) halfword. Only the native renderer draws these
faces. A face whose ID has no registration draws nothing, on models and
terrain alike, so register before the faces that select the ID are on
screen.

Texel alpha, on models and terrain: below 128 the texel is transparent;
128 to 191 is the PSX semi-transparent texel, which blends at the face's
rate on a blended face and draws opaque on an opaque one; 192 and above is
opaque. Texels modulate with the face's corner colours as stock texels do:
texel * colour / 128. Filtering is linear.

## Model faces

A model face's UVs are texel coordinates into the image. The selection
works on the textured faces of models on all three games: on Spyro 1 the
faceblock records' texture words, on Spyro 2 and 3 the texture words of
both model kinds, the animated models and the simple ones. On Spyro 2 and
3 the first word after a textured record's two face words holds the CLUT
halfword (`u0 | v0 << 8 | id << 16`) and the second the tpage halfword
(`u1 | v1 << 8 | tpage << 16`, the blend flag in bit 31).

## Terrain faces

A terrain face takes its texture from the level's
[Tiledef](glossary.md#tiledef) entries, on all three games. An entry
selects an own texture with tpage `0x180` (mode bits 3) and the ID in its
CLUT halfword: `word0 = u0 | v0 << 8 | id << 16`,
`word1 = u1 | v1 << 8 | tpage << 16`. A blended face takes the
semi-transparency rate in tpage bits 5-6 (`0x180 | abr << 5`); on Spyro 2
and 3 the face is blended by tpage bit 15 (`0x8180 | abr << 5`), on Spyro
1 by its face word 2 bit 7. (u0, v0) is the top-left corner and
(u1, v1) the second corner each game's stock tiles store there: top-right
on Spyro 1, bottom-right on Spyro 2 and 3. Selection is per entry, so
every face whose tile index names the entry draws the image.

UVs are not texel coordinates on terrain. They count units of a fixed
extent that spans the whole image, whatever its size: 32 for the
low-detail (LQ) entries, 64 for the high-detail (HQ) entries.

| Game | Entry | Extent | Whole-image entry |
|---|---|---|---|
| Spyro 1 | LQ far and near halves, `m_LQTexturePointer + tile * 16`, `+ 8` | 32 | u0 = v0 = 0, u1 = 31, v1 = 0 |
| Spyro 1 | HQ record, `m_HQTexturePointer + tile * 168`: the base entry, the four 2x2 quadrant entries at `+8`, the sixteen 4x4 cell entries at `+40` | 64 | quadrant q at u0 = 32 (q & 1), v0 = 32 (q >> 1), u1 = u0 + 31; cell c at quadrant q = c >> 2, sub-cell s = c & 3, u0 = 32 (q & 1) + 16 (s & 1), v0 = 32 (q >> 1) + 16 (s >> 1), u1 = u0 + 15 |
| Spyro 2, 3 | LQ far and near halves: the table at environment header `+0x20`, `+ tile * 48`, `+ 8` | 32 | u0 = v0 = 0, u1 = v1 = 31 |
| Spyro 2, 3 | HQ quadrant entries at `+0x10` of the same 48 bytes | 64 | quadrant q at u0 = 32 (q & 1), v0 = 32 (q >> 1), u1 = u0 + 31, v1 = v0 + 31 |

So a 64x64, 32x16 or 16x32 image fills a tile the same way a 32x32 one
does, and the HQ record's quadrants and cells draw their sub-rects of it.
A UV past the extent draws the image's edge texels. The orientation bits
of `word1 >> 25` rotate and flip the corners as on a stock tile.

The texture has no palette. Where the game would fade a stock texture on
the same face through its fogged palette steps, an own texture fades
toward the neutral texel instead, at which the face draws its corner
colours:

| `--fog` | An own-textured terrain face |
|---|---|
| `original` | fades per pixel along the curve the palette steps follow, as a texture-pack replacement does; on a heavy-fog level under `--lod extended`, one step per face, as stock |
| `per-pixel` | fades per pixel along the same curve |
| `off` | does not fade |

Re-registering an ID reaches the terrain faces that select it by the next
[present](glossary.md#present). Rewriting a tile's LQ entry makes its faces
read the LQ entry and the HQ record again by the next present; an HQ
record rewritten alone is read again only where terrain draws through the
CPU path. The terrain cache holds one entry per ID and one per
texture-pack replacement, up to 65535 per level, and packs their images
into an atlas 2048 texels wide that grows in height as the level needs,
up to 16384 rows (128 MiB) or the GPU's image limit. While the atlas
grows, the faces of an image that did not fit draw through the slower CPU
path for a few presents.

`--texpack-dir DIR` or `OPENPETE_TEXPACK_DIR` points the base pack at a
directory outside any mod; mod roots always join it.
