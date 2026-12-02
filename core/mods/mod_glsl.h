/* mod_glsl.h - the mod GLSL front end: the stage a source file names,
 * include resolution against the staged SDK, and one glslang compile of
 * one profile to SPIR-V (vulkan1.0).
 *
 * mod_shader.c registers and caches mod shaders through it at boot; the
 * mod_shader_compile test compiles every shipped mod shader through it,
 * so the test and compile-on-boot share the compiler settings, the
 * include path and the profile rule. Depends on glslang and the logger
 * only. */
#ifndef OPENPETE_MOD_GLSL_H
#define OPENPETE_MOD_GLSL_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Stage values mirror glslang_stage_t so handles stay meaningful when
 * the engine is built without glslang (OPENPETE_NO_GLSLANG: prebuilt
 * .spv still loads; source compiles refuse). */
#define OPENPETE_MOD_GLSL_STAGE_VERT 0   /* == GLSLANG_STAGE_VERTEX   */
#define OPENPETE_MOD_GLSL_STAGE_FRAG 4   /* == GLSLANG_STAGE_FRAGMENT */

#define OPENPETE_MOD_GLSL_SRC_MAX  (1u << 20)   /* 1 MiB file cap */
#define OPENPETE_MOD_GLSL_PATH_MAX 512

/* The define that selects the retained-terrain engine half of
 * openpete_psx_material.glsl; injected after #version. */
#define OPENPETE_MOD_GLSL_TERRAIN_PREAMBLE "#define OP_PROFILE_TERRAIN 1\n"
/* The define that selects the portal profile of the walked scene half of
 * openpete_psx_material.glsl (terrain that yields to a portal preview). */
#define OPENPETE_MOD_GLSL_PORTAL_PREAMBLE "#define OP_PROFILE_PORTAL 1\n"
/* The define that selects the actor profile of the walked scene half of
 * openpete_psx_material.glsl (the opaque moby group's tie-pull depth
 * export). */
#define OPENPETE_MOD_GLSL_ACTOR_PREAMBLE "#define OP_PROFILE_ACTOR 1\n"

/* The files one compile's include resolution probed: each path it read,
 * and each SDK path it found absent before falling back to the shader's
 * own directory (a file appearing there would change what the include
 * resolves to). A compile cache keys on these files (mod_shader_stamp.h).
 * Paths are listed once, in first-probe order; a compile probing more
 * than OPENPETE_MOD_GLSL_DEPS_MAX distinct paths sets overflow. */
#define OPENPETE_MOD_GLSL_DEPS_MAX 64
typedef struct {
    char          path[OPENPETE_MOD_GLSL_DEPS_MAX][OPENPETE_MOD_GLSL_PATH_MAX * 2];
    unsigned char present[OPENPETE_MOD_GLSL_DEPS_MAX];  /* 1 read, 0 probed absent */
    int           n;
    int           overflow;
} openpete_mod_glsl_deps_t;

/* Include resolution: a name resolves in the staged SDK shader dir
 * (<sdk>/shaders) first, then in the including shader's own dir. */
typedef struct {
    char shader_dir[OPENPETE_MOD_GLSL_PATH_MAX];      /* dir of the shader */
    char sdk_shader_dir[OPENPETE_MOD_GLSL_PATH_MAX];  /* <sdk>/shaders     */
    openpete_mod_glsl_deps_t* deps;  /* receives the probed files, or NULL */
} openpete_mod_glsl_include_t;

/** @brief Map a shader path's extension to its stage.
 *
 * @param path the shader file path.
 * @return OPENPETE_MOD_GLSL_STAGE_VERT for a `.vert` suffix,
 *         OPENPETE_MOD_GLSL_STAGE_FRAG for `.frag`, -1 otherwise. */
int openpete_mod_glsl_stage_from_path(const char* path);

/** @brief Read a whole file into a NUL-terminated malloc'd buffer.
 *
 * The caller frees the buffer.
 * @param path the file path.
 * @param len_out receives the byte count read, excluding the NUL; may be
 *        NULL.
 * @return the buffer, or NULL when the file does not open, is larger than
 *         OPENPETE_MOD_GLSL_SRC_MAX, or the allocation fails. */
char* openpete_mod_glsl_read_file(const char* path, size_t* len_out);

/** @brief Fill an include context for one shader.
 *
 * shader_dir is shader_path cut at its last '/' (the whole path when it
 * holds none); sdk_shader_dir is `<sdk_dir>/shaders`. Both truncate at
 * OPENPETE_MOD_GLSL_PATH_MAX. deps is NULL; a caller that keys a cache on
 * the files a compile reads points it at a list for that compile.
 * @param inc the context to fill.
 * @param shader_path the shader's file path.
 * @param sdk_dir the staged SDK root. */
void openpete_mod_glsl_include_init(openpete_mod_glsl_include_t* inc,
                                    const char* shader_path,
                                    const char* sdk_dir);

/** @brief Test whether a shader is a material fragment that also needs the terrain profile.
 *
 * True for a fragment stage whose source contains the text
 * `openpete_psx_material.glsl` anywhere. The engine compiles such a shader
 * a second time under OPENPETE_MOD_GLSL_TERRAIN_PREAMBLE for the retained
 * terrain pipelines.
 * @param src the NUL-terminated shader source.
 * @param stage the shader's stage.
 * @return 1 when the terrain profile applies, 0 otherwise. */
int openpete_mod_glsl_has_terrain_profile(const char* src, int stage);

/** @brief Compile one profile of a GLSL source to SPIR-V (vulkan1.0, SPIR-V 1.0).
 *
 * Initializes the glslang process on the first call and never finalizes
 * it. Includes resolve through `inc`: the SDK shader dir first, then the
 * shader's own dir, to a depth of 8. A preprocess, parse or link failure
 * writes the phase and the glslang info logs to log_path; a failure to
 * create the shader or an empty SPIR-V result writes no log. SPIR-V
 * generator messages go to the engine log at info level. Built with
 * OPENPETE_NO_GLSLANG, every call fails and writes a log naming the
 * prebuilt .spv route.
 * @param src the NUL-terminated shader source.
 * @param stage OPENPETE_MOD_GLSL_STAGE_VERT or OPENPETE_MOD_GLSL_STAGE_FRAG.
 * @param inc the include context; must outlive the call.
 * @param preamble text injected after #version, or NULL.
 * @param log_path the file a failure log is written to.
 * @param out_words receives the malloc'd SPIR-V words on success; untouched
 *        on failure.
 * @return the word count, or 0 on failure. */
size_t openpete_mod_glsl_compile(const char* src, int stage,
                                 const openpete_mod_glsl_include_t* inc,
                                 const char* preamble, const char* log_path,
                                 uint32_t** out_words);

/** @brief Run only the glslang preprocessor over a source, under the same settings and include resolution as openpete_mod_glsl_compile.
 *
 * The result is glslang's preprocessed text: comments removed, macros
 * expanded, includes inlined, `#version`, `#extension`, `#pragma` and
 * `#line` directives kept. A failure writes the phase and the glslang info
 * logs to log_path.
 * @param src The NUL-terminated shader source.
 * @param stage OPENPETE_MOD_GLSL_STAGE_VERT or OPENPETE_MOD_GLSL_STAGE_FRAG.
 * @param inc The include context; must outlive the call.
 * @param preamble Text injected after #version, or NULL.
 * @param log_path The file a failure log is written to.
 * @param len_out Receives the text length on success; may be NULL.
 * @return The malloc'd NUL-terminated text, or NULL on failure. */
char* openpete_mod_glsl_preprocess(const char* src, int stage,
                                   const openpete_mod_glsl_include_t* inc,
                                   const char* preamble, const char* log_path,
                                   size_t* len_out);

/** @brief Build glslang's built-in symbol table for the engine's settings by preprocessing an empty `#version 450` fragment shader.
 *
 * glslang builds the table once per process, on the first preprocess or
 * compile under its version, profile and target, holding a process-wide
 * lock that every other thread's first use waits on. Running this on a
 * worker early lets that build overlap other work. Any thread.
 * @return 0, or -1 when the preprocess failed or glslang is not built in. */
int openpete_mod_glsl_prewarm(void);

/* Link trace (OPENPETE_MATERIAL_LINK_TRACE): phases a composition member's
 * decision spends time in, accumulated in ns into the calling thread's
 * record while one is set. Nesting: PRE_INC inside PRE_RUN; PRE_* inside
 * HEADER on a context's first use of a header; HEADER inside TEXT; CACHE
 * holds C_SHA (the module text's cache key), STAMP, C_SPV (the .spv read)
 * and C_TAIL (the Float64 scan of a hit); STAMP holds S_READ (the .hash
 * read), S_DEP (dependency file reads), S_SHA (their hashes) and S_WAIT
 * (waits on another thread's hash of the same dependency). IO_* split
 * every openpete_mod_glsl_read_file call inside CACHE into fopen, the
 * size probe, the buffer malloc, fread and fclose; N_FILES and N_KB count
 * those calls and their bytes (KiB) and are counts, not ns. */
enum {
    MOD_LT_SRC, MOD_LT_KEY, MOD_LT_PRE_SETUP, MOD_LT_PRE_RUN, MOD_LT_PRE_INC, MOD_LT_PRE_DEL,
    MOD_LT_HEADER, MOD_LT_CHECKS, MOD_LT_TEXT, MOD_LT_CACHE, MOD_LT_STAMP, MOD_LT_POST,
    MOD_LT_LAYOUT, MOD_LT_LOG,
    MOD_LT_C_SHA, MOD_LT_C_SPV, MOD_LT_C_TAIL, MOD_LT_S_READ, MOD_LT_S_DEP, MOD_LT_S_SHA, MOD_LT_S_WAIT,
    MOD_LT_IO_OPEN, MOD_LT_IO_SIZE, MOD_LT_IO_ALLOC, MOD_LT_IO_READ, MOD_LT_IO_CLOSE,
    MOD_LT_N_FILES, MOD_LT_N_KB,  /* counts from here on */
    MOD_LT_N
};
/** @brief Set the calling thread's link-trace record (MOD_LT_N counters) and its ns clock, or NULL to stop tracing.
 *
 * @param rec The record, or NULL.
 * @param clock The ns clock, or NULL. */
void openpete_mod_link_trace_set(unsigned long long* rec, unsigned long long (*clock)(void));
/** @brief Return the calling thread's link-trace record, or NULL.
 *
 * @return The record set by openpete_mod_link_trace_set, NULL when none or no clock. */
unsigned long long* openpete_mod_link_trace_rec(void);
/** @brief Return the link trace's clock in ns.
 *
 * @return The clock's reading, 0 when no clock is set. */
unsigned long long openpete_mod_link_trace_now(void);
/** @brief Set whether the calling thread's file reads feed the IO_* phases (inside CACHE only).
 *
 * @param on Nonzero to record.
 * @return The previous setting. */
int openpete_mod_link_trace_io(int on);
#define MOD_LT_BEGIN(v) const unsigned long long v = openpete_mod_link_trace_rec() ? openpete_mod_link_trace_now() : 0
#define MOD_LT_END(ph, v) do { unsigned long long* r_ = openpete_mod_link_trace_rec(); \
        if (r_) r_[ph] += openpete_mod_link_trace_now() - (v); } while (0)

#ifdef __cplusplus
}
#endif

#endif /* OPENPETE_MOD_GLSL_H */
