/* The in-game settings menu on the OpenGL renderer: draws what menu.cpp built (MenuDraw) over the presented picture.
 * Included by nvn_gl.c; called by job_present on the render thread between the picture's blit and SwapBuffers.
 *
 * The menu draws in a CONTEXT OF ITS OWN (sharing objects with the renderer's): the renderer caches the GL state it set
 * (gs_*, its pair programs, the ARB programs, blend and depth state), and nothing of the menu may change that. The order
 * on the GPU is kept with two fences: the menu waits for the picture, the renderer's SwapBuffers waits for the menu.
 * Costs nothing while the menu shows nothing (menu_frame returns 0).
 *
 * Shaders: SPIR-V made ahead of time (menu_gl_spv.h, scripts/gl_shaders.sh), taken by the driver through
 * GL_ARB_gl_spirv; without it the menu stays off and the log says so. */
#include "menu.h"
#include "menu_gl_spv.h"

typedef void (APIENTRY *mg_shader_binary_t)(GLsizei, const GLuint *, GLenum, const void *, GLsizei);
typedef void (APIENTRY *mg_specialize_t)(GLuint, const char *, GLuint, const GLuint *, const GLuint *);
typedef void (APIENTRY *mg_u4f_t)(GLuint, GLint, GLfloat, GLfloat, GLfloat, GLfloat);
typedef void (APIENTRY *mg_vao_t)(GLsizei, GLuint *);
typedef void (APIENTRY *mg_vab_t)(GLuint, GLuint, GLuint, ptrdiff_t, GLsizei);
typedef void (APIENTRY *mg_veb_t)(GLuint, GLuint);
typedef void (APIENTRY *mg_ena_t)(GLuint, GLuint);
typedef void (APIENTRY *mg_fmt_t)(GLuint, GLuint, GLint, GLenum, GLboolean, GLuint);
typedef void (APIENTRY *mg_bind_t)(GLuint, GLuint, GLuint);
typedef void (APIENTRY *mg_bindvao_t)(GLuint);
typedef void (APIENTRY *mg_texs_t)(GLenum, GLsizei, GLuint *);
typedef void (APIENTRY *mg_store_t)(GLuint, GLsizei, GLenum, GLsizei, GLsizei);
typedef void (APIENTRY *mg_sub_t)(GLuint, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void *);
typedef void (APIENTRY *mg_tpi_t)(GLuint, GLenum, GLint);
typedef void (APIENTRY *mg_unit_t)(GLuint, GLuint);
typedef void (APIENTRY *mg_dbv_t)(GLenum, GLsizei, GLenum, const void *, GLint);
typedef void (APIENTRY *mg_bfs_t)(GLenum, GLenum, GLenum, GLenum);
typedef void (APIENTRY *mg_shsrc_t)(GLuint, GLsizei, const char *const *, const GLint *);
typedef void (APIENTRY *mg_shcomp_t)(GLuint);
typedef void (APIENTRY *mg_shget_t)(GLuint, GLenum, GLint *);
typedef void (APIENTRY *mg_shlog_t)(GLuint, GLsizei, GLsizei *, char *);
typedef GLint (APIENTRY *mg_uloc_t)(GLuint, const char *);
typedef void (APIENTRY *mg_u4f_loc_t)(GLint, GLfloat, GLfloat, GLfloat, GLfloat);
typedef void (APIENTRY *mg_bsmp_t)(GLuint, GLuint);
static struct {
    int state;                                     /* 0 not tried, 1 ready, -1 failed (the menu stays off) */
    HGLRC rc;
    GLuint prog, vao, vbo, ibo, font;
    GLuint dxfbo, dxtex;                           /* this context's framebuffer on the DXGI picture (nvn_gl_dxgi.c) */
    int font_w, font_h;
    mg_u4f_t u4f; mg_bindvao_t bind_vao; mg_unit_t unit; mg_dbv_t draw; mg_bfs_t blend;
    int post_state;                                /* 0 not tried, 1 ready, -1 failed */
    GLuint post_prog, post_vao, post_smp;
    GLint u_uv, u_texel, u_params;
    mg_u4f_loc_t uni4f; mg_bsmp_t bind_smp;
} g_mg;

static int mg_init(HGLRC main_rc) {
    g_mg.state = -1;
    if (!wglGetProcAddress("glSpecializeShader")) { printf("menu: OpenGL: the driver lacks GL_ARB_gl_spirv (OpenGL 4.6): no in-game menu\n"); return 0; }
    g_mg.rc = wglCreateContext(g_dc);
    if (!g_mg.rc || !wglShareLists(main_rc, g_mg.rc) || !wglMakeCurrent(g_dc, g_mg.rc)) { printf("menu: OpenGL: no context of its own (error %lu): no in-game menu\n", GetLastError()); return 0; }
    mg_shader_binary_t shader_binary = (mg_shader_binary_t)wglGetProcAddress("glShaderBinary");
    mg_specialize_t specialize = (mg_specialize_t)wglGetProcAddress("glSpecializeShader");
    mg_vao_t vaos = (mg_vao_t)wglGetProcAddress("glCreateVertexArrays");
    mg_vab_t vab = (mg_vab_t)wglGetProcAddress("glVertexArrayVertexBuffer");
    mg_veb_t veb = (mg_veb_t)wglGetProcAddress("glVertexArrayElementBuffer");
    mg_ena_t ena = (mg_ena_t)wglGetProcAddress("glEnableVertexArrayAttrib");
    mg_fmt_t fmt = (mg_fmt_t)wglGetProcAddress("glVertexArrayAttribFormat");
    mg_bind_t bind = (mg_bind_t)wglGetProcAddress("glVertexArrayAttribBinding");
    g_mg.u4f = (mg_u4f_t)wglGetProcAddress("glProgramUniform4f");
    g_mg.bind_vao = (mg_bindvao_t)wglGetProcAddress("glBindVertexArray");
    g_mg.unit = (mg_unit_t)wglGetProcAddress("glBindTextureUnit");
    g_mg.draw = (mg_dbv_t)wglGetProcAddress("glDrawElementsBaseVertex");
    g_mg.blend = (mg_bfs_t)wglGetProcAddress("glBlendFuncSeparate");
    GLuint sh[2] = {glCreateShader(0x8B31 /* VERTEX */), glCreateShader(0x8B30 /* FRAGMENT */)};
    shader_binary(1, &sh[0], 0x9551 /* SHADER_BINARY_FORMAT_SPIR_V */, k_menu_gl_vert_spv, (GLsizei)sizeof k_menu_gl_vert_spv);
    shader_binary(1, &sh[1], 0x9551, k_menu_gl_frag_spv, (GLsizei)sizeof k_menu_gl_frag_spv);
    specialize(sh[0], "main", 0, NULL, NULL);
    specialize(sh[1], "main", 0, NULL, NULL);
    GLint ok = 0;
    g_mg.prog = glCreateProgram();
    glAttachShader(g_mg.prog, sh[0]); glAttachShader(g_mg.prog, sh[1]);
    glLinkProgram(g_mg.prog);
    glGetProgramiv(g_mg.prog, 0x8B82 /* LINK_STATUS */, &ok);
    glDeleteShader(sh[0]); glDeleteShader(sh[1]);
    if (!ok) { char log[512] = ""; glGetProgramInfoLog(g_mg.prog, sizeof log, NULL, log); printf("menu: OpenGL: the menu's shaders do not link: %s\n", log); wglMakeCurrent(g_dc, main_rc); return 0; }
    vaos(1, &g_mg.vao);
    glCreateBuffers(1, &g_mg.vbo); glCreateBuffers(1, &g_mg.ibo);
    vab(g_mg.vao, 0, g_mg.vbo, 0, 20);
    veb(g_mg.vao, g_mg.ibo);
    for (GLuint a = 0; a < 3; a++) { ena(g_mg.vao, a); bind(g_mg.vao, a, 0); }
    fmt(g_mg.vao, 0, 2, GL_FLOAT, GL_FALSE, 0);
    fmt(g_mg.vao, 1, 2, GL_FLOAT, GL_FALSE, 8);
    fmt(g_mg.vao, 2, 4, GL_UNSIGNED_BYTE, GL_TRUE, 16);
    wglMakeCurrent(g_dc, main_rc);
    g_mg.state = 1;
    printf("menu: OpenGL: ready (own context, SPIR-V shaders)\n");
    return 1;
}

static void mg_font(void) {                       /* the atlas: made once, again when menu.cpp rebuilds it */
    int w = 0, h = 0;
    const unsigned char *px = menu_font_rgba(&w, &h);
    if (!px || (g_mg.font && w == g_mg.font_w && h == g_mg.font_h)) return;
    mg_texs_t texs = (mg_texs_t)wglGetProcAddress("glCreateTextures");
    mg_store_t store = (mg_store_t)wglGetProcAddress("glTextureStorage2D");
    mg_sub_t sub = (mg_sub_t)wglGetProcAddress("glTextureSubImage2D");
    mg_tpi_t tpi = (mg_tpi_t)wglGetProcAddress("glTextureParameteri");
    if (g_mg.font) glDeleteTextures(1, &g_mg.font);
    texs(GL_TEXTURE_2D, 1, &g_mg.font);
    store(g_mg.font, 1, 0x8058 /* RGBA8 */, w, h);
    sub(g_mg.font, 0, 0, 0, w, h, 0x1908 /* RGBA */, GL_UNSIGNED_BYTE, px);
    tpi(g_mg.font, GL_TEXTURE_MIN_FILTER, GL_LINEAR); tpi(g_mg.font, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    tpi(g_mg.font, GL_TEXTURE_WRAP_S, 0x812F /* CLAMP_TO_EDGE */); tpi(g_mg.font, GL_TEXTURE_WRAP_T, 0x812F);
    g_mg.font_w = w; g_mg.font_h = h;
}

static void mg_shot(int W, int H, int top_first) {      /* SSBU_MENU_TEST: the window's picture with the menu, as a BMP */
    char path[MAX_PATH];
    if (!menu_shot_wanted(path, sizeof path)) return;
    unsigned char *px = malloc((size_t)W * H * 3);
    FILE *f = px ? fopen(path, "wb") : NULL;
    if (f) {
        int row = (W * 3 + 3) & ~3;
        uint32_t size = 54 + (uint32_t)row * H;
        uint8_t hd[54] = {'B', 'M'};
        memcpy(hd + 2, &size, 4); hd[10] = 54; hd[14] = 40;
        memcpy(hd + 18, &W, 4); memcpy(hd + 22, &H, 4); hd[26] = 1; hd[28] = 24;
        fwrite(hd, 1, 54, f);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        if (top_first) { glBindFramebuffer(GL_READ_FRAMEBUFFER_, g_mg.dxfbo); glReadBuffer(GL_COLOR_ATTACHMENT0_); }      /* the DXGI picture (nvn_gl_dxgi.c) */
        else glReadBuffer(GL_BACK);
        glReadPixels(0, 0, W, H, 0x80E0 /* BGR */, GL_UNSIGNED_BYTE, px);      /* the window: bottom-up rows, as a BMP stores them */
        for (int k = 0; k < H; k++) { int y = top_first ? H - 1 - k : k; fwrite(px + (size_t)y * W * 3, 1, (size_t)W * 3, f); fwrite("\0\0\0", 1, (size_t)(row - W * 3), f); }
        fclose(f);
    }
    free(px);
    menu_shot_done(path, W, H, f != NULL);
}

static void menu_gl_draw(int W, int H) {
    MenuDraw d;
    if (g_mg.state < 0 || !menu_enabled() || W <= 0 || H <= 0) return;
    if (!menu_frame(W, H, &d) || !d.nidx || !d.nvtx) return;
    HGLRC main_rc = wglGetCurrentContext();
    if (!g_mg.state && !mg_init(main_rc)) return;
    void *picture = glFenceSync(0x9117 /* SYNC_GPU_COMMANDS_COMPLETE */, 0);
    glFlush();
    if (!wglMakeCurrent(g_dc, g_mg.rc)) { glDeleteSync(picture); return; }
    glWaitSync(picture, 0, 0xFFFFFFFFFFFFFFFFull);
    glDeleteSync(picture);
    mg_font();
    glNamedBufferData(g_mg.vbo, (ptrdiff_t)d.nvtx * 20, d.vtx, 0x88E0 /* STREAM_DRAW */);
    glNamedBufferData(g_mg.ibo, (ptrdiff_t)d.nidx * 2, d.idx, 0x88E0);
    int top_first = g_dx.state == 1 && g_dx.tex;  /* the DXGI picture: rows top first (the window's: bottom first) */
    if (top_first) {
        if (!g_mg.dxfbo) glGenFramebuffers(1, &g_mg.dxfbo);
        glBindFramebuffer(GL_FRAMEBUFFER_, g_mg.dxfbo);
        if (g_mg.dxtex != g_dx.tex) { glFramebufferTexture(GL_FRAMEBUFFER_, GL_COLOR_ATTACHMENT0_, g_dx.tex, 0); g_mg.dxtex = g_dx.tex; }
    } else glBindFramebuffer(GL_FRAMEBUFFER_, 0);
    glViewport(0, 0, W, H);
    glEnable(GL_BLEND);
    g_mg.blend(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE);
    glEnable(GL_SCISSOR_TEST);
    glUseProgram(g_mg.prog);
    if (top_first) g_mg.u4f(g_mg.prog, 0, 2.0f / d.disp_w, 2.0f / d.disp_h, -1.0f, -1.0f);
    else g_mg.u4f(g_mg.prog, 0, 2.0f / d.disp_w, -2.0f / d.disp_h, -1.0f, 1.0f);
    g_mg.bind_vao(g_mg.vao);
    g_mg.unit(0, g_mg.font);
    for (int i = 0; i < d.ncmd; i++) {
        const MenuCmd *c = &d.cmd[i];
        float x0 = c->clip[0] < 0 ? 0 : c->clip[0], y0 = c->clip[1] < 0 ? 0 : c->clip[1];
        float x1 = c->clip[2] > (float)W ? (float)W : c->clip[2], y1 = c->clip[3] > (float)H ? (float)H : c->clip[3];
        if (x1 <= x0 || y1 <= y0) continue;
        glScissor((GLint)x0, (GLint)(top_first ? y0 : (float)H - y1), (GLsizei)(x1 - x0), (GLsizei)(y1 - y0));
        g_mg.draw(GL_TRIANGLES, (GLsizei)c->count, GL_UNSIGNED_SHORT, (const void *)(uintptr_t)(c->idx_off * 2u), (GLint)c->vtx_off);
    }
    mg_shot(W, H, top_first);
    void *menu = glFenceSync(0x9117, 0);
    glFlush();
    wglMakeCurrent(g_dc, main_rc);
    glWaitSync(menu, 0, 0xFFFFFFFFFFFFFFFFull);
    glDeleteSync(menu);
}

static int mg_post_init(void) {
    g_mg.post_state = -1;
    mg_shsrc_t shsrc = (mg_shsrc_t)wglGetProcAddress("glShaderSource");
    mg_shcomp_t shcomp = (mg_shcomp_t)wglGetProcAddress("glCompileShader");
    mg_shget_t shget = (mg_shget_t)wglGetProcAddress("glGetShaderiv");
    mg_shlog_t shlog = (mg_shlog_t)wglGetProcAddress("glGetShaderInfoLog");
    mg_uloc_t uloc = (mg_uloc_t)wglGetProcAddress("glGetUniformLocation");
    mg_vao_t vaos = (mg_vao_t)wglGetProcAddress("glCreateVertexArrays");
    g_mg.uni4f = (mg_u4f_loc_t)wglGetProcAddress("glUniform4f");
    g_mg.bind_smp = (mg_bsmp_t)wglGetProcAddress("glBindSampler");
    if (!shsrc || !shcomp || !shget || !uloc || !vaos || !g_mg.uni4f || !g_mg.bind_smp) {
        printf("nvn_gl: post-process: missing GL entry points\n");
        return 0;
    }
    static const char *const vs_src =
        "#version 450 core\n"
        "layout(location=0) out vec2 v_t;\n"
        "void main() {\n"
        "  vec2 p = vec2(float((gl_VertexID & 1) * 4 - 1), float((gl_VertexID & 2) * 2 - 1));\n"
        "  gl_Position = vec4(p, 0.0, 1.0);\n"
        "  v_t = p * 0.5 + 0.5;\n"
        "}\n";
    static const char *const fs_src =
        "#version 450 core\n"
        "layout(location=0) in vec2 v_t;\n"
        "layout(location=0) out vec4 fragColor;\n"
        "layout(binding=0) uniform sampler2D u_tex;\n"
        "uniform vec4 u_uv;\n"
        "uniform vec4 u_texel;\n"
        "uniform vec4 u_params;\n"
        "vec3 to_srgb(vec3 c) {\n"
        "  c = max(c, vec3(0.0));\n"
        "  return mix(12.92 * c, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), c));\n"
        "}\n"
        "vec3 fetch(vec2 p, vec2 lo, vec2 hi) {\n"
        "  vec3 c = texture(u_tex, clamp(p, lo, hi)).rgb;\n"
        "  return u_texel.w > 0.5 ? to_srgb(c) : c;\n"
        "}\n"
        "float luma(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }\n"
        "void main() {\n"
        "  float ty = u_texel.z > 0.5 ? (1.0 - v_t.y) : v_t.y;\n"
        "  vec2 uv = u_uv.xy + vec2(v_t.x, ty) * u_uv.zw;\n"
        "  vec2 lo = u_uv.xy + 0.5 * u_texel.xy;\n"
        "  vec2 hi = u_uv.xy + u_uv.zw - 0.5 * u_texel.xy;\n"
        "  vec2 px = u_texel.xy;\n"
        "  vec3 col = fetch(uv, lo, hi);\n"
        "  if (u_params.x > 0.5) {\n"
        "    vec3 nw = fetch(uv + vec2(-px.x, -px.y), lo, hi);\n"
        "    vec3 ne = fetch(uv + vec2( px.x, -px.y), lo, hi);\n"
        "    vec3 sw = fetch(uv + vec2(-px.x,  px.y), lo, hi);\n"
        "    vec3 se = fetch(uv + vec2( px.x,  px.y), lo, hi);\n"
        "    float lM = luma(col), lNW = luma(nw), lNE = luma(ne), lSW = luma(sw), lSE = luma(se);\n"
        "    float lMin = min(lM, min(min(lNW, lNE), min(lSW, lSE)));\n"
        "    float lMax = max(lM, max(max(lNW, lNE), max(lSW, lSE)));\n"
        "    if (lMax - lMin >= max(0.0312, lMax * 0.125)) {\n"
        "      vec2 dir = vec2(-((lNW + lNE) - (lSW + lSE)), (lNW + lSW) - (lNE + lSE));\n"
        "      float dirR = max((lNW + lNE + lSW + lSE) * 0.03125, 1.0 / 128.0);\n"
        "      float rcpM = 1.0 / (min(abs(dir.x), abs(dir.y)) + dirR);\n"
        "      dir = clamp(dir * rcpM, vec2(-8.0), vec2(8.0)) * px;\n"
        "      vec3 a = 0.5 * (fetch(uv + dir * (1.0/3.0 - 0.5), lo, hi) + fetch(uv + dir * (2.0/3.0 - 0.5), lo, hi));\n"
        "      vec3 b = a * 0.5 + 0.25 * (fetch(uv + dir * -0.5, lo, hi) + fetch(uv + dir * 0.5, lo, hi));\n"
        "      float lB = luma(b);\n"
        "      col = (lB < lMin || lB > lMax) ? a : b;\n"
        "    }\n"
        "  }\n"
        "  if (u_params.y > 0.01) {\n"
        "    vec3 n = fetch(uv + vec2(0.0, -px.y), lo, hi);\n"
        "    vec3 s = fetch(uv + vec2(0.0,  px.y), lo, hi);\n"
        "    vec3 w = fetch(uv + vec2(-px.x, 0.0), lo, hi);\n"
        "    vec3 e = fetch(uv + vec2( px.x, 0.0), lo, hi);\n"
        "    vec3 mn = min(col, min(min(n, s), min(w, e)));\n"
        "    vec3 mx = max(col, max(max(n, s), max(w, e)));\n"
        "    vec3 amp = sqrt(clamp(min(mn, 1.0 - mx) / max(mx, vec3(1e-4)), 0.0, 1.0));\n"
        "    vec3 wt = -amp * (u_params.y * 0.20);\n"
        "    col = clamp((col + (n + s + w + e) * wt) / (1.0 + 4.0 * wt), 0.0, 1.0);\n"
        "  }\n"
        "  fragColor = vec4(clamp(col, 0.0, 1.0), 1.0);\n"
        "}\n";
    GLuint sh[2] = {glCreateShader(0x8B31), glCreateShader(0x8B30)};
    shsrc(sh[0], 1, &vs_src, NULL);
    shsrc(sh[1], 1, &fs_src, NULL);
    for (int i = 0; i < 2; i++) {
        GLint ok = 0;
        shcomp(sh[i]);
        shget(sh[i], 0x8B81 /* COMPILE_STATUS */, &ok);
        if (!ok) {
            char log[512] = "";
            if (shlog) shlog(sh[i], sizeof log, NULL, log);
            printf("nvn_gl: post-process shader %d compile failed: %s\n", i, log);
            glDeleteShader(sh[0]); glDeleteShader(sh[1]);
            return 0;
        }
    }
    g_mg.post_prog = glCreateProgram();
    glAttachShader(g_mg.post_prog, sh[0]); glAttachShader(g_mg.post_prog, sh[1]);
    glLinkProgram(g_mg.post_prog);
    glDeleteShader(sh[0]); glDeleteShader(sh[1]);
    GLint ok = 0;
    glGetProgramiv(g_mg.post_prog, 0x8B82, &ok);
    if (!ok) {
        char log[512] = "";
        glGetProgramInfoLog(g_mg.post_prog, sizeof log, NULL, log);
        printf("nvn_gl: post-process link failed: %s\n", log);
        return 0;
    }
    g_mg.u_uv = uloc(g_mg.post_prog, "u_uv");
    g_mg.u_texel = uloc(g_mg.post_prog, "u_texel");
    g_mg.u_params = uloc(g_mg.post_prog, "u_params");
    vaos(1, &g_mg.post_vao);
    glGenSamplers(1, &g_mg.post_smp);
    glSamplerParameteri(g_mg.post_smp, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glSamplerParameteri(g_mg.post_smp, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glSamplerParameteri(g_mg.post_smp, GL_TEXTURE_WRAP_S, 0x812F);
    glSamplerParameteri(g_mg.post_smp, GL_TEXTURE_WRAP_T, 0x812F);
    g_mg.post_state = 1;
    printf("nvn_gl: post-process pass ready (FXAA + CAS sharpening)\n");
    return 1;
}

static int post_gl_draw(GLuint src_tex, int tex_w, int tex_h, int is_srgb, const int sr[4], const int d4[4], int win_w, int win_h, int wflip, int fxaa, int sharp) {
    static const float k_sharp_val[4] = {0.0f, 0.35f, 0.65f, 0.95f};
    if ((!fxaa && sharp <= 0) || g_mg.state < 0 || g_mg.post_state < 0 || !src_tex || tex_w <= 0 || tex_h <= 0 || d4[2] <= 0 || d4[3] <= 0) return 0;
    HGLRC main_rc = wglGetCurrentContext();
    if (!g_mg.state && !mg_init(main_rc)) return 0;
    void *picture = glFenceSync(0x9117, 0);
    glFlush();
    if (!wglMakeCurrent(g_dc, g_mg.rc)) { glDeleteSync(picture); return 0; }
    glWaitSync(picture, 0, 0xFFFFFFFFFFFFFFFFull);
    glDeleteSync(picture);
    if (g_mg.post_state == 0 && !mg_post_init()) {
        wglMakeCurrent(g_dc, main_rc);
        return 0;
    }
    int top_first = !wflip && g_dx.state == 1 && g_dx.tex;
    if (top_first) {
        if (!g_mg.dxfbo) glGenFramebuffers(1, &g_mg.dxfbo);
        glBindFramebuffer(GL_FRAMEBUFFER_, g_mg.dxfbo);
        if (g_mg.dxtex != g_dx.tex) { glFramebufferTexture(GL_FRAMEBUFFER_, GL_COLOR_ATTACHMENT0_, g_dx.tex, 0); g_mg.dxtex = g_dx.tex; }
    } else glBindFramebuffer(GL_FRAMEBUFFER_, 0);
    glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glDisable(GL_SCISSOR_TEST); glDisable(GL_FRAMEBUFFER_SRGB_);
    glViewport(d4[0], wflip ? (win_h - d4[1] - d4[3]) : d4[1], d4[2], d4[3]);
    glUseProgram(g_mg.post_prog);
    g_mg.bind_vao(g_mg.post_vao);
    g_mg.unit(0, src_tex);
    g_mg.bind_smp(0, g_mg.post_smp);
    g_mg.uni4f(g_mg.u_uv, (float)sr[0] / (float)tex_w, (float)sr[1] / (float)tex_h, (float)sr[2] / (float)tex_w, (float)sr[3] / (float)tex_h);
    g_mg.uni4f(g_mg.u_texel, 1.0f / (float)tex_w, 1.0f / (float)tex_h, wflip ? 1.0f : 0.0f, is_srgb ? 1.0f : 0.0f);
    g_mg.uni4f(g_mg.u_params, fxaa ? 1.0f : 0.0f, k_sharp_val[sharp < 0 ? 0 : sharp > 3 ? 3 : sharp], 0.0f, 0.0f);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    g_mg.bind_smp(0, 0);
    void *done = glFenceSync(0x9117, 0);
    glFlush();
    wglMakeCurrent(g_dc, main_rc);
    glWaitSync(done, 0, 0xFFFFFFFFFFFFFFFFull);
    glDeleteSync(done);
    return 1;
}
