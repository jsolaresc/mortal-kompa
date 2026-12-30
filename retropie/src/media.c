// media.c — carga de imágenes/sonidos en hilos, mezclador y video MPEG-1
#include "mk.h"
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#include "stb_image.h"
#define DR_MP3_IMPLEMENTATION
#define DR_MP3_NO_STDIO
#include "dr_mp3.h"
#define DR_WAV_IMPLEMENTATION
#define DR_WAV_NO_STDIO
#include "dr_wav.h"
#define PL_MPEG_IMPLEMENTATION
#include "pl_mpeg.h"

typedef struct { int16_t *s; int frames, ch, rate; } Snd;
typedef struct Job { struct Job *next; int kind, id; char rel[512]; uint8_t *px; int w, h, fw, fh, ox, oy, opaque; Snd snd; } Job;
static Job *todo, **todoTail = &todo, *done, **doneTail = &done;
static SDL_mutex *jm; static SDL_cond *jc;
static Snd *snds; static int nsnd, capsnd;

static void crop(Job *j, uint8_t *p, int w, int h, int comp) {
    j->fw = w; j->fh = h; j->ox = j->oy = 0;
    if (comp == 3) { j->px = p; j->w = w; j->h = h; j->opaque = 1; return; }
    int x0 = w, y0 = h, x1 = -1, y1 = -1;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) if (p[(y * w + x) * 4 + 3] > 2) { if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y; }
    if (x1 < 0) { x0 = y0 = x1 = y1 = 0; }
    if (x0) x0--; if (y0) y0--; if (x1 < w - 1) x1++; if (y1 < h - 1) y1++; // borde transparente para el suavizado
    j->ox = x0; j->oy = y0; j->w = x1 - x0 + 1; j->h = y1 - y0 + 1; j->opaque = 0;
    uint8_t *o = malloc(j->w * j->h * 4), *d = o;
    for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++, d += 4) { const uint8_t *s = p + (y * w + x) * 4; int a = s[3]; d[0] = (s[0] * a + 127) / 255; d[1] = (s[1] * a + 127) / 255; d[2] = (s[2] * a + 127) / 255; d[3] = a; }
    stbi_image_free(p); j->px = o;
}
static int worker(void *u) {
    (void)u;
    for (;;) {
        SDL_LockMutex(jm); while (!todo) SDL_CondWait(jc, jm);
        Job *j = todo; todo = j->next; if (!todo) todoTail = &todo; SDL_UnlockMutex(jm); j->next = NULL;
        char path[2048]; size_t n = 0; char *b = mk_resolve(j->rel, path, sizeof path) ? mk_read(path, &n) : NULL;
        if (b && j->kind == JOB_IMG) {
            int w, h, c; if (stbi_info_from_memory((uint8_t *)b, n, &w, &h, &c)) { int want = c == 3 || c == 1 ? 3 : 4; uint8_t *p = stbi_load_from_memory((uint8_t *)b, n, &w, &h, &c, want); if (p) crop(j, p, w, h, want); }
        } else if (b) {
            if (!memcmp(b, "RIFF", 4)) { unsigned c, r; drwav_uint64 f; j->snd.s = drwav_open_memory_and_read_pcm_frames_s16(b, n, &c, &r, &f, NULL); j->snd.frames = f; j->snd.ch = c; j->snd.rate = r; }
            else { drmp3_config c = { 0 }; drmp3_uint64 f = 0; j->snd.s = drmp3_open_memory_and_read_pcm_frames_s16(b, n, &c, &f, NULL); j->snd.frames = f; j->snd.ch = c.channels; j->snd.rate = c.sampleRate; }
        }
        free(b);
        SDL_LockMutex(jm); *doneTail = j; doneTail = &j->next; SDL_UnlockMutex(jm);
    }
    return 0;
}
void media_init(void) {
    jm = SDL_CreateMutex(); jc = SDL_CreateCond(); int n = SDL_GetCPUCount() - 1; if (n < 1) n = 1; if (n > 3) n = 3;
    for (int i = 0; i < n; i++) SDL_DetachThread(SDL_CreateThread(worker, "carga", NULL));
}
int media_load(int kind, const char *rel, int slot) {
    Job *j = calloc(1, sizeof *j); j->kind = kind; snprintf(j->rel, sizeof j->rel, "%s", rel);
    if (kind == JOB_IMG) j->id = slot >= 0 ? slot : gfx_tex_reserve();
    else { SDL_LockAudio(); if (nsnd == capsnd) { capsnd = capsnd ? capsnd * 2 : 256; snds = realloc(snds, capsnd * sizeof *snds); } memset(&snds[nsnd], 0, sizeof *snds); j->id = nsnd++; SDL_UnlockAudio(); }
    int id = j->id; SDL_LockMutex(jm); *todoTail = j; todoTail = &j->next; SDL_CondSignal(jc); SDL_UnlockMutex(jm); return id;
}
static int voice_done[64], nvd, mus_ended;
void media_poll(void) {
    double t0 = mk_now();
    do {    // sube imágenes listas sin frenar el juego más de unos ms por cuadro
        SDL_LockMutex(jm); Job *j = done; if (j) { done = j->next; if (!done) doneTail = &done; } SDL_UnlockMutex(jm);
        if (!j) break;
        double a[5] = { j->kind, j->id, 0, 0, 0 };
        if (j->kind == JOB_IMG) { if (j->px) { gfx_tex_new(j->id, j->px, j->w, j->h, j->fw, j->fh, j->ox, j->oy, j->opaque); free(j->px); a[2] = 1; a[3] = j->fw; a[4] = j->fh; } }
        else if (j->snd.s && j->snd.rate && j->snd.ch) { SDL_LockAudio(); snds[j->id] = j->snd; SDL_UnlockAudio(); a[2] = 1; a[3] = (double)j->snd.frames / j->snd.rate; }
        free(j); js_call("__mkLoaded", 5, a);
    } while (mk_now() - t0 < 12);
    int v[64], n, me; SDL_LockAudio(); n = nvd; memcpy(v, voice_done, sizeof v); nvd = 0; me = mus_ended; mus_ended = 0; SDL_UnlockAudio();
    for (int i = 0; i < n; i++) { double a = v[i]; js_call("__mkVoiceEnd", 1, &a); }
    if (me) js_call("__mkMusicEnd", 0, NULL);
}

// ------------------------------------------------------------- mezclador
#define NV 32
static struct { int id, buf, loop, on; double pos; float gain; } voice[NV]; static int vseq = 1, sfxPaused;
static drmp3 mus; static char *musData; static int musOpen, musOn, musLoop; static float musVol, musCur; static float mL[2], mR[2]; static double mfrac = 1; static float mbuf[1152 * 2]; static int mpos, mlen;
static SDL_AudioDeviceID dev; static int orate;
static int mus_next(void) {
    if (mpos >= mlen) { mlen = drmp3_read_pcm_frames_f32(&mus, mus.channels ? 1152 / 1 : 0, mbuf); mpos = 0;
        if (!mlen && musLoop && drmp3_seek_to_pcm_frame(&mus, 0)) mlen = drmp3_read_pcm_frames_f32(&mus, 1152, mbuf);
        if (mlen <= 0) { mlen = 0; return 0; } }
    mL[0] = mL[1]; mR[0] = mR[1]; int c = mus.channels; mL[1] = mbuf[mpos * c]; mR[1] = mbuf[mpos * c + (c > 1)]; mpos++; return 1;
}
static void SDLCALL mix(void *u, Uint8 *out, int len) {
    (void)u; int n = len / 4; int16_t *o = (int16_t *)out; static float b[8192 * 2]; if (n > 8192) n = 8192; memset(b, 0, n * 8); memset(out, 0, len);
    if (musOpen && musOn) {
        double step = (double)mus.sampleRate / orate;
        for (int i = 0; i < n; i++) {
            while (mfrac >= 1) { if (!mus_next()) { musOn = 0; mus_ended = 1; goto fin; } mfrac -= 1; }
            musCur += (musVol - musCur) * .002f; b[i * 2] += (mL[0] + (mL[1] - mL[0]) * mfrac) * musCur; b[i * 2 + 1] += (mR[0] + (mR[1] - mR[0]) * mfrac) * musCur; mfrac += step;
        }
        fin:;
    }
    if (!sfxPaused) for (int k = 0; k < NV; k++) if (voice[k].on) {
        Snd *s = &snds[voice[k].buf]; double step = (double)s->rate / orate, p = voice[k].pos; float g = voice[k].gain / 32768; int c = s->ch, r = c > 1;
        for (int i = 0; i < n; i++) {
            int a = (int)p; if (a >= s->frames) { if (voice[k].loop && s->frames) { p -= s->frames; a = (int)p; } else { voice[k].on = 0; if (nvd < 64) voice_done[nvd++] = voice[k].id; break; } }
            int d = a + 1 < s->frames ? a + 1 : voice[k].loop ? 0 : a; float f = p - a;
            b[i * 2] += (s->s[a * c] + (s->s[d * c] - s->s[a * c]) * f) * g; b[i * 2 + 1] += (s->s[a * c + r] + (s->s[d * c + r] - s->s[a * c + r]) * f) * g; p += step;
        }
        voice[k].pos = p;
    }
    for (int i = 0; i < n * 2; i++) { float x = b[i]; float ab = fabsf(x); if (ab > .8f) x = copysignf(.8f + .2f * tanhf((ab - .8f) / .2f), x); o[i] = x * 32767; } // sin saturar
}
void snd_init(void) {
    if (SDL_InitSubSystem(SDL_INIT_AUDIO)) { fprintf(stderr, "[AVISO] sin sonido: %s\n", SDL_GetError()); return; }
    SDL_AudioSpec w = { 0 }, g; w.freq = 48000; w.format = AUDIO_S16SYS; w.channels = 2; w.samples = 1024; w.callback = mix;
    // dispositivo "1" de SDL (el que bloquea SDL_LockAudio)
    if (SDL_OpenAudio(&w, NULL)) { fprintf(stderr, "[AVISO] sin sonido: %s\n", SDL_GetError()); return; }
    g = w; orate = g.freq; dev = 1; SDL_PauseAudio(0);
    fprintf(stderr, "Sonido: %s, %d Hz\n", SDL_GetCurrentAudioDriver(), orate);
}
void snd_quit(void) { if (dev) SDL_CloseAudio(); dev = 0; }
int snd_play(int buf, double gain, int loop) {
    if (!dev || buf < 0 || buf >= nsnd || !snds[buf].s) return 0;
    SDL_LockAudio(); int k = 0; while (k < NV && voice[k].on) k++;
    int id = 0; if (k < NV) { id = vseq++; voice[k].id = id; voice[k].buf = buf; voice[k].loop = loop; voice[k].pos = 0; voice[k].gain = gain; voice[k].on = 1; }
    SDL_UnlockAudio(); return id;
}
void snd_stop(int id) { if (!dev) return; SDL_LockAudio(); for (int k = 0; k < NV; k++) if (voice[k].on && voice[k].id == id) voice[k].on = 0; SDL_UnlockAudio(); }
void snd_pause_all(int p) { sfxPaused = p; }
int mus_open(const char *rel) {
    char path[2048]; size_t n; char *b = rel[0] && mk_resolve(rel, path, sizeof path) ? mk_read(path, &n) : NULL;
    SDL_LockAudio(); if (musOpen) { drmp3_uninit(&mus); free(musData); musOpen = 0; } musOn = 0; mpos = mlen = 0; mfrac = 1; musCur = 0; memset(mL, 0, sizeof mL); memset(mR, 0, sizeof mR); mus_ended = 0;
    if (b) { if (drmp3_init_memory(&mus, b, n, NULL)) { musData = b; musOpen = 1; } else free(b); }
    int r = musOpen && dev; SDL_UnlockAudio(); return r;
}
void mus_set(int on, double vol, int loop) { SDL_LockAudio(); musOn = on && musOpen; musVol = vol; musLoop = loop; SDL_UnlockAudio(); }

// ------------------------------------------------------------- video
typedef struct { int id, w, h, yw, yh, cw, ch, loop, on, stop, ended, fresh, shown, have; double rate, fps, clock, last; plm_t *p; uint8_t *buf[2]; int front; SDL_mutex *m; SDL_Thread *t; } Vid;
static Vid *vids[8]; static int vidseq = 1;
static Vid *vget(int id) { for (int i = 0; i < 8; i++) if (vids[i] && vids[i]->id == id) return vids[i]; return NULL; }
static int vthread(void *u) {
    Vid *v = u; double ft = 1 / (v->fps * v->rate), due = 0;
    for (;;) {
        plm_frame_t *f = plm_decode_video(v->p);
        if (!f && v->loop) { plm_rewind(v->p); f = plm_decode_video(v->p); }
        if (!f) { SDL_LockMutex(v->m); v->ended = 1; SDL_UnlockMutex(v->m); break; }
        uint8_t *b = v->buf[!v->front]; memcpy(b, f->y.data, v->yw * v->yh); memcpy(b + v->yw * v->yh, f->cb.data, v->cw * v->ch); memcpy(b + v->yw * v->yh + v->cw * v->ch, f->cr.data, v->cw * v->ch);
        for (;;) { // espera el momento de mostrarlo (el primero, enseguida)
            SDL_LockMutex(v->m); double now = mk_now(); if (v->on && v->last) v->clock += (now - v->last) / 1000; v->last = now;
            if (v->clock > due + .5) v->clock = due;                 // si se atrasa mucho no corre atrás
            int stop = v->stop, go = !v->have || v->clock >= due; if (go) { v->front = !v->front; v->have = v->fresh = 1; v->shown++; } SDL_UnlockMutex(v->m);
            if (stop) return 0; if (go) break; SDL_Delay(2);
        }
        due += ft;
    }
    return 0;
}
int vid_open(const char *rel, double rate, int loop) {
    char path[2048]; int k = 0; while (k < 8 && vids[k]) k++; if (k == 8 || !mk_resolve(rel, path, sizeof path)) return 0;
    plm_t *p = plm_create_with_filename(path); if (!p) return 0;
    plm_set_audio_enabled(p, 0); if (!plm_get_width(p)) { plm_destroy(p); return 0; }
    Vid *v = calloc(1, sizeof *v); v->p = p; v->w = plm_get_width(p); v->h = plm_get_height(p); v->yw = (v->w + 15) & ~15; v->yh = (v->h + 15) & ~15; v->cw = v->yw / 2; v->ch = v->yh / 2;
    v->rate = rate > 0 ? rate : 1; v->fps = plm_get_framerate(p); v->loop = loop; v->m = SDL_CreateMutex(); for (int i = 0; i < 2; i++) v->buf[i] = malloc(v->yw * v->yh * 3 / 2);
    v->id = vidseq++; vids[k] = v; v->t = SDL_CreateThread(vthread, "video", v); return v->id;
}
void vid_play(int id, int on) { Vid *v = vget(id); if (v) { SDL_LockMutex(v->m); v->on = on; SDL_UnlockMutex(v->m); } }
void vid_close(int id) {
    for (int i = 0; i < 8; i++) if (vids[i] && vids[i]->id == id) { Vid *v = vids[i]; SDL_LockMutex(v->m); v->stop = 1; SDL_UnlockMutex(v->m); SDL_WaitThread(v->t, NULL); plm_destroy(v->p); free(v->buf[0]); free(v->buf[1]); SDL_DestroyMutex(v->m); free(v); vids[i] = NULL; }
}
void vid_close_all(void) { for (int i = 0; i < 8; i++) if (vids[i]) vid_close(vids[i]->id); }
double vid_get(int id, int what) { Vid *v = vget(id); if (!v) return 0; SDL_LockMutex(v->m); double r = what == 0 ? v->w : what == 1 ? v->h : what == 2 ? v->clock : what == 3 ? v->ended : v->have; SDL_UnlockMutex(v->m); return r; }
int vid_lock(int id, VidFrame *f) {
    Vid *v = vget(id); if (!v) return 0; SDL_LockMutex(v->m); if (!v->have) { SDL_UnlockMutex(v->m); return 0; }
    uint8_t *b = v->buf[v->front]; f->y = b; f->cb = b + v->yw * v->yh; f->cr = f->cb + v->cw * v->ch; f->w = v->w; f->h = v->h; f->yw = v->yw; f->yh = v->yh; f->cw = v->cw; f->ch = v->ch; f->fresh = v->fresh; v->fresh = 0; return 1;
}
void vid_unlock(int id) { Vid *v = vget(id); if (v) SDL_UnlockMutex(v->m); }
