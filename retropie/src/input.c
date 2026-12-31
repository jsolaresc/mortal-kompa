// input.c — teclado y joysticks. Orden de los botones = Gamepad API
// "standard" (0 abajo, 1 derecha, 2 izquierda, 3 arriba, 5 R1, 8 Select,
// 9 Start, 12-15 cruceta), igual que en la app de Google TV.
// Un joystick que SDL no conoce usa lo que se configuró en EmulationStation.
#include "mk.h"
#define MAXP 8
typedef struct { SDL_JoystickID id; SDL_GameController *gc; SDL_Joystick *js; int used; struct { char type; int id, val; } es[17]; int last, lx, ly; } Pad;
static Pad pads[MAXP]; static double comboT;

static int attr(const char *tag, const char *end, const char *name, char *out, size_t n) {
    char k[32]; snprintf(k, sizeof k, " %s=\"", name); const char *p = strstr(tag, k); if (!p || p > end) return 0;
    p += strlen(k); size_t i = 0; while (p < end && *p != '"' && i + 1 < n) out[i++] = *p++; out[i] = 0; return 1;
}
static int es_map(Pad *p, const char *guid) {
    const char *h = getenv("HOME"); char path[1024]; char *x = NULL; size_t n; int found = 0;
    if (getenv("MK_ES_INPUT")) x = mk_read(getenv("MK_ES_INPUT"), &n);
    if (!x) { snprintf(path, sizeof path, "%s/.emulationstation/es_input.cfg", h ? h : ""); x = mk_read(path, &n); }
    if (!x) x = mk_read("/opt/retropie/configs/all/emulationstation/es_input.cfg", &n);
    if (!x) return 0;
    static const struct { const char *n; int b; } M[] = { {"b", 0}, {"a", 1}, {"y", 2}, {"x", 3}, {"leftshoulder", 4}, {"rightshoulder", 5}, {"lefttrigger", 6}, {"righttrigger", 7}, {"select", 8}, {"start", 9}, {"up", 12}, {"down", 13}, {"left", 14}, {"right", 15} };
    for (char *c = x; (c = strstr(c, "<inputConfig")); ) {
        char *te = strchr(c, '>'), *e = strstr(c, "</inputConfig>"), g[80]; if (!te || !e) break;
        if (attr(c, te, "deviceGUID", g, sizeof g) && !strcmp(g, guid)) {
            memset(p->es, 0, sizeof p->es);
            for (char *i = c; (i = strstr(i, "<input ")) && i < e; i++) {
                char *ie = strchr(i, '>'), nm[32], ty[16], id[16], va[16]; if (!ie) break;
                if (!attr(i, ie, "name", nm, 32) || !attr(i, ie, "type", ty, 16) || !attr(i, ie, "id", id, 16) || !attr(i, ie, "value", va, 16)) continue;
                for (size_t k = 0; k < sizeof M / sizeof *M; k++) if (!strcmp(M[k].n, nm)) { p->es[M[k].b].type = ty[0]; p->es[M[k].b].id = atoi(id); p->es[M[k].b].val = atoi(va); found = 1; }
            }
        }
        c = e;
    }
    free(x); return found;
}
static void open_pad(int idx) {
    // el número de joystick se saca abriéndolo: SDL_JoystickGetDeviceInstanceID no existe en la SDL 2.0.5 de RetroPie 4.3
    SDL_Joystick *j = SDL_JoystickOpen(idx); if (!j) return;
    SDL_JoystickID iid = SDL_JoystickInstanceID(j); int s = -1, ya = 0;
    for (int i = 0; i < MAXP; i++) { if (pads[i].used && pads[i].id == iid) ya = 1; if (!pads[i].used && s < 0) s = i; }
    if (ya || s < 0) { SDL_JoystickClose(j); return; }
    Pad p; memset(&p, 0, sizeof p); p.used = 1; p.last = -1; char g[40]; SDL_JoystickGetGUIDString(SDL_JoystickGetDeviceGUID(idx), g, sizeof g); const char *how = "SDL";
    if (SDL_IsGameController(idx)) p.gc = SDL_GameControllerOpen(idx);
    if (p.gc) SDL_JoystickClose(j);     // lo sigue teniendo abierto el GameController
    else {
        p.js = j; how = "EmulationStation";
        if (!es_map(&p, g)) { // último recurso: orden más común de los controles USB genéricos
            int d[10] = { 2, 1, 3, 0, 4, 5, 6, 7, 8, 9 }; for (int i = 0; i < 10; i++) { p.es[i].type = 'b'; p.es[i].id = d[i]; p.es[i].val = 1; }
            int hv[4] = { 1, 4, 8, 2 }; if (SDL_JoystickNumHats(p.js) > 0) for (int i = 0; i < 4; i++) { p.es[12 + i].type = 'h'; p.es[12 + i].val = hv[i]; }
            how = "genérico";
        }
    }
    p.id = iid; pads[s] = p;
    const char *nm = SDL_JoystickNameForIndex(idx); fprintf(stderr, "Joystick %d: %s (%s, %s)\n", s + 1, nm ? nm : "?", g, how);
}
void input_init(const char *db) { SDL_GameControllerAddMappingsFromFile(db); SDL_JoystickEventState(SDL_ENABLE); for (int i = 0; i < SDL_NumJoysticks(); i++) open_pad(i); }

static const char *code_for(SDL_Scancode s, char *b) {
    if (s >= SDL_SCANCODE_A && s <= SDL_SCANCODE_Z) { sprintf(b, "Key%c", 'A' + s - SDL_SCANCODE_A); return b; }
    if (s >= SDL_SCANCODE_1 && s <= SDL_SCANCODE_9) { sprintf(b, "Digit%d", 1 + s - SDL_SCANCODE_1); return b; }
    if (s >= SDL_SCANCODE_KP_1 && s <= SDL_SCANCODE_KP_9) { sprintf(b, "Numpad%d", 1 + s - SDL_SCANCODE_KP_1); return b; }
    if (s >= SDL_SCANCODE_F1 && s <= SDL_SCANCODE_F12) { sprintf(b, "F%d", 1 + s - SDL_SCANCODE_F1); return b; }
    static const struct { SDL_Scancode s; const char *n; } T[] = { {SDL_SCANCODE_0, "Digit0"}, {SDL_SCANCODE_KP_0, "Numpad0"}, {SDL_SCANCODE_RETURN, "Enter"}, {SDL_SCANCODE_ESCAPE, "Escape"}, {SDL_SCANCODE_BACKSPACE, "Backspace"}, {SDL_SCANCODE_TAB, "Tab"}, {SDL_SCANCODE_SPACE, "Space"},
        {SDL_SCANCODE_UP, "ArrowUp"}, {SDL_SCANCODE_DOWN, "ArrowDown"}, {SDL_SCANCODE_LEFT, "ArrowLeft"}, {SDL_SCANCODE_RIGHT, "ArrowRight"}, {SDL_SCANCODE_KP_ENTER, "NumpadEnter"}, {SDL_SCANCODE_LSHIFT, "ShiftLeft"}, {SDL_SCANCODE_RSHIFT, "ShiftRight"},
        {SDL_SCANCODE_LCTRL, "ControlLeft"}, {SDL_SCANCODE_RCTRL, "ControlRight"}, {SDL_SCANCODE_LALT, "AltLeft"}, {SDL_SCANCODE_RALT, "AltRight"}, {SDL_SCANCODE_COMMA, "Comma"}, {SDL_SCANCODE_PERIOD, "Period"}, {SDL_SCANCODE_SLASH, "Slash"}, {SDL_SCANCODE_SEMICOLON, "Semicolon"},
        {SDL_SCANCODE_APOSTROPHE, "Quote"}, {SDL_SCANCODE_LEFTBRACKET, "BracketLeft"}, {SDL_SCANCODE_RIGHTBRACKET, "BracketRight"}, {SDL_SCANCODE_MINUS, "Minus"}, {SDL_SCANCODE_EQUALS, "Equal"}, {SDL_SCANCODE_KP_PLUS, "NumpadAdd"}, {SDL_SCANCODE_KP_MINUS, "NumpadSubtract"}, {SDL_SCANCODE_KP_MULTIPLY, "NumpadMultiply"}, {SDL_SCANCODE_KP_DIVIDE, "NumpadDivide"}, {SDL_SCANCODE_KP_PERIOD, "NumpadDecimal"} };
    for (size_t i = 0; i < sizeof T / sizeof *T; i++) if (T[i].s == s) return T[i].n;
    return NULL;
}
void input_event(const SDL_Event *e) {
    char b[24]; const char *k;
    if ((e->type == SDL_KEYDOWN || e->type == SDL_KEYUP) && !e->key.repeat && (k = code_for(e->key.keysym.scancode, b))) js_call_str("__mkKey", k, e->type == SDL_KEYDOWN);
    else if (e->type == SDL_JOYDEVICEADDED) open_pad(e->jdevice.which);
    else if (e->type == SDL_JOYDEVICEREMOVED) for (int i = 0; i < MAXP; i++) if (pads[i].used && pads[i].id == e->jdevice.which) {
        if (pads[i].gc) SDL_GameControllerClose(pads[i].gc); else SDL_JoystickClose(pads[i].js);
        memset(&pads[i], 0, sizeof *pads); double a[4] = { i, -1, 0, 0 }; js_call("__mkPad", 4, a);
    }
}
static int es_down(Pad *p, int b) {
    int id = p->es[b].id, v = p->es[b].val;
    switch (p->es[b].type) { case 'b': return SDL_JoystickGetButton(p->js, id); case 'h': return (SDL_JoystickGetHat(p->js, id) & v) != 0; case 'a': { int a = SDL_JoystickGetAxis(p->js, id); return v < 0 ? a < -16000 : a > 16000; } }
    return 0;
}
int input_update(void) { // devuelve 1 con Select + Start (salir a EmulationStation)
    int combo = 0;
    for (int i = 0; i < MAXP; i++) if (pads[i].used) {
        Pad *p = &pads[i]; int bits = 0, x = 0, y = 0;
        if (p->gc) {
            static const SDL_GameControllerButton B[17] = { SDL_CONTROLLER_BUTTON_A, SDL_CONTROLLER_BUTTON_B, SDL_CONTROLLER_BUTTON_X, SDL_CONTROLLER_BUTTON_Y, SDL_CONTROLLER_BUTTON_LEFTSHOULDER, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, SDL_CONTROLLER_BUTTON_INVALID, SDL_CONTROLLER_BUTTON_INVALID, SDL_CONTROLLER_BUTTON_BACK, SDL_CONTROLLER_BUTTON_START, SDL_CONTROLLER_BUTTON_LEFTSTICK, SDL_CONTROLLER_BUTTON_RIGHTSTICK, SDL_CONTROLLER_BUTTON_DPAD_UP, SDL_CONTROLLER_BUTTON_DPAD_DOWN, SDL_CONTROLLER_BUTTON_DPAD_LEFT, SDL_CONTROLLER_BUTTON_DPAD_RIGHT, SDL_CONTROLLER_BUTTON_GUIDE };
            for (int b = 0; b < 17; b++) if (B[b] != SDL_CONTROLLER_BUTTON_INVALID && SDL_GameControllerGetButton(p->gc, B[b])) bits |= 1 << b;
            if (SDL_GameControllerGetAxis(p->gc, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 16000) bits |= 1 << 6;
            if (SDL_GameControllerGetAxis(p->gc, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 16000) bits |= 1 << 7;
            x = SDL_GameControllerGetAxis(p->gc, SDL_CONTROLLER_AXIS_LEFTX); y = SDL_GameControllerGetAxis(p->gc, SDL_CONTROLLER_AXIS_LEFTY);
        } else {
            for (int b = 0; b < 17; b++) if (es_down(p, b)) bits |= 1 << b;
            if (SDL_JoystickNumAxes(p->js) > 1) { x = SDL_JoystickGetAxis(p->js, 0); y = SDL_JoystickGetAxis(p->js, 1); }
        }
        if ((bits & 0x300) == 0x300) combo = 1;
        x = x / 1024; y = y / 1024; // con menos pasos no se llama a JS por el temblor del stick
        if (bits != p->last || x != p->lx || y != p->ly) { p->last = bits; p->lx = x; p->ly = y; double a[4] = { i, bits, x / 31.0, y / 31.0 }; js_call("__mkPad", 4, a); }
    }
    if (!combo) comboT = 0; else if (!comboT) comboT = mk_now(); else if (mk_now() - comboT > 300) return 1;
    return 0;
}
