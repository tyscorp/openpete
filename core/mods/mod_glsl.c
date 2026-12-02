/* mod_glsl.c - the mod GLSL front end (see mod_glsl.h).
 *
 * Mods ship GLSL source; the engine compiles it to SPIR-V with in-process
 * glslang, the same compiler and dialect (vulkan1.0) that builds the
 * engine's own shaders, so no shader toolchain ships in any dist. */

#include "mod_glsl.h"
#include "openpete_log.h"

static _Thread_local unsigned long long* t_link_trace;
static _Thread_local unsigned long long (*t_link_clock)(void);
void openpete_mod_link_trace_set(unsigned long long* rec, unsigned long long (*clock)(void)) {
    t_link_trace = rec;
    t_link_clock = clock;
}
unsigned long long* openpete_mod_link_trace_rec(void) { return t_link_clock ? t_link_trace : NULL; }
unsigned long long openpete_mod_link_trace_now(void) { return t_link_clock ? t_link_clock() : 0; }
static _Thread_local int t_link_io;
int openpete_mod_link_trace_io(int on) {
    const int was = t_link_io;
    t_link_io = on;
    return was;
}

#ifndef OPENPETE_NO_GLSLANG
#include <glslang/Include/glslang_c_interface.h>
#include <glslang/Public/resource_limits_c.h>
#endif

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int openpete_mod_glsl_stage_from_path(const char* path) {
    size_t n = strlen(path);
    if (n >= 5 && strcmp(path + n - 5, ".vert") == 0) return OPENPETE_MOD_GLSL_STAGE_VERT;
    if (n >= 5 && strcmp(path + n - 5, ".frag") == 0) return OPENPETE_MOD_GLSL_STAGE_FRAG;
    return -1;
}

char* openpete_mod_glsl_read_file(const char* path, size_t* len_out) {
    unsigned long long* const rec = t_link_io ? openpete_mod_link_trace_rec() : NULL;
    unsigned long long t = rec ? openpete_mod_link_trace_now() : 0;
#define READ_STEP(ph) do { if (rec) { const unsigned long long n_ = openpete_mod_link_trace_now(); \
        rec[ph] += n_ - t; t = n_; } } while (0)
    FILE* f = fopen(path, "rb");
    READ_STEP(MOD_LT_IO_OPEN);
    if (rec) rec[MOD_LT_N_FILES]++;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    READ_STEP(MOD_LT_IO_SIZE);
    if (n < 0 || (size_t)n > OPENPETE_MOD_GLSL_SRC_MAX) { fclose(f); return NULL; }
    char* buf = (char*)malloc((size_t)n + 1);
    READ_STEP(MOD_LT_IO_ALLOC);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)n, f);
    READ_STEP(MOD_LT_IO_READ);
    fclose(f);
    READ_STEP(MOD_LT_IO_CLOSE);
#undef READ_STEP
    if (rec) rec[MOD_LT_N_KB] += (got + 1023) / 1024;
    buf[got] = '\0';
    if (len_out) *len_out = got;
    return buf;
}

void openpete_mod_glsl_include_init(openpete_mod_glsl_include_t* inc,
                                    const char* shader_path,
                                    const char* sdk_dir) {
    snprintf(inc->shader_dir, sizeof inc->shader_dir, "%s", shader_path);
    char* slash = strrchr(inc->shader_dir, '/');
    if (slash) *slash = '\0';
    snprintf(inc->sdk_shader_dir, sizeof inc->sdk_shader_dir, "%s/shaders",
             sdk_dir);
    inc->deps = NULL;
}

int openpete_mod_glsl_has_terrain_profile(const char* src, int stage) {
    return stage == OPENPETE_MOD_GLSL_STAGE_FRAG &&
           strstr(src, "openpete_psx_material.glsl") != NULL;
}

/** @brief Overwrite a compile log file with one phase's messages.
 *
 * The file holds `[phase]`, then a, then b on their own lines; a NULL text
 * writes an empty line. An unopenable file is skipped silently.
 * @param log_path the log file path.
 * @param phase the failed phase name.
 * @param a the first message text; may be NULL.
 * @param b the second message text; may be NULL. */
static void write_log(const char* log_path, const char* phase,
                      const char* a, const char* b) {
    if (!log_path) return;
    FILE* f = fopen(log_path, "wb");
    if (!f) return;
    fprintf(f, "[%s]\n%s\n%s\n", phase, a ? a : "", b ? b : "");
    fclose(f);
}

#ifdef OPENPETE_NO_GLSLANG
size_t openpete_mod_glsl_compile(const char* src, int stage,
                                 const openpete_mod_glsl_include_t* inc,
                                 const char* preamble, const char* log_path,
                                 uint32_t** out_words) {
    (void)src; (void)stage; (void)inc; (void)preamble; (void)out_words;
    write_log(log_path, "compile",
              "engine built without glslang (OPENPETE_BUILD_GLSLANG=OFF); "
              "ship a prebuilt .spv + .spv.ihash sidecar instead", NULL);
    return 0;
}
char* openpete_mod_glsl_preprocess(const char* src, int stage,
                                   const openpete_mod_glsl_include_t* inc,
                                   const char* preamble, const char* log_path,
                                   size_t* len_out) {
    (void)src; (void)stage; (void)inc; (void)preamble; (void)len_out;
    write_log(log_path, "preprocess",
              "engine built without glslang (OPENPETE_BUILD_GLSLANG=OFF)", NULL);
    return NULL;
}
#else
/** @brief Read an include file from a directory into a glslang include result.
 *
 * The result and its name and data are heap allocations that include_free
 * releases.
 * @param dir the directory to look in.
 * @param name the include name, appended to dir.
 * @return the result, or NULL when the file cannot be read (see
 *         openpete_mod_glsl_read_file) or an allocation fails. */
static glsl_include_result_t* include_load(const char* dir, const char* name) {
    char p[OPENPETE_MOD_GLSL_PATH_MAX * 2];
    snprintf(p, sizeof p, "%s/%s", dir, name);
    size_t len = 0;
    MOD_LT_BEGIN(lt);
    char* data = openpete_mod_glsl_read_file(p, &len);
    MOD_LT_END(MOD_LT_PRE_INC, lt);
    if (!data) return NULL;
    glsl_include_result_t* r = (glsl_include_result_t*)calloc(1, sizeof *r);
    if (!r) { free(data); return NULL; }
    r->header_name = strdup(name);
    r->header_data = data;
    r->header_length = len;
    return r;
}

/** @brief Record one probed include path in a dependency list, once.
 *
 * @param d the list; NULL records nothing.
 * @param dir the directory probed.
 * @param name the include name.
 * @param present 1 when the file was read, 0 when it was absent. */
static void deps_record(openpete_mod_glsl_deps_t* d, const char* dir, const char* name,
                        int present) {
    if (!d) return;
    char p[sizeof d->path[0]];
    snprintf(p, sizeof p, "%s/%s", dir, name);
    for (int i = 0; i < d->n; i++)
        if (strcmp(d->path[i], p) == 0) return;
    if (d->n >= OPENPETE_MOD_GLSL_DEPS_MAX) { d->overflow = 1; return; }
    memcpy(d->path[d->n], p, sizeof p);
    d->present[d->n++] = (unsigned char)(present != 0);
}

/** @brief Resolve an include against the SDK shader directory first, then the including shader's directory.
 *
 * Each probe is recorded in the context's dependency list: the SDK path
 * read, or found absent and then the shader-directory path read.
 * @param ctx_v the openpete_mod_glsl_include_t for the shader.
 * @param name the include name.
 * @param includer_name the including file, unused.
 * @param depth the include nesting depth; more than 8 fails.
 * @return the result, or NULL when the name resolves in neither
 *         directory or the depth limit is passed. */
static glsl_include_result_t* include_resolve(void* ctx_v, const char* name,
                                              const char* includer_name,
                                              size_t depth) {
    const openpete_mod_glsl_include_t* inc =
        (const openpete_mod_glsl_include_t*)ctx_v;
    (void)includer_name;
    if (depth > 8) return NULL;                       /* cycle guard */
    glsl_include_result_t* r = include_load(inc->sdk_shader_dir, name);
    deps_record(inc->deps, inc->sdk_shader_dir, name, r != NULL);
    if (!r) {
        r = include_load(inc->shader_dir, name);
        if (r) deps_record(inc->deps, inc->shader_dir, name, 1);
    }
    return r;
}

/** @brief glslang callback for a `<name>` include; resolves like include_resolve. */
static glsl_include_result_t* include_system(void* ctx, const char* name,
                                             const char* inc, size_t depth) {
    return include_resolve(ctx, name, inc, depth);
}
/** @brief glslang callback for a `"name"` include; resolves like include_resolve. */
static glsl_include_result_t* include_local(void* ctx, const char* name,
                                            const char* inc, size_t depth) {
    return include_resolve(ctx, name, inc, depth);
}
/** @brief glslang callback releasing an include result from include_load.
 *
 * @param ctx unused.
 * @param r the result to free; NULL does nothing.
 * @return 0. */
static int include_free(void* ctx, glsl_include_result_t* r) {
    (void)ctx;
    if (r) {
        free((void*)r->header_name);
        free((void*)r->header_data);
        free(r);
    }
    return 0;
}

/** @brief Fill a glslang input for one mod source under the engine's compile settings.
 *
 * vulkan1.0 and SPIR-V 1.0, default version 450, the default resource
 * limits, and include resolution through @p inc (include_system and
 * include_local). Initializes the glslang process on the first call and
 * never finalizes it.
 * @param input The input to fill.
 * @param src The NUL-terminated source; must outlive the input.
 * @param stage OPENPETE_MOD_GLSL_STAGE_VERT or OPENPETE_MOD_GLSL_STAGE_FRAG.
 * @param inc The include context; must outlive the input. */
static void glsl_input_init(glslang_input_t* input, const char* src, int stage,
                            const openpete_mod_glsl_include_t* inc) {
    /* Threads may race to the first call: glslang_initialize_process is
     * thread-safe and reference-counted, so a second initialization only
     * raises the count. */
    static atomic_int s_glslang_up;
    if (!atomic_load_explicit(&s_glslang_up, memory_order_acquire)) {
        glslang_initialize_process();  /* process-lifetime; never finalized */
        atomic_store_explicit(&s_glslang_up, 1, memory_order_release);
    }
    memset(input, 0, sizeof *input);
    input->language = GLSLANG_SOURCE_GLSL;
    input->stage = (glslang_stage_t)stage;
    input->client = GLSLANG_CLIENT_VULKAN;
    /* vulkan1.0 - matches the engine's own `glslangValidator -V` builds */
    input->client_version = GLSLANG_TARGET_VULKAN_1_0;
    input->target_language = GLSLANG_TARGET_SPV;
    input->target_language_version = GLSLANG_TARGET_SPV_1_0;
    input->code = src;
    input->default_version = 450;
    input->default_profile = GLSLANG_NO_PROFILE;
    input->messages = GLSLANG_MSG_DEFAULT_BIT;
    input->resource = glslang_default_resource();
    input->callbacks.include_system = include_system;
    input->callbacks.include_local = include_local;
    input->callbacks.free_include_result = include_free;
    input->callbacks_ctx = (void*)inc;
}

/** @brief Create a glslang shader for an input and inject a preamble after its `#version`.
 *
 * The preamble lets a profile define reach the contract include without
 * the mod's source knowing which profile it is in.
 * @param input The filled input.
 * @param preamble The text to inject, or NULL.
 * @return The shader, or NULL when glslang cannot create one. */
static glslang_shader_t* glsl_shader_new(const glslang_input_t* input, const char* preamble) {
    glslang_shader_t* sh = glslang_shader_create(input);
    if (sh && preamble) glslang_shader_set_preamble(sh, preamble);
    return sh;
}

char* openpete_mod_glsl_preprocess(const char* src, int stage,
                                   const openpete_mod_glsl_include_t* inc,
                                   const char* preamble, const char* log_path,
                                   size_t* len_out) {
    MOD_LT_BEGIN(lt0);
    glslang_input_t input;
    glsl_input_init(&input, src, stage, inc);
    glslang_shader_t* sh = glsl_shader_new(&input, preamble);
    MOD_LT_END(MOD_LT_PRE_SETUP, lt0);
    if (!sh) return NULL;
    char* out = NULL;
    MOD_LT_BEGIN(lt1);
    const int ok = glslang_shader_preprocess(sh, &input);
    MOD_LT_END(MOD_LT_PRE_RUN, lt1);
    if (ok) {
        const char* code = glslang_shader_get_preprocessed_code(sh);
        out = code ? strdup(code) : NULL;
        if (out && len_out) *len_out = strlen(out);
    } else {
        write_log(log_path, "preprocess", glslang_shader_get_info_log(sh),
                  glslang_shader_get_info_debug_log(sh));
    }
    MOD_LT_BEGIN(lt2);
    glslang_shader_delete(sh);
    MOD_LT_END(MOD_LT_PRE_DEL, lt2);
    return out;
}

size_t openpete_mod_glsl_compile(const char* src, int stage,
                                 const openpete_mod_glsl_include_t* inc,
                                 const char* preamble, const char* log_path,
                                 uint32_t** out_words) {
    glslang_input_t input;
    glsl_input_init(&input, src, stage, inc);
    glslang_shader_t* sh = glsl_shader_new(&input, preamble);
    if (!sh) return 0;
    if (!glslang_shader_preprocess(sh, &input) ||
        !glslang_shader_parse(sh, &input)) {
        write_log(log_path, "parse", glslang_shader_get_info_log(sh),
                  glslang_shader_get_info_debug_log(sh));
        glslang_shader_delete(sh);
        return 0;
    }
    glslang_program_t* prog = glslang_program_create();
    glslang_program_add_shader(prog, sh);
    if (!glslang_program_link(prog, GLSLANG_MSG_SPV_RULES_BIT |
                                    GLSLANG_MSG_VULKAN_RULES_BIT)) {
        write_log(log_path, "link", glslang_program_get_info_log(prog),
                  glslang_program_get_info_debug_log(prog));
        glslang_program_delete(prog);
        glslang_shader_delete(sh);
        return 0;
    }
    glslang_program_SPIRV_generate(prog, (glslang_stage_t)stage);
    size_t words = glslang_program_SPIRV_get_size(prog);
    uint32_t* buf = words ? (uint32_t*)malloc(words * sizeof(uint32_t)) : NULL;
    if (buf) glslang_program_SPIRV_get(prog, buf);
    const char* spv_msg = glslang_program_SPIRV_get_messages(prog);
    if (spv_msg && *spv_msg)
        OPL_INFO_F("mods", "shader: glslang: %s", spv_msg);
    glslang_program_delete(prog);
    glslang_shader_delete(sh);
    if (!buf) return 0;
    *out_words = buf;
    return words;
}
#endif /* OPENPETE_NO_GLSLANG */

int openpete_mod_glsl_prewarm(void) {
    openpete_mod_glsl_include_t inc;
    memset(&inc, 0, sizeof inc);
    char* out = openpete_mod_glsl_preprocess("#version 450\nvoid main() {}\n",
                                             OPENPETE_MOD_GLSL_STAGE_FRAG, &inc, NULL, NULL, NULL);
    const int ok = out != NULL;
    free(out);
    return ok ? 0 : -1;
}
