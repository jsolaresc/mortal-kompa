#ifndef MK_H
#define MK_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include <SDL.h>
#include "quickjs.h"
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
extern SDL_Window *g_win;
double mk_now(void);
int mk_resolve(const char *rel, char *out, size_t n);
char *mk_read(const char *path, size_t *len);
void js_call(const char *fn, int n, const double *a);
void js_call_str(const char *fn, const char *s, int b);
// gfx.c
int gfx_init(const char *font, const char *font2);
const char *gfx_renderer(void);
void gfx_canvas(int w, int h);
void gfx_frame_begin(void); void gfx_frame_end(void);
void gfx_save(void); void gfx_restore(void);
void gfx_set_transform(double, double, double, double, double, double);
void gfx_mul(double, double, double, double, double, double);
double gfx_scale_x(void);
void gfx_begin(void); void gfx_move(double, double); void gfx_line(double, double);
void gfx_arc(double, double, double, double, double, int); void gfx_arc_to(double, double, double, double, double);
void gfx_close(void); void gfx_rect(double, double, double, double);
void gfx_grad(double, double, double, double, uint32_t, uint32_t);
void gfx_fill(uint32_t, double); void gfx_stroke(uint32_t, double, double); void gfx_clip(void);
void gfx_fill_rect(double, double, double, double, uint32_t, double);
void gfx_image(int, double, double, double, double, double, double, double, double, double, int);
void gfx_video(int, double, double, double, double, double, double, double, double);
void gfx_text(const char *, double, double, double, int, int, double, uint32_t, double);
double gfx_measure(const char *, double);
int gfx_tex_new(int slot, const uint8_t *px, int w, int h, int fw, int fh, int ox, int oy, int opaque);
int gfx_tex_reserve(void); void gfx_tex_free(int); double gfx_tex_mb(void);
// media.c
enum { JOB_IMG, JOB_SND };
void media_init(void); int media_load(int kind, const char *rel, int slot); void media_poll(void);
void snd_init(void); void snd_quit(void);
int snd_play(int buf, double gain, int loop); void snd_stop(int voice); void snd_pause_all(int p);
int mus_open(const char *rel); void mus_set(int playing, double vol, int loop);
int vid_open(const char *rel, double rate, int loop); void vid_play(int, int); void vid_close(int); void vid_close_all(void);
double vid_get(int, int);
typedef struct { const uint8_t *y, *cb, *cr; int w, h, yw, yh, cw, ch, fresh; } VidFrame;
int vid_lock(int id, VidFrame *f); void vid_unlock(int id);
// input.c
void input_init(const char *db); void input_event(const SDL_Event *e); int input_update(void);
#endif
