// =====================================================================
// main.c — Mortal Kompa para RetroPie / Raspberry Pi
// ---------------------------------------------------------------------
// Corre el MISMO juego de la carpeta web/ (el de la app de Google TV) sin
// navegador: QuickJS ejecuta el JavaScript y este programa le da lo poco
// que el juego usa de un navegador (lienzo 2D, sonido, video, joysticks),
// dibujando directo con la placa de video (OpenGL ES 2 por SDL2).
//   gfx.c   lienzo 2D       media.c  carga en hilos, sonido y video
//   input.c joysticks       shim.js  "navegador" mínimo en JavaScript
// =====================================================================
#include "mk.h"
#include <sys/stat.h>
#include <errno.h>
#include <signal.h>
#include <unistd.h>

static char g_base[1024], g_conf[1024];
static JSRuntime *rt;
static JSContext *cx;
static int g_quit, g_boot = 1, g_raf;   // g_boot: todavía no empezó el bucle
static Uint32 g_max_ms;            // solo para pruebas: MK_MAX_MS
SDL_Window *g_win;

double mk_now(void) {
    static Uint64 t0; Uint64 t = SDL_GetPerformanceCounter();
    if (!t0) t0 = t;
    return (double)(t - t0) * 1000.0 / (double)SDL_GetPerformanceFrequency();
}

// Busca primero en retropie/overlay (imágenes y videos adaptados a la Pi)
// y después en web/
int mk_resolve(const char *rel, char *out, size_t n) {
    struct stat st;
    if (strstr(rel, "..")) return 0;
    snprintf(out, n, "%s/retropie/overlay/%s", g_base, rel);
    if (!stat(out, &st) && S_ISREG(st.st_mode)) return 1;
    snprintf(out, n, "%s/web/%s", g_base, rel);
    return !stat(out, &st) && S_ISREG(st.st_mode);
}

char *mk_read(const char *path, size_t *len) {
    FILE *f = fopen(path, "rb"); if (!f) return NULL;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    char *b = n >= 0 ? malloc(n + 1) : NULL;
    if (b) { size_t r = fread(b, 1, n, f); b[r] = 0; if (len) *len = r; }
    fclose(f); return b;
}

static void dump_error(void) {
    JSValue e = JS_GetException(cx);
    const char *s = JS_ToCString(cx, e);
    fprintf(stderr, "[JS] %s\n", s ? s : "?"); JS_FreeCString(cx, s);
    JSValue st = JS_GetPropertyStr(cx, e, "stack");
    if (!JS_IsUndefined(st)) { s = JS_ToCString(cx, st); fprintf(stderr, "%s\n", s ? s : ""); JS_FreeCString(cx, s); }
    JS_FreeValue(cx, st); JS_FreeValue(cx, e);
}

static void run_jobs(void) {
    JSContext *c; int r;
    while ((r = JS_ExecutePendingJob(rt, &c)) != 0) if (r < 0) dump_error();
}

static void on_reject(JSContext *c, JSValueConst p, JSValueConst reason, bool handled, void *o) {
    (void)p; (void)o;
    if (handled || !getenv("MK_DEBUG")) return;
    const char *s = JS_ToCString(c, reason);
    fprintf(stderr, "[promesa rechazada] %s\n", s ? s : "?"); JS_FreeCString(c, s);
}

static JSModuleDef *load_module(JSContext *c, const char *name, void *o) {
    (void)o; char path[2048]; size_t n;
    char *src = mk_resolve(name, path, sizeof path) ? mk_read(path, &n) : NULL;
    if (!src) { JS_ThrowReferenceError(c, "no encontré el módulo %s", name); return NULL; }
    JSValue v = JS_Eval(c, src, n, name, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    free(src);
    if (JS_IsException(v)) return NULL;
    JSModuleDef *m = JS_VALUE_GET_PTR(v); JS_FreeValue(c, v); return m;
}

// ---------------------------------------------------------------------
// Funciones que ve shim.js como N.xxx(...)
// ---------------------------------------------------------------------
#define FN(name) static JSValue name(JSContext *c, JSValueConst self, int argc, JSValueConst *argv)
#define UNUSED (void)self; (void)argc; (void)argv; (void)c
static double num(JSContext *c, JSValueConst v) { double d = 0; if (JS_ToFloat64(c, &d, v) || d != d) return 0; return d; }
#define A(i) num(c, argv[i])
#define I(i) ((int)num(c, argv[i]))
#define COL(i) ((uint32_t)(int64_t)num(c, argv[i]))

FN(n_log) { UNUSED; const char *s = JS_ToCString(c, argv[0]); fprintf(stderr, "%s\n", s ? s : ""); JS_FreeCString(c, s); return JS_UNDEFINED; }
FN(n_now) { UNUSED; return JS_NewFloat64(c, mk_now()); }
FN(n_env) { UNUSED; const char *s = JS_ToCString(c, argv[0]); const char *v = s ? getenv(s) : NULL; JS_FreeCString(c, s); return v ? JS_NewString(c, v) : JS_NULL; }
FN(n_quit) { UNUSED; g_quit = 1; return JS_UNDEFINED; }
FN(n_read) {
    UNUSED; char path[2048]; size_t n; const char *s = JS_ToCString(c, argv[0]); if (!s) return JS_EXCEPTION;
    char *b = mk_resolve(s, path, sizeof path) ? mk_read(path, &n) : NULL; JS_FreeCString(c, s);
    if (!b) return JS_NULL;
    JSValue v = JS_NewStringLen(c, b, n); free(b); return v;
}
FN(n_exists) { UNUSED; char path[2048]; const char *s = JS_ToCString(c, argv[0]); if (!s) return JS_EXCEPTION; int r = mk_resolve(s, path, sizeof path); JS_FreeCString(c, s); return JS_NewBool(c, r); }
FN(n_store_load) {
    UNUSED; char p[1100]; snprintf(p, sizeof p, "%s/opciones.json", g_conf); size_t n; char *b = mk_read(p, &n);
    if (!b) return JS_NULL;
    JSValue v = JS_NewStringLen(c, b, n); free(b); return v;
}
FN(n_store_save) {
    UNUSED; char p[1100], t[1110]; snprintf(p, sizeof p, "%s/opciones.json", g_conf); snprintf(t, sizeof t, "%s.tmp", p);
    size_t n; const char *s = JS_ToCStringLen(c, &n, argv[0]); if (!s) return JS_EXCEPTION;
    FILE *f = fopen(t, "wb"); int ok = 0;
    if (f) { ok = fwrite(s, 1, n, f) == n; ok = !fclose(f) && ok; if (ok) ok = !rename(t, p); }
    JS_FreeCString(c, s); if (!ok) fprintf(stderr, "[AVISO] no pude guardar las opciones en %s\n", p);
    return JS_NewBool(c, ok);
}
// lienzo
// durante el arranque el juego dibuja "Cargando..." fuera del bucle: el lienzo
// tiene que quedar listo en el momento
FN(n_canvas) { UNUSED; gfx_canvas(I(0), I(1)); if (g_boot) gfx_frame_begin(); return JS_UNDEFINED; }
FN(n_raf) { UNUSED; g_raf = 1; return JS_UNDEFINED; }
FN(n_save) { UNUSED; gfx_save(); return JS_UNDEFINED; }
FN(n_restore) { UNUSED; gfx_restore(); return JS_UNDEFINED; }
FN(n_setT) { UNUSED; gfx_set_transform(A(0), A(1), A(2), A(3), A(4), A(5)); return JS_UNDEFINED; }
FN(n_mulT) { UNUSED; gfx_mul(A(0), A(1), A(2), A(3), A(4), A(5)); return JS_UNDEFINED; }
FN(n_scaleX) { UNUSED; return JS_NewFloat64(c, gfx_scale_x()); }
FN(n_begin) { UNUSED; gfx_begin(); return JS_UNDEFINED; }
FN(n_move) { UNUSED; gfx_move(A(0), A(1)); return JS_UNDEFINED; }
FN(n_line) { UNUSED; gfx_line(A(0), A(1)); return JS_UNDEFINED; }
FN(n_arc) { UNUSED; gfx_arc(A(0), A(1), A(2), A(3), A(4), I(5)); return JS_UNDEFINED; }
FN(n_arcTo) { UNUSED; gfx_arc_to(A(0), A(1), A(2), A(3), A(4)); return JS_UNDEFINED; }
FN(n_close) { UNUSED; gfx_close(); return JS_UNDEFINED; }
FN(n_rect) { UNUSED; gfx_rect(A(0), A(1), A(2), A(3)); return JS_UNDEFINED; }
FN(n_grad) { UNUSED; gfx_grad(A(0), A(1), A(2), A(3), COL(4), COL(5)); return JS_UNDEFINED; }
FN(n_fill) { UNUSED; gfx_fill(COL(0), A(1)); return JS_UNDEFINED; }
FN(n_stroke) { UNUSED; gfx_stroke(COL(0), A(1), A(2)); return JS_UNDEFINED; }
FN(n_clip) { UNUSED; gfx_clip(); return JS_UNDEFINED; }
FN(n_fillRect) { UNUSED; gfx_fill_rect(A(0), A(1), A(2), A(3), COL(4), A(5)); return JS_UNDEFINED; }
FN(n_image) { UNUSED; gfx_image(I(0), A(1), A(2), A(3), A(4), A(5), A(6), A(7), A(8), A(9), I(10)); return JS_UNDEFINED; }
FN(n_video) { UNUSED; gfx_video(I(0), A(1), A(2), A(3), A(4), A(5), A(6), A(7), A(8)); return JS_UNDEFINED; }
FN(n_text) { // str,x,y,size,align,baseline,stroke,color,alpha
    UNUSED; const char *s = JS_ToCString(c, argv[0]); if (!s) return JS_EXCEPTION;
    gfx_text(s, A(1), A(2), A(3), I(4), I(5), A(6), COL(7), A(8)); JS_FreeCString(c, s); return JS_UNDEFINED;
}
FN(n_measure) { UNUSED; const char *s = JS_ToCString(c, argv[0]); if (!s) return JS_EXCEPTION; double w = gfx_measure(s, A(1)); JS_FreeCString(c, s); return JS_NewFloat64(c, w); }
// carga
FN(n_loadImg) { UNUSED; const char *s = JS_ToCString(c, argv[0]); if (!s) return JS_EXCEPTION; int r = media_load(JOB_IMG, s, I(1)); JS_FreeCString(c, s); return JS_NewInt32(c, r); }
FN(n_loadSnd) { UNUSED; const char *s = JS_ToCString(c, argv[0]); if (!s) return JS_EXCEPTION; int r = media_load(JOB_SND, s, 0); JS_FreeCString(c, s); return JS_NewInt32(c, r); }
FN(n_unload) { UNUSED; gfx_tex_free(I(0)); return JS_UNDEFINED; }
FN(n_texMB) { UNUSED; return JS_NewFloat64(c, gfx_tex_mb()); }
// sonido
FN(n_voice) { UNUSED; return JS_NewInt32(c, snd_play(I(0), A(1), I(2))); }
FN(n_voiceStop) { UNUSED; snd_stop(I(0)); return JS_UNDEFINED; }
FN(n_sfxPause) { UNUSED; snd_pause_all(I(0)); return JS_UNDEFINED; }
FN(n_music) { UNUSED; const char *s = JS_ToCString(c, argv[0]); if (!s) return JS_EXCEPTION; int r = mus_open(s); JS_FreeCString(c, s); return JS_NewBool(c, r); }
FN(n_musicSet) { UNUSED; mus_set(I(0), A(1), I(2)); return JS_UNDEFINED; }
// video
FN(n_vidOpen) { UNUSED; const char *s = JS_ToCString(c, argv[0]); if (!s) return JS_EXCEPTION; int r = vid_open(s, A(1), I(2)); JS_FreeCString(c, s); return JS_NewInt32(c, r); }
FN(n_vidPlay) { UNUSED; vid_play(I(0), I(1)); return JS_UNDEFINED; }
FN(n_vidClose) { UNUSED; vid_close(I(0)); return JS_UNDEFINED; }
FN(n_vidGet) { UNUSED; return JS_NewFloat64(c, vid_get(I(0), I(1))); }

static const struct { const char *n; JSCFunction *f; int a; } FUNCS[] = {
    {"log", n_log, 1}, {"now", n_now, 0}, {"raf", n_raf, 0}, {"env", n_env, 1}, {"quit", n_quit, 0}, {"read", n_read, 1}, {"exists", n_exists, 1},
    {"storeLoad", n_store_load, 0}, {"storeSave", n_store_save, 1}, {"canvas", n_canvas, 2}, {"save", n_save, 0}, {"restore", n_restore, 0},
    {"setT", n_setT, 6}, {"mulT", n_mulT, 6}, {"scaleX", n_scaleX, 0}, {"begin", n_begin, 0}, {"move", n_move, 2}, {"line", n_line, 2},
    {"arc", n_arc, 6}, {"arcTo", n_arcTo, 5}, {"close", n_close, 0}, {"rect", n_rect, 4}, {"grad", n_grad, 6}, {"fill", n_fill, 2},
    {"stroke", n_stroke, 3}, {"clip", n_clip, 0}, {"fillRect", n_fillRect, 6}, {"image", n_image, 11}, {"video", n_video, 9},
    {"text", n_text, 9}, {"measure", n_measure, 2}, {"loadImg", n_loadImg, 2}, {"loadSnd", n_loadSnd, 1}, {"unload", n_unload, 1}, {"texMB", n_texMB, 0},
    {"voice", n_voice, 3}, {"voiceStop", n_voiceStop, 1}, {"sfxPause", n_sfxPause, 1}, {"music", n_music, 1}, {"musicSet", n_musicSet, 3},
    {"vidOpen", n_vidOpen, 3}, {"vidPlay", n_vidPlay, 2}, {"vidClose", n_vidClose, 1}, {"vidGet", n_vidGet, 2},
};

// Llama a una función global __mk* de shim.js con argumentos numéricos
void js_call(const char *fn, int n, const double *a) {
    JSValue g = JS_GetGlobalObject(cx), f = JS_GetPropertyStr(cx, g, fn), v[8];
    for (int i = 0; i < n; i++) v[i] = JS_NewFloat64(cx, a[i]);
    JSValue r = JS_Call(cx, f, g, n, v);
    if (JS_IsException(r)) dump_error();
    JS_FreeValue(cx, r); JS_FreeValue(cx, f); JS_FreeValue(cx, g);
    run_jobs();
}
void js_call_str(const char *fn, const char *s, int b) {
    JSValue g = JS_GetGlobalObject(cx), f = JS_GetPropertyStr(cx, g, fn), v[2] = { JS_NewString(cx, s), JS_NewInt32(cx, b) };
    JSValue r = JS_Call(cx, f, g, 2, v);
    if (JS_IsException(r)) dump_error();
    JS_FreeValue(cx, v[0]); JS_FreeValue(cx, r); JS_FreeValue(cx, f); JS_FreeValue(cx, g);
    run_jobs();
}

static int eval_file(const char *path, const char *name, int flags) {
    size_t n; char *s = mk_read(path, &n);
    if (!s) { fprintf(stderr, "ERROR: falta %s\n", path); return 0; }
    JSValue v = JS_Eval(cx, s, n, name, flags); free(s);
    int ok = !JS_IsException(v); if (!ok) dump_error();
    JS_FreeValue(cx, v); run_jobs(); return ok;
}

// Si el programa se cae, deja escrito en qué paso (sale en /dev/shm/runcommand.log)
static const char *volatile g_paso = "inicio";
static void on_crash(int sig) {
    char b[160]; int n = snprintf(b, sizeof b, "ERROR: el programa se cayó (señal %d) en: %s\n", sig, g_paso);
    if (write(2, b, n) < 0) {}
    signal(sig, SIG_DFL); raise(sig);
}

static void mkdirs(char *p) { for (char *q = p + 1; *q; q++) if (*q == '/') { *q = 0; mkdir(p, 0755); *q = '/'; } mkdir(p, 0755); }

int main(int argc, char **argv) {
    SDL_version v; SDL_GetVersion(&v);
    // la usa el instalador para comprobar que el programa arranca en este sistema
    if (argc > 1 && !strcmp(argv[1], "--version")) { printf("Mortal Kompa para RetroPie, con SDL %d.%d.%d\n", v.major, v.minor, v.patch); return 0; }
    signal(SIGSEGV, on_crash); signal(SIGBUS, on_crash); signal(SIGILL, on_crash); signal(SIGFPE, on_crash); signal(SIGABRT, on_crash);
    snprintf(g_base, sizeof g_base, "%s", argc > 1 ? argv[1] : ".");
    const char *h = getenv("HOME"), *cf = getenv("MK_CONFIG");
    if (cf) snprintf(g_conf, sizeof g_conf, "%s", cf); else snprintf(g_conf, sizeof g_conf, "%s/.config/mortal-kompa", h ? h : ".");
    mkdirs(g_conf);
    if (getenv("MK_MAX_MS")) g_max_ms = atoi(getenv("MK_MAX_MS"));

    g_paso = "iniciar SDL";
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER)) { fprintf(stderr, "ERROR: SDL: %s\n", SDL_GetError()); return 1; }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 0);
    int w = 1280, hh = 720; Uint32 fl = SDL_WINDOW_OPENGL;
    if (getenv("MK_WINDOW")) sscanf(getenv("MK_WINDOW"), "%dx%d", &w, &hh);
    else { SDL_DisplayMode m; if (!SDL_GetDesktopDisplayMode(0, &m)) { w = m.w; hh = m.h; } fl |= SDL_WINDOW_FULLSCREEN_DESKTOP; }
    g_paso = "abrir la pantalla";
    g_win = SDL_CreateWindow("Mortal Kompa", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, w, hh, fl);
    g_paso = "iniciar OpenGL ES";
    SDL_GLContext gl = g_win ? SDL_GL_CreateContext(g_win) : NULL;
    if (!gl) { fprintf(stderr, "ERROR: no pude abrir la pantalla (%s): %s\n", SDL_GetCurrentVideoDriver(), SDL_GetError()); SDL_Quit(); return 1; }
    SDL_GL_SetSwapInterval(1);
    SDL_ShowCursor(SDL_DISABLE);
    g_paso = "preparar el dibujo";
    char p[1200]; snprintf(p, sizeof p, "%s/web/assets/fonts/Roboto-Black.ttf", g_base);
    char p2[1200]; snprintf(p2, sizeof p2, "%s/retropie/overlay/simbolos.ttf", g_base);
    if (!gfx_init(p, p2)) { SDL_Quit(); return 1; }
    SDL_GL_GetDrawableSize(g_win, &w, &hh);
    fprintf(stderr, "Mortal Kompa: SDL %d.%d.%d, video %s, %dx%d, %s\n", v.major, v.minor, v.patch, SDL_GetCurrentVideoDriver(), w, hh, gfx_renderer());
    g_paso = "iniciar el sonido";
    media_init(); snd_init();

    g_paso = "cargar el juego";
    rt = JS_NewRuntime(); JS_SetMaxStackSize(rt, 1024 * 1024);
    JS_SetHostPromiseRejectionTracker(rt, on_reject, NULL);
    JS_SetModuleLoaderFunc(rt, NULL, load_module, NULL);
    cx = JS_NewContext(rt);
    JSValue g = JS_GetGlobalObject(cx), N = JS_NewObject(cx);
    for (size_t i = 0; i < sizeof FUNCS / sizeof *FUNCS; i++) JS_SetPropertyStr(cx, N, FUNCS[i].n, JS_NewCFunction(cx, FUNCS[i].f, FUNCS[i].n, FUNCS[i].a));
    JS_SetPropertyStr(cx, N, "W", JS_NewInt32(cx, w)); JS_SetPropertyStr(cx, N, "H", JS_NewInt32(cx, hh));
    JS_SetPropertyStr(cx, g, "N", N); JS_FreeValue(cx, g);

    gfx_frame_begin();
    snprintf(p, sizeof p, "%s/retropie/shim.js", g_base);
    int ok = eval_file(p, "shim.js", JS_EVAL_TYPE_GLOBAL);
    snprintf(p, sizeof p, "%s/web/js/main.js", g_base);
    ok = ok && eval_file(p, "js/main.js", JS_EVAL_TYPE_MODULE);
    gfx_frame_end(); SDL_GL_SwapWindow(g_win); g_boot = 0;
    g_paso = "abrir los joysticks";
    snprintf(p, sizeof p, "%s/retropie/overlay/gamecontrollerdb.txt", g_base);
    input_init(p);

    g_paso = "el juego";
    int stats = getenv("MK_STATS") != NULL, frames = 0; double st = mk_now(), js = 0;
    while (ok && !g_quit) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) g_quit = 1;
            else input_event(&e);
        }
        if (input_update()) g_quit = 1;      // Select + Start
        media_poll();
        double t0 = mk_now();
        if (!g_raf) { js_call("__mkFrame", 1, &t0); SDL_Delay(3); if (g_max_ms && t0 > g_max_ms) break; continue; }   // cargando: queda la pantalla como está
        gfx_frame_begin();
        js_call("__mkFrame", 1, &t0);
        js += mk_now() - t0;
        gfx_frame_end();
        SDL_GL_SwapWindow(g_win);
        frames++;
        if (stats && mk_now() - st > 2000) {
            fprintf(stderr, "%.1f fps, %.2f ms de CPU por cuadro, %.0f MB de imágenes\n", frames * 1000 / (mk_now() - st), js / frames, gfx_tex_mb());
            frames = 0; js = 0; st = mk_now();
        }
        if (g_max_ms && mk_now() > g_max_ms) g_quit = 1;
    }
    snd_quit();
    vid_close_all();
    SDL_GL_DeleteContext(gl); SDL_DestroyWindow(g_win); SDL_Quit();
    fflush(NULL);
    _Exit(ok ? 0 : 1);        // los hilos de carga mueren con el proceso
}
