// gfx.c — el subconjunto de Canvas 2D que usa el juego, en OpenGL ES 2.
// Todo se junta en tandas de triángulos; las imágenes se guardan sin sus
// márgenes transparentes (menos memoria y menos píxeles para dibujar).
#include "mk.h"
#include <SDL_opengles2.h>
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "stb_truetype.h"

#define GLF(X) X(void,Enable,(GLenum a),(a)) X(void,Disable,(GLenum a),(a)) X(void,BlendFunc,(GLenum a,GLenum b),(a,b)) \
 X(void,Viewport,(GLint a,GLint b,GLsizei c,GLsizei d),(a,b,c,d)) X(void,ClearColor,(GLfloat a,GLfloat b,GLfloat c,GLfloat d),(a,b,c,d)) \
 X(void,Clear,(GLbitfield a),(a)) X(void,GenTextures,(GLsizei a,GLuint*b),(a,b)) X(void,DeleteTextures,(GLsizei a,const GLuint*b),(a,b)) \
 X(void,BindTexture,(GLenum a,GLuint b),(a,b)) X(void,ActiveTexture,(GLenum a),(a)) X(void,TexParameteri,(GLenum a,GLenum b,GLint c),(a,b,c)) \
 X(void,TexImage2D,(GLenum a,GLint b,GLint c,GLsizei d,GLsizei e,GLint f,GLenum g,GLenum h,const void*i),(a,b,c,d,e,f,g,h,i)) \
 X(void,TexSubImage2D,(GLenum a,GLint b,GLint c,GLint d,GLsizei e,GLsizei f,GLenum g,GLenum h,const void*i),(a,b,c,d,e,f,g,h,i)) \
 X(void,PixelStorei,(GLenum a,GLint b),(a,b)) X(GLuint,CreateShader,(GLenum a),(a)) X(void,ShaderSource,(GLuint a,GLsizei b,const GLchar*const*c,const GLint*d),(a,b,c,d)) \
 X(void,CompileShader,(GLuint a),(a)) X(void,GetShaderiv,(GLuint a,GLenum b,GLint*c),(a,b,c)) X(void,GetShaderInfoLog,(GLuint a,GLsizei b,GLsizei*c,GLchar*d),(a,b,c,d)) \
 X(GLuint,CreateProgram,(void),()) X(void,AttachShader,(GLuint a,GLuint b),(a,b)) X(void,BindAttribLocation,(GLuint a,GLuint b,const GLchar*c),(a,b,c)) \
 X(void,LinkProgram,(GLuint a),(a)) X(void,GetProgramiv,(GLuint a,GLenum b,GLint*c),(a,b,c)) X(void,UseProgram,(GLuint a),(a)) \
 X(GLint,GetUniformLocation,(GLuint a,const GLchar*b),(a,b)) X(void,Uniform1i,(GLint a,GLint b),(a,b)) X(void,Uniform2f,(GLint a,GLfloat b,GLfloat c),(a,b,c)) \
 X(void,EnableVertexAttribArray,(GLuint a),(a)) X(void,VertexAttribPointer,(GLuint a,GLint b,GLenum c,GLboolean d,GLsizei e,const void*f),(a,b,c,d,e,f)) \
 X(void,DrawArrays,(GLenum a,GLint b,GLsizei c),(a,b,c)) X(const GLubyte*,GetString,(GLenum a),(a)) X(void,GenFramebuffers,(GLsizei a,GLuint*b),(a,b)) \
 X(void,BindFramebuffer,(GLenum a,GLuint b),(a,b)) X(void,FramebufferTexture2D,(GLenum a,GLenum b,GLenum c,GLuint d,GLint e),(a,b,c,d,e)) \
 X(GLenum,CheckFramebufferStatus,(GLenum a),(a)) X(void,ReadPixels,(GLint a,GLint b,GLsizei c,GLsizei d,GLenum e,GLenum f,void*g),(a,b,c,d,e,f,g))
#define X(r,n,a,b) static r (GL_APIENTRY *p##n) a;
GLF(X)
#undef X

typedef struct { float x, y, u, v; uint8_t c[4]; } Vtx;
typedef struct { float x, y; } Pt;
typedef struct { GLuint tex; int w, h, fw, fh, ox, oy, opaque, used; } Tex;
typedef struct { double m[6]; int clip[4], nclip; } State;
typedef struct { Pt p[72]; int n; } Poly;

#define MAXV 6144
static Vtx vb[MAXV]; static int nv;
static GLuint prog, progV, atlas, fbo, fbtex, curTex; static int curOpaque;
static GLint uScale, uScaleV;
static int winW, winH, cw = 1280, ch = 720, newW, newH, direct;
static Tex *texs; static int ntex, captex; static double texBytes;
static State st, stack[64]; static int sp;
static Poly polys[64]; static int npoly;
static Pt path[4096]; static int npath; static struct { int s, n, closed; } sub[128]; static int nsub; static Pt cur;
static struct { int on; double x0, y0, x1, y1; uint32_t c0, c1; } grad;

static GLuint shader(GLenum t, const char *s) {
    GLuint h = pCreateShader(t); pShaderSource(h, 1, &s, NULL); pCompileShader(h);
    GLint ok; pGetShaderiv(h, GL_COMPILE_STATUS, &ok);
    if (!ok) { char l[512]; pGetShaderInfoLog(h, 512, NULL, l); fprintf(stderr, "ERROR shader: %s\n", l); }
    return h;
}
static GLuint program(const char *fs) {
    static const char *vs = "attribute vec2 p; attribute vec2 t; attribute vec4 c; uniform vec2 s; varying vec2 vt; varying vec4 vc;"
        "void main(){ vt=t; vc=c; gl_Position=vec4(p.x*s.x-1.0, 1.0-p.y*s.y, 0.0, 1.0); }";
    GLuint p = pCreateProgram(); pAttachShader(p, shader(GL_VERTEX_SHADER, vs)); pAttachShader(p, shader(GL_FRAGMENT_SHADER, fs));
    pBindAttribLocation(p, 0, "p"); pBindAttribLocation(p, 1, "t"); pBindAttribLocation(p, 2, "c"); pLinkProgram(p);
    GLint ok; pGetProgramiv(p, GL_LINK_STATUS, &ok); if (!ok) { fprintf(stderr, "ERROR: programa GL\n"); return 0; }
    return p;
}
static GLuint mktex(GLenum fmt, int w, int h, const void *px) {
    GLuint t; pGenTextures(1, &t); pBindTexture(GL_TEXTURE_2D, t);
    pTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); pTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    pTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); pTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    pPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    pTexImage2D(GL_TEXTURE_2D, 0, fmt, w, h, 0, fmt, GL_UNSIGNED_BYTE, px);
    curTex = 0; return t;
}
const char *gfx_renderer(void) { return (const char *)pGetString(GL_RENDERER); }

// ------------------------------------------------------------- texto
#define ASZ 1024
typedef struct { uint32_t cp; short size, stroke; short x, y, w, h, ox, oy; } Glyph;
static stbtt_fontinfo font[2]; static int nfont;
static Glyph gl[2048]; static int ngl, ax, ay, arow;
static short ghash[4096];
static double asc, desc;

static void atlas_reset(void) {
    ngl = 0; ax = 4; ay = 0; arow = 4; memset(ghash, -1, sizeof ghash);
    uint8_t *z = calloc(ASZ * ASZ, 4); for (int y = 0; y < 3; y++) memset(z + y * ASZ * 4, 255, 12);
    pBindTexture(GL_TEXTURE_2D, atlas); pTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, ASZ, ASZ, GL_RGBA, GL_UNSIGNED_BYTE, z); free(z);
    curTex = 0;
}

int gfx_init(const char *f1, const char *f2) {
#define X(r,n,a,b) p##n = (r (GL_APIENTRY *) a)SDL_GL_GetProcAddress("gl" #n); if (!p##n) { fprintf(stderr, "ERROR: falta gl" #n "\n"); return 0; }
    GLF(X)
#undef X
    SDL_GL_GetDrawableSize(g_win, &winW, &winH);
    prog = program("precision mediump float; varying vec2 vt; varying vec4 vc; uniform sampler2D a; void main(){ gl_FragColor=texture2D(a,vt)*vc; }");
    progV = program("precision mediump float; varying vec2 vt; varying vec4 vc; uniform sampler2D a; uniform sampler2D b; uniform sampler2D r;"
        "void main(){ float y=(texture2D(a,vt).r-0.0625)*1.164; float u=texture2D(b,vt).r-0.5; float v=texture2D(r,vt).r-0.5;"
        "gl_FragColor=vec4(y+1.596*v, y-0.391*u-0.813*v, y+2.018*u, 1.0)*vc; }");
    if (!prog || !progV) return 0;
    uScale = pGetUniformLocation(prog, "s"); uScaleV = pGetUniformLocation(progV, "s");
    pUseProgram(progV); pUniform1i(pGetUniformLocation(progV, "a"), 0); pUniform1i(pGetUniformLocation(progV, "b"), 1); pUniform1i(pGetUniformLocation(progV, "r"), 2);
    pUseProgram(prog); pUniform1i(pGetUniformLocation(prog, "a"), 0);
    atlas = mktex(GL_RGBA, ASZ, ASZ, NULL); atlas_reset();
    pBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    for (int i = 0; i < 3; i++) pEnableVertexAttribArray(i);
    pGenFramebuffers(1, &fbo);
    const char *f[2] = { f1, f2 };
    for (int i = 0; i < 2; i++) { size_t n; char *b = mk_read(f[i], &n); if (b && stbtt_InitFont(&font[nfont], (uint8_t *)b, 0)) nfont++; else fprintf(stderr, "[AVISO] falta la letra %s\n", f[i]); }
    if (!nfont) return 0;
    int a, d, g; stbtt_GetFontVMetrics(&font[0], &a, &d, &g); double k = stbtt_ScaleForMappingEmToPixels(&font[0], 1); asc = a * k; desc = -d * k;
    st.m[0] = st.m[3] = 1; newW = cw; newH = ch;
    return 1;
}

// ------------------------------------------------------------- tandas
static void flush(void) {
    if (!nv) return;
    if (curOpaque) pDisable(GL_BLEND); else pEnable(GL_BLEND);
    pDrawArrays(GL_TRIANGLES, 0, nv); nv = 0;
}
static void use(GLuint t, int opaque) {
    if (t != curTex || opaque != curOpaque) { flush(); if (t != curTex) { pBindTexture(GL_TEXTURE_2D, t); curTex = t; } curOpaque = opaque; }
}
static void put(const Vtx *a, const Vtx *b, const Vtx *c) { if (nv + 3 > MAXV) flush(); vb[nv++] = *a; vb[nv++] = *b; vb[nv++] = *c; }

static Vtx lerpv(const Vtx *a, const Vtx *b, float t) {
    Vtx r; r.x = a->x + (b->x - a->x) * t; r.y = a->y + (b->y - a->y) * t; r.u = a->u + (b->u - a->u) * t; r.v = a->v + (b->v - a->v) * t;
    for (int i = 0; i < 4; i++) r.c[i] = a->c[i] + (b->c[i] - a->c[i]) * t;
    return r;
}
// triángulo recortado contra las zonas de clip activas (todas convexas, sentido +)
static void tri(const Vtx *a, const Vtx *b, const Vtx *c) {
    if (!st.nclip) { put(a, b, c); return; }
    Vtx p[96], q[96]; int n = 3; p[0] = *a; p[1] = *b; p[2] = *c;
    for (int k = 0; k < st.nclip; k++) {
        const Poly *P = &polys[st.clip[k]];
        for (int i = 0; i < P->n && n; i++) {
            Pt e0 = P->p[i], e1 = P->p[(i + 1) % P->n]; float ex = e1.x - e0.x, ey = e1.y - e0.y; float d[96]; int out = 0, m = 0;
            for (int j = 0; j < n; j++) { d[j] = ex * (p[j].y - e0.y) - ey * (p[j].x - e0.x); if (d[j] < 0) out = 1; }
            if (!out) continue;
            for (int j = 0; j < n; j++) {
                int j2 = (j + 1) % n;
                if (d[j] >= 0) q[m++] = p[j];
                if ((d[j] >= 0) != (d[j2] >= 0) && m < 95) q[m++] = lerpv(&p[j], &p[j2], d[j] / (d[j] - d[j2]));
                if (m >= 94) break;
            }
            n = m; memcpy(p, q, n * sizeof *p);
        }
        if (n < 3) return;
    }
    for (int i = 1; i + 1 < n; i++) put(&p[0], &p[i], &p[i + 1]);
}
static void quad(const Vtx *v) { tri(&v[0], &v[1], &v[2]); tri(&v[0], &v[2], &v[3]); }

static void xf(double x, double y, float *ox, float *oy) { *ox = st.m[0] * x + st.m[2] * y + st.m[4]; *oy = st.m[1] * x + st.m[3] * y + st.m[5]; }
static void premul(uint32_t rgba, double al, uint8_t *o) {
    double a = (rgba & 255) * (al < 0 ? 0 : al > 1 ? 1 : al) / 255; o[0] = (rgba >> 24) * a + .5; o[1] = (rgba >> 16 & 255) * a + .5; o[2] = (rgba >> 8 & 255) * a + .5; o[3] = a * 255 + .5;
}
static void solid(Vtx *v, float x, float y, uint32_t c, double al) {
    v->x = x; v->y = y; v->u = v->v = 1.5f / ASZ;
    if (!grad.on) { premul(c, al, v->c); return; }
    double dx = grad.x1 - grad.x0, dy = grad.y1 - grad.y0, l = dx * dx + dy * dy, t = l ? ((x - grad.x0) * dx + (y - grad.y0) * dy) / l : 0;
    t = t < 0 ? 0 : t > 1 ? 1 : t; uint8_t a[4], b[4]; premul(grad.c0, al, a); premul(grad.c1, al, b);
    for (int i = 0; i < 4; i++) v->c[i] = a[i] + (b[i] - a[i]) * t;
}

// ------------------------------------------------------------- estado
void gfx_canvas(int w, int h) { if (w > 0 && h > 0 && w <= 2048 && h <= 2048) { newW = w; newH = h; } }
void gfx_save(void) { if (sp < 63) stack[sp] = st; sp++; }
void gfx_restore(void) { if (sp > 0) { sp--; if (sp < 63) st = stack[sp]; } }
void gfx_set_transform(double a, double b, double c, double d, double e, double f) { double m[6] = { a, b, c, d, e, f }; memcpy(st.m, m, sizeof m); }
void gfx_mul(double a, double b, double c, double d, double e, double f) {
    double *m = st.m, r[6] = { m[0] * a + m[2] * b, m[1] * a + m[3] * b, m[0] * c + m[2] * d, m[1] * c + m[3] * d, m[0] * e + m[2] * f + m[4], m[1] * e + m[3] * f + m[5] };
    memcpy(m, r, sizeof r);
}
double gfx_scale_x(void) { return st.m[0]; }
static double scale_avg(void) { return sqrt(fabs(st.m[0] * st.m[3] - st.m[1] * st.m[2])); }

static void bind_prog(GLuint p, GLint u, int w, int h) {
    pUseProgram(p); pUniform2f(u, 2.0f / w, 2.0f / h);
    pVertexAttribPointer(0, 2, GL_FLOAT, 0, sizeof(Vtx), &vb[0].x); pVertexAttribPointer(1, 2, GL_FLOAT, 0, sizeof(Vtx), &vb[0].u); pVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, 1, sizeof(Vtx), vb[0].c);
}
void gfx_frame_begin(void) {
    if (newW != cw || newH != ch || !fbtex) {
        cw = newW; ch = newH; direct = cw == winW && ch == winH;
        if (fbtex) { pDeleteTextures(1, &fbtex); fbtex = 0; }
        fbtex = mktex(GL_RGBA, direct ? 1 : cw, direct ? 1 : ch, NULL);
        if (!direct) {
            pBindFramebuffer(GL_FRAMEBUFFER, fbo); pFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, fbtex, 0);
            if (pCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) { fprintf(stderr, "[AVISO] sin framebuffer, dibujo directo\n"); direct = 1; }
        }
    }
    pActiveTexture(GL_TEXTURE0);
    pBindFramebuffer(GL_FRAMEBUFFER, direct ? 0 : fbo); pViewport(0, 0, direct ? winW : cw, direct ? winH : ch);
    pClearColor(0, 0, 0, 1); pClear(GL_COLOR_BUFFER_BIT);
    bind_prog(prog, uScale, cw, ch); curTex = 0; curOpaque = 0; nv = 0; sp = 0; st.nclip = 0; npoly = 0;
}
static void shot(void) { // solo pruebas: MK_SHOT=carpeta guarda la pantalla cada MK_SHOT_MS
    static double next; static int k; const char *d = getenv("MK_SHOT"); if (!d || mk_now() < next) return;
    next = mk_now() + (getenv("MK_SHOT_MS") ? atof(getenv("MK_SHOT_MS")) : 1000);
    uint8_t *b = malloc(winW * winH * 4); pReadPixels(0, 0, winW, winH, GL_RGBA, GL_UNSIGNED_BYTE, b);
    char p[600]; snprintf(p, sizeof p, "%s/%04d.ppm", d, k++); FILE *f = fopen(p, "wb");
    if (f) { fprintf(f, "P6 %d %d 255\n", winW, winH); for (int y = winH - 1; y >= 0; y--) for (int x = 0; x < winW; x++) fwrite(b + (y * winW + x) * 4, 1, 3, f); fclose(f); }
    free(b);
}
void gfx_frame_end(void) {
    flush();
    if (!direct) {
        pBindFramebuffer(GL_FRAMEBUFFER, 0); pViewport(0, 0, winW, winH); pClear(GL_COLOR_BUFFER_BIT);
        bind_prog(prog, uScale, winW, winH);
        double k = fmin((double)winW / cw, (double)winH / ch); float w = cw * k, h = ch * k, x = (winW - w) / 2, y = (winH - h) / 2;
        Vtx v[4] = { { x, y, 0, 1, { 255, 255, 255, 255 } }, { x + w, y, 1, 1, { 255, 255, 255, 255 } }, { x + w, y + h, 1, 0, { 255, 255, 255, 255 } }, { x, y + h, 0, 0, { 255, 255, 255, 255 } } };
        st.nclip = 0; use(fbtex, 1); quad(v); flush();
    }
    shot();
}

// ------------------------------------------------------------- figuras
void gfx_begin(void) { npath = nsub = 0; }
static void add(double x, double y, int start) {
    float X, Y; xf(x, y, &X, &Y); cur.x = x; cur.y = y;
    if (start || !nsub || sub[nsub - 1].closed) { if (nsub >= 128) return; sub[nsub].s = npath; sub[nsub].n = 0; sub[nsub++].closed = 0; }
    if (npath >= 4096) return;
    int s = sub[nsub - 1].s, n = sub[nsub - 1].n;
    if (n && fabsf(path[s + n - 1].x - X) < .01f && fabsf(path[s + n - 1].y - Y) < .01f) return;
    path[npath].x = X; path[npath++].y = Y; sub[nsub - 1].n++;
}
void gfx_move(double x, double y) { add(x, y, 1); }
void gfx_line(double x, double y) { add(x, y, 0); }
void gfx_close(void) { if (nsub) sub[nsub - 1].closed = 1; }
void gfx_rect(double x, double y, double w, double h) { add(x, y, 1); add(x + w, y, 0); add(x + w, y + h, 0); add(x, y + h, 0); gfx_close(); }
void gfx_arc(double x, double y, double r, double a0, double a1, int ccw) {
    double d = a1 - a0, T = 2 * M_PI; if (r < 0) return;
    if (!ccw) { if (d >= T) d = T; else { d = fmod(d, T); if (d < 0) d += T; } } else { if (d <= -T) d = -T; else { d = fmod(d, T); if (d > 0) d -= T; } }
    double R = r * scale_avg(); int n = R < .5 ? 3 : (int)ceil(fabs(d) / (2 * acos(1 - fmin(.9, .2 / R)))); if (n < 2) n = 2; if (n > 60) n = 60;
    int full = fabs(d) >= T - 1e-6;
    for (int i = 0; i <= n - full; i++) { double a = a0 + d * i / n; add(x + cos(a) * r, y + sin(a) * r, 0); }
    if (full) gfx_close();
}
void gfx_arc_to(double x1, double y1, double x2, double y2, double r) {
    double ax_ = cur.x - x1, ay_ = cur.y - y1, bx = x2 - x1, by = y2 - y1, la = hypot(ax_, ay_), lb = hypot(bx, by);
    if (la < 1e-6 || lb < 1e-6 || r <= 0) { gfx_line(x1, y1); return; }
    ax_ /= la; ay_ /= la; bx /= lb; by /= lb; double cr = ax_ * by - ay_ * bx, dt = ax_ * bx + ay_ * by;
    if (fabs(cr) < 1e-6) { gfx_line(x1, y1); return; }
    double half = acos(fmax(-1, fmin(1, dt))) / 2, t = r / tan(half), hyp = r / sin(half), mx = ax_ + bx, my = ay_ + by, lm = hypot(mx, my);
    double cx_ = x1 + mx / lm * hyp, cy_ = y1 + my / lm * hyp;
    double s = atan2(y1 + ay_ * t - cy_, x1 + ax_ * t - cx_), e = atan2(y1 + by * t - cy_, x1 + bx * t - cx_), d = e - s;
    while (d > M_PI) d -= 2 * M_PI;
    while (d < -M_PI) d += 2 * M_PI;
    int n = (int)ceil(fabs(d) * sqrt(r * scale_avg()) / 1.3); if (n < 2) n = 2; if (n > 16) n = 16;
    for (int i = 0; i <= n; i++) { double a = s + d * i / n; gfx_line(cx_ + cos(a) * r, cy_ + sin(a) * r); }
}
void gfx_grad(double x0, double y0, double x1, double y1, uint32_t c0, uint32_t c1) {
    float a, b, c, d; xf(x0, y0, &a, &b); xf(x1, y1, &c, &d); grad.on = 1; grad.x0 = a; grad.y0 = b; grad.x1 = c; grad.y1 = d; grad.c0 = c0; grad.c1 = c1;
}
static int clean(int k, Pt *o, int max) { // sin el último punto repetido
    int n = sub[k].n; if (n > max) n = max;
    memcpy(o, path + sub[k].s, n * sizeof *o);
    while (n > 1 && fabsf(o[0].x - o[n - 1].x) < .01f && fabsf(o[0].y - o[n - 1].y) < .01f) n--;
    return n;
}
static double area(const Pt *p, int n) { double a = 0; for (int i = 0; i < n; i++) { int j = (i + 1) % n; a += p[i].x * p[j].y - p[j].x * p[i].y; } return a; }
static Pt miter(Pt a, Pt b, Pt c) { // normal (hacia la derecha del avance) en b
    double x1 = b.x - a.x, y1 = b.y - a.y, x2 = c.x - b.x, y2 = c.y - b.y, l1 = hypot(x1, y1), l2 = hypot(x2, y2);
    if (l1 < 1e-6) { x1 = x2; y1 = y2; l1 = l2; } if (l2 < 1e-6) { x2 = x1; y2 = y1; l2 = l1; } if (l1 < 1e-6) { Pt z = { 0, 0 }; return z; }
    double nx = y1 / l1 + y2 / l2, ny = -x1 / l1 - x2 / l2, d = (nx * nx + ny * ny) / 2; if (d < .25) d = .25;
    Pt r = { nx / d, ny / d }; return r;
}
void gfx_fill(uint32_t c, double al) {
    use(atlas, 0); static Pt p[4096];
    for (int k = 0; k < nsub; k++) {
        int n = clean(k, p, 4096); if (n < 3) continue; double s = area(p, n) > 0 ? .5 : -.5;
        Vtx i0, ip, op, i1, o1;
        for (int i = 0; i <= n; i++) {
            int j = i % n; Pt m = miter(p[(j + n - 1) % n], p[j], p[(j + 1) % n]);
            solid(&i1, p[j].x - m.x * s, p[j].y - m.y * s, c, al); solid(&o1, p[j].x + m.x * s, p[j].y + m.y * s, c, 0);
            if (!i) i0 = i1; else { if (i > 1 && i < n) tri(&i0, &ip, &i1); tri(&ip, &op, &o1); tri(&ip, &o1, &i1); }
            ip = i1; op = o1;
        }
    }
    grad.on = 0;
}
void gfx_stroke(uint32_t c, double al, double lw) {
    use(atlas, 0); double hw = lw * scale_avg() / 2; if (hw < .5) { al *= hw * 2; hw = .5; } static Pt p[4096];
    for (int k = 0; k < nsub; k++) {
        int cl = sub[k].closed, n = sub[k].n; if (cl) n = clean(k, p, 4096); else memcpy(p, path + sub[k].s, n * sizeof *p);
        if (n < 2) continue; Vtx a[4], b[4]; double o[4] = { -hw - .5, -hw + .5, hw - .5, hw + .5 };
        for (int i = 0; i < n + (cl ? 1 : 0); i++) {
            int j = i % n; Pt m = miter(cl || j ? p[(j + n - 1) % n] : p[j], p[j], cl || j < n - 1 ? p[(j + 1) % n] : p[j]);
            for (int q = 0; q < 4; q++) solid(&b[q], p[j].x + m.x * o[q], p[j].y + m.y * o[q], c, q == 1 || q == 2 ? al : 0);
            if (i) for (int q = 0; q < 3; q++) { tri(&a[q], &a[q + 1], &b[q + 1]); tri(&a[q], &b[q + 1], &b[q]); }
            memcpy(a, b, sizeof a);
        }
    }
    grad.on = 0;
}
void gfx_clip(void) {
    if (!nsub) return;
    Pt p[72]; int n = clean(0, p, 72); if (n < 3) return;
    double a = area(p, n);
    if (a < 0) for (int i = 0; i < n / 2; i++) { Pt t = p[i]; p[i] = p[n - 1 - i]; p[n - 1 - i] = t; }
    if (n == 4) { // ¿es toda la pantalla? no hace falta recortar
        int full = 1; for (int i = 0; i < 4; i++) if (!((p[i].x <= .5 || p[i].x >= cw - 1) && (p[i].y <= .5 || p[i].y >= ch - 1))) full = 0;
        if (full) return;
    }
    if (npoly >= 64 || st.nclip >= 4) { static int w; if (!w++) fprintf(stderr, "[AVISO] demasiados recortes\n"); return; }
    memcpy(polys[npoly].p, p, n * sizeof *p); polys[npoly].n = n; st.clip[st.nclip++] = npoly++;
}
void gfx_fill_rect(double x, double y, double w, double h, uint32_t c, double al) {
    float X[4], Y[4]; xf(x, y, X, Y); xf(x + w, y, X + 1, Y + 1); xf(x + w, y + h, X + 2, Y + 2); xf(x, y + h, X + 3, Y + 3);
    use(atlas, 0); Vtx v[4]; for (int i = 0; i < 4; i++) solid(&v[i], X[i], Y[i], c, al);
    quad(v); grad.on = 0;
}

// ------------------------------------------------------------- imágenes
int gfx_tex_reserve(void) {
    if (ntex == captex) { captex = captex ? captex * 2 : 512; texs = realloc(texs, captex * sizeof *texs); }
    memset(&texs[ntex], 0, sizeof *texs); return ntex++;
}
int gfx_tex_new(int id, const uint8_t *px, int w, int h, int fw, int fh, int ox, int oy, int opaque) {
    gfx_tex_free(id); GLuint t = mktex(opaque ? GL_RGB : GL_RGBA, w, h, px); Tex n = { t, w, h, fw, fh, ox, oy, opaque, 1 }; texs[id] = n; texBytes += w * h * 4.0; return id;
}
void gfx_tex_free(int id) { if (id >= 0 && id < ntex && texs[id].tex) { flush(); pDeleteTextures(1, &texs[id].tex); texBytes -= texs[id].w * texs[id].h * 4.0; texs[id].tex = 0; curTex = 0; } }
double gfx_tex_mb(void) { return texBytes / 1e6; }

void gfx_image(int id, double sx, double sy, double sw, double sh, double dx, double dy, double dw, double dh, double al, int black) {
    if (id < 0 || id >= ntex || !texs[id].tex || sw <= 0 || sh <= 0) return;
    const Tex *t = &texs[id]; double kx = dw / sw, ky = dh / sh; // sin los márgenes transparentes
    double x0 = fmax(sx, t->ox), y0 = fmax(sy, t->oy), x1 = fmin(sx + sw, t->ox + t->w), y1 = fmin(sy + sh, t->oy + t->h); if (x1 <= x0 || y1 <= y0) return;
    double px[4] = { x0, x1, x1, x0 }, py[4] = { y0, y0, y1, y1 }; Vtx v[4]; int full = al >= 1 && t->opaque;
    uint8_t c[4]; premul(black ? 0x000000ff : 0xffffffffu, al, c);
    for (int i = 0; i < 4; i++) { xf(dx + (px[i] - sx) * kx, dy + (py[i] - sy) * ky, &v[i].x, &v[i].y); v[i].u = (px[i] - t->ox) / t->w; v[i].v = (py[i] - t->oy) / t->h; memcpy(v[i].c, c, 4); }
    use(t->tex, full); quad(v);
}

void gfx_video(int id, double sx, double sy, double sw, double sh, double dx, double dy, double dw, double dh) {
    static GLuint yuv[3]; static int own = -1, yw, yh; VidFrame f;
    if (!vid_lock(id, &f)) return;
    flush();
    if (own != id || yw != f.yw || yh != f.yh) {
        for (int i = 0; i < 3; i++) { if (yuv[i]) pDeleteTextures(1, &yuv[i]); yuv[i] = mktex(GL_LUMINANCE, i ? f.cw : f.yw, i ? f.ch : f.yh, i == 0 ? f.y : i == 1 ? f.cb : f.cr); }
        own = id; yw = f.yw; yh = f.yh;
    } else if (f.fresh) {
        const uint8_t *d[3] = { f.y, f.cb, f.cr };
        for (int i = 0; i < 3; i++) { pBindTexture(GL_TEXTURE_2D, yuv[i]); pTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, i ? f.cw : f.yw, i ? f.ch : f.yh, GL_LUMINANCE, GL_UNSIGNED_BYTE, d[i]); }
    }
    vid_unlock(id);
    for (int i = 2; i >= 0; i--) { pActiveTexture(GL_TEXTURE0 + i); pBindTexture(GL_TEXTURE_2D, yuv[i]); }
    bind_prog(progV, uScaleV, cw, ch); curTex = yuv[0]; curOpaque = 1;
    double px[4] = { sx, sx + sw, sx + sw, sx }, py[4] = { sy, sy, sy + sh, sy + sh }; Vtx v[4];
    for (int i = 0; i < 4; i++) { xf(dx + (px[i] - sx) * dw / sw, dy + (py[i] - sy) * dh / sh, &v[i].x, &v[i].y); v[i].u = px[i] / f.yw; v[i].v = py[i] / f.yh; memset(v[i].c, 255, 4); }
    quad(v); flush(); bind_prog(prog, uScale, cw, ch); curTex = 0;
}

// ------------------------------------------------------------- letras
static uint32_t utf8(const char **s) {
    const uint8_t *p = (const uint8_t *)*s; uint32_t c = *p++; int n = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0; if (n) c &= 0x3f >> n;
    while (n-- && (*p & 0xc0) == 0x80) c = c << 6 | (*p++ & 0x3f);
    *s = (const char *)p; return c;
}
static int gfind(uint32_t cp, int *fi) {
    for (int i = 0; i < nfont; i++) { int g = stbtt_FindGlyphIndex(&font[i], cp); if (g) { *fi = i; return g; } }
    *fi = 0; return 0;
}
static double advance(uint32_t cp, uint32_t next) {
    int fi, f2 = -1, a, l, g = gfind(cp, &fi); double k = stbtt_ScaleForMappingEmToPixels(&font[fi], 1); stbtt_GetGlyphHMetrics(&font[fi], g, &a, &l); double r = a * k;
    if (next) { int g2 = gfind(next, &f2); if (f2 == fi) r += stbtt_GetGlyphKernAdvance(&font[fi], g, g2) * k; }
    return r;
}
// ancho en "em" con memoria: los menús miden los mismos textos en cada cuadro
static double width_em(const char *s) {
    static struct { char *s; double w; } mem[512]; uint32_t h = 2166136261u; for (const char *p = s; *p; p++) h = (h ^ (uint8_t)*p) * 16777619u;
    h &= 511; if (mem[h].s && !strcmp(mem[h].s, s)) return mem[h].w;
    const char *p = s; double w = 0; uint32_t c = *p ? utf8(&p) : 0; while (c) { uint32_t n = *p ? utf8(&p) : 0; w += advance(c, n); c = n; }
    free(mem[h].s); mem[h].s = strdup(s); mem[h].w = w; return w;
}
double gfx_measure(const char *s, double size) { return width_em(s) * size; }

static Glyph *glyph(uint32_t cp, int size, int stroke) { // size y stroke en cuartos de píxel
    uint32_t h = (cp * 2654435761u ^ size * 40503u ^ stroke * 9176u) & 4095;
    for (; ghash[h] >= 0; h = (h + 1) & 4095) { Glyph *g = &gl[ghash[h]]; if (g->cp == cp && g->size == size && g->stroke == stroke) return g; }
    int fi, gi = gfind(cp, &fi); float k = stbtt_ScaleForMappingEmToPixels(&font[fi], size / 4.0f); int x0, y0, x1, y1;
    stbtt_GetGlyphBitmapBox(&font[fi], gi, k, k, &x0, &y0, &x1, &y1);
    double r = stroke / 4.0; int pad = stroke ? (int)ceil(r) + 1 : 0, w = x1 - x0, hh = y1 - y0, W = w + 2 * pad, H = hh + 2 * pad;
    if (w <= 0 || hh <= 0) W = H = 0;
    if (W > ASZ - 8 || H > ASZ - 8) W = H = 0;
    if (ax + W + 1 > ASZ) { ax = 4; ay += arow + 1; arow = 0; }
    if (ay + H + 1 > ASZ || ngl >= 2047) { flush(); atlas_reset(); pBindTexture(GL_TEXTURE_2D, atlas); curTex = atlas; return glyph(cp, size, stroke); }
    Glyph *g = &gl[ngl]; g->cp = cp; g->size = size; g->stroke = stroke; g->x = ax; g->y = ay; g->w = W; g->h = H; g->ox = x0 - pad; g->oy = y0 - pad; ghash[h] = ngl++;
    if (!W) return g;
    uint8_t *b = calloc(w * hh, 1), *o = calloc(W * H, 1), *px = malloc(W * H * 4);
    stbtt_MakeGlyphBitmap(&font[fi], b, w, hh, w, k, k, gi);
    if (!stroke) memcpy(o, b, W * H);
    else for (int dy = -pad; dy <= pad; dy++) for (int dx = -pad; dx <= pad; dx++) { // contorno redondeado
        double q = r + .5 - hypot(dx, dy); if (q <= 0) continue; int m = q >= 1 ? 256 : (int)(q * 256);
        for (int y = 0; y < hh; y++) { uint8_t *d = o + (y + pad + dy) * W + pad + dx, *s = b + y * w; for (int x = 0; x < w; x++) { int v = s[x] * m >> 8; if (v > d[x]) d[x] = v; } }
    }
    for (int i = 0; i < W * H; i++) memset(px + i * 4, o[i], 4);
    flush(); // lo pendiente usa el atlas anterior
    pBindTexture(GL_TEXTURE_2D, atlas); curTex = atlas; pTexSubImage2D(GL_TEXTURE_2D, 0, ax, ay, W, H, GL_RGBA, GL_UNSIGNED_BYTE, px);
    free(b); free(o); free(px); ax += W + 1; if (H > arow) arow = H; return g;
}
void gfx_text(const char *s, double x, double y, double size, int align, int base, double stroke, uint32_t col, double al) {
    double w = width_em(s) * size, k = scale_avg(); if (align == 1) x -= w / 2; else if (align == 2) x -= w;
    if (base == 1) y += (asc - desc) / 2 * size; else if (base == 2) y += asc * size;
    int q = (int)(size * k * 4 + .5), sq = stroke > 0 ? (int)(stroke / 2 * k * 4 + .5) : 0; if (q < 8) return;
    use(atlas, 0); const char *p = s; uint32_t c = *p ? utf8(&p) : 0; uint8_t pc[4]; premul(col, al, pc);
    float bx, by; xf(x, y, &bx, &by); double pen = 0; by = floorf(by + .5f);
    while (c) {
        uint32_t n = *p ? utf8(&p) : 0; Glyph *g = glyph(c, q, sq); use(atlas, 0);
        if (g->w) {
            float X = floorf(bx + pen * k + .5) + g->ox, Y = by + g->oy; Vtx v[4]; float px[4] = { 0, g->w, g->w, 0 }, py[4] = { 0, 0, g->h, g->h };
            for (int i = 0; i < 4; i++) { v[i].x = X + px[i]; v[i].y = Y + py[i]; v[i].u = (g->x + px[i]) / ASZ; v[i].v = (g->y + py[i]) / ASZ; memcpy(v[i].c, pc, 4); }
            quad(v);
        }
        pen += advance(c, n) * size; c = n;
    }
}
