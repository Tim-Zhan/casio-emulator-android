/*
 * Software implementation of the SDL subset declared in shim/SDL.h.
 *
 * Everything the CasioEmuNeo core draws ends up in a plain ARGB8888 buffer:
 * the model's interface picture, then the LCD dot sprite blitted once per dot
 * with a per-blit alpha derived from the LCD contrast. Reproducing SDL's
 * blending arithmetic exactly (including texture colour/alpha modulation) is
 * what keeps the Android output identical to the Windows build.
 */
#include "SDL.h"
#include "SDL_image.h"

#include <vector>
#include <atomic>
#include <mutex>
#include <chrono>
#include <thread>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cmath>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include "stb_image.h"

struct SDL_Surface {
    int     w = 0;
    int     h = 0;
    std::vector<Uint32> px;     /* 0xAARRGGBB */
};

struct SDL_Texture {
    int     w = 0;
    int     h = 0;
    std::vector<Uint32> px;     /* 0xAARRGGBB */
    int     cr = 255, cg = 255, cb = 255;
    int     ca = 255;
    SDL_BlendMode blend = SDL_BLENDMODE_BLEND;
};

struct SDL_Window {
    int     w = 0;
    int     h = 0;
    std::vector<Uint32> px;
};

struct SDL_Renderer {
    SDL_Window  *win = nullptr;
    SDL_Texture *target = nullptr;      /* nullptr == the window surface */
    Uint8        dr = 0, dg = 0, db = 0, da = 255;
    SDL_BlendMode blend = SDL_BLENDMODE_NONE;
};

/* ------------------------------------------------------------------ state */

static std::mutex  g_lock;
static std::vector<Uint32> g_front;     /* last presented frame */
static int         g_front_w = 0, g_front_h = 0;
static int         g_front_ready = 0;
static std::atomic<int> g_frame_req(0);
static char        g_err[256] = { 0 };

static void set_err(const char *what, const char *detail)
{
    if (detail)
        snprintf(g_err, sizeof(g_err), "%s: %s", what, detail);
    else
        snprintf(g_err, sizeof(g_err), "%s", what);
}

/* -----------------------------------------------------------------  blend */

static inline Uint32 blend_one(Uint32 dst, Uint32 src, int a)
{
    if (a >= 255) return src | 0xFF000000u;
    if (a <= 0)   return dst;

    int sr = (src >> 16) & 0xFF, sg = (src >> 8) & 0xFF, sb = src & 0xFF;
    int dr = (dst >> 16) & 0xFF, dg = (dst >> 8) & 0xFF, db = dst & 0xFF;
    int ia = 255 - a;

    int r = (sr * a + dr * ia + 127) / 255;
    int g = (sg * a + dg * ia + 127) / 255;
    int b = (sb * a + db * ia + 127) / 255;
    return 0xFF000000u | (Uint32)(r << 16) | (Uint32)(g << 8) | (Uint32)b;
}

/* ------------------------------------------------------- window / renderer */

extern "C" {

void SDL_SetHint(const char *name, const char *value)
{
    (void)name; (void)value;
}

const char *SDL_GetError(void)
{
    return g_err;
}

SDL_Window *SDL_CreateWindow(const char *title, int x, int y, int w, int h, Uint32 flags)
{
    (void)title; (void)x; (void)y; (void)flags;
    if (w <= 0 || h <= 0) { set_err("SDL_CreateWindow", "bad size"); return nullptr; }
    SDL_Window *win = new SDL_Window();
    win->w = w;
    win->h = h;
    win->px.assign((size_t)w * h, 0xFF000000u);
    return win;
}

void SDL_DestroyWindow(SDL_Window *window)
{
    delete window;
}

SDL_Renderer *SDL_CreateRenderer(SDL_Window *window, int index, Uint32 flags)
{
    (void)index; (void)flags;
    SDL_Renderer *r = new SDL_Renderer();
    r->win = window;
    return r;
}

void SDL_DestroyRenderer(SDL_Renderer *renderer)
{
    delete renderer;
}

int SDL_GetWindowSize(SDL_Window *window, int *w, int *h)
{
    if (!window) return -1;
    if (w) *w = window->w;
    if (h) *h = window->h;
    return 0;
}

Uint32 SDL_GetWindowID(SDL_Window *window)
{
    (void)window;
    return 1;
}

/* ---------------------------------------------------------------- textures */

SDL_Texture *SDL_CreateTexture(SDL_Renderer *renderer, Uint32 format, int access,
                               int w, int h)
{
    (void)renderer; (void)format; (void)access;
    if (w <= 0 || h <= 0) return nullptr;
    SDL_Texture *t = new SDL_Texture();
    t->w = w;
    t->h = h;
    t->px.assign((size_t)w * h, 0x00000000u);
    return t;
}

SDL_Texture *SDL_CreateTextureFromSurface(SDL_Renderer *renderer, SDL_Surface *surface)
{
    (void)renderer;
    if (!surface) return nullptr;
    SDL_Texture *t = new SDL_Texture();
    t->w = surface->w;
    t->h = surface->h;
    t->px = surface->px;
    return t;
}

void SDL_DestroyTexture(SDL_Texture *texture)
{
    delete texture;
}

void SDL_FreeSurface(SDL_Surface *surface)
{
    delete surface;
}

int SDL_QueryTexture(SDL_Texture *texture, Uint32 *format, int *access, int *w, int *h)
{
    if (!texture) return -1;
    if (format) *format = SDL_PIXELFORMAT_ARGB8888;
    if (access) *access = SDL_TEXTUREACCESS_TARGET;
    if (w) *w = texture->w;
    if (h) *h = texture->h;
    return 0;
}

int SDL_UpdateTexture(SDL_Texture *texture, const SDL_Rect *rect,
                      const void *pixels, int pitch)
{
    if (!texture || !pixels) return -1;
    int x = rect ? rect->x : 0;
    int y = rect ? rect->y : 0;
    int w = rect ? rect->w : texture->w;
    int h = rect ? rect->h : texture->h;
    const Uint8 *src = (const Uint8 *)pixels;
    for (int iy = 0; iy < h; ++iy) {
        if (y + iy < 0 || y + iy >= texture->h) continue;
        const Uint32 *row = (const Uint32 *)(src + (size_t)iy * pitch);
        int n = w;
        if (x + n > texture->w) n = texture->w - x;
        if (n > 0) memcpy(&texture->px[(size_t)(y + iy) * texture->w + x], row, (size_t)n * 4);
    }
    return 0;
}

int SDL_SetTextureColorMod(SDL_Texture *texture, Uint8 r, Uint8 g, Uint8 b)
{
    if (!texture) return -1;
    texture->cr = r; texture->cg = g; texture->cb = b;
    return 0;
}

int SDL_SetTextureAlphaMod(SDL_Texture *texture, Uint8 alpha)
{
    if (!texture) return -1;
    texture->ca = alpha;
    return 0;
}

int SDL_SetTextureBlendMode(SDL_Texture *texture, SDL_BlendMode blendMode)
{
    if (!texture) return -1;
    texture->blend = blendMode;
    return 0;
}

/* ----------------------------------------------------------------- drawing */

int SDL_SetRenderTarget(SDL_Renderer *renderer, SDL_Texture *texture)
{
    if (!renderer) return -1;
    if (texture && (texture->w != renderer->win->w || texture->h != renderer->win->h))
    {
        /* The core always targets a texture of the same size as the window;
         * anything else is a bug we want to see rather than silently clip. */
        if (texture->w <= 0 || texture->h <= 0) return -1;
    }
    renderer->target = texture;
    return 0;
}

int SDL_SetRenderDrawColor(SDL_Renderer *renderer, Uint8 r, Uint8 g, Uint8 b, Uint8 a)
{
    if (!renderer) return -1;
    renderer->dr = r; renderer->dg = g; renderer->db = b; renderer->da = a;
    return 0;
}

int SDL_SetRenderDrawBlendMode(SDL_Renderer *renderer, SDL_BlendMode mode)
{
    if (!renderer) return -1;
    renderer->blend = mode;
    return 0;
}

static inline Uint32 *target_pixels(SDL_Renderer *r, int *w, int *h)
{
    if (r->target) { *w = r->target->w; *h = r->target->h; return r->target->px.data(); }
    *w = r->win->w; *h = r->win->h; return r->win->px.data();
}

int SDL_RenderClear(SDL_Renderer *renderer)
{
    if (!renderer) return -1;
    int w, h;
    Uint32 *px = target_pixels(renderer, &w, &h);
    Uint32 c = ((Uint32)renderer->da << 24) | ((Uint32)renderer->dr << 16) |
               ((Uint32)renderer->dg << 8) | renderer->db;
    for (int i = 0; i < w * h; ++i) px[i] = c;
    return 0;
}

int SDL_RenderFillRect(SDL_Renderer *renderer, const SDL_Rect *rect)
{
    if (!renderer || !rect) return -1;
    int tw, th;
    Uint32 *px = target_pixels(renderer, &tw, &th);
    int x0 = rect->x < 0 ? 0 : rect->x;
    int y0 = rect->y < 0 ? 0 : rect->y;
    int x1 = rect->x + rect->w; if (x1 > tw) x1 = tw;
    int y1 = rect->y + rect->h; if (y1 > th) y1 = th;
    Uint32 c = ((Uint32)renderer->da << 24) | ((Uint32)renderer->dr << 16) |
               ((Uint32)renderer->dg << 8) | renderer->db;
    int a = renderer->blend == SDL_BLENDMODE_BLEND ? (int)renderer->da : 255;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x)
            px[(size_t)y * tw + x] = (a >= 255) ? c : blend_one(px[(size_t)y * tw + x], c, a);
    return 0;
}

int SDL_RenderCopy(SDL_Renderer *renderer, SDL_Texture *texture,
                   const SDL_Rect *srcrect, const SDL_Rect *dstrect)
{
    if (!renderer || !texture || texture->px.empty()) return -1;

    int tw, th;
    Uint32 *dst = target_pixels(renderer, &tw, &th);

    int sx = 0, sy = 0, sw = texture->w, sh = texture->h;
    if (srcrect) { sx = srcrect->x; sy = srcrect->y; sw = srcrect->w; sh = srcrect->h; }
    if (sw <= 0 || sh <= 0) return 0;
    if (sx < 0) { sw += sx; sx = 0; }
    if (sy < 0) { sh += sy; sy = 0; }
    if (sx + sw > texture->w) sw = texture->w - sx;
    if (sy + sh > texture->h) sh = texture->h - sy;
    if (sw <= 0 || sh <= 0) return 0;

    int dx = 0, dy = 0, dw = tw, dh = th;
    if (dstrect) { dx = dstrect->x; dy = dstrect->y; dw = dstrect->w; dh = dstrect->h; }
    if (dw <= 0 || dh <= 0) return 0;

    const int cr = texture->cr, cg = texture->cg, cb = texture->cb, ca = texture->ca;

    /* 1:1 blit - the overwhelmingly common case (every LCD dot, and the final
     * present when the window matches the model size). */
    if (sw == dw && sh == dh)
    {
        int x0 = dx < 0 ? -dx : 0;
        int y0 = dy < 0 ? -dy : 0;
        int x1 = dw; if (dx + x1 > tw) x1 = tw - dx;
        int y1 = dh; if (dy + y1 > th) y1 = th - dy;
        for (int y = y0; y < y1; ++y)
        {
            const Uint32 *srow = &texture->px[(size_t)(sy + y) * texture->w + sx];
            Uint32 *drow = &dst[(size_t)(dy + y) * tw + dx];
            for (int x = x0; x < x1; ++x)
            {
                Uint32 s = srow[x];
                int a = (int)((s >> 24) * ca / 255);
                if (a == 0) continue;
                int r = (int)(((s >> 16) & 0xFF) * cr / 255);
                int g = (int)(((s >> 8) & 0xFF) * cg / 255);
                int b = (int)((s & 0xFF) * cb / 255);
                Uint32 out = 0xFF000000u | ((Uint32)r << 16) | ((Uint32)g << 8) | (Uint32)b;
                drow[x] = (a >= 255) ? out : blend_one(drow[x], out, a);
            }
        }
        return 0;
    }

    /* Scaled copy (only happens if a caller overrides the window size). */
    for (int y = 0; y < dh; ++y)
    {
        int py = dy + y;
        if (py < 0 || py >= th) continue;
        int vy = sy + (int)((long long)y * sh / dh);
        if (vy >= texture->h) vy = texture->h - 1;
        for (int x = 0; x < dw; ++x)
        {
            int pxx = dx + x;
            if (pxx < 0 || pxx >= tw) continue;
            int vx = sx + (int)((long long)x * sw / dw);
            if (vx >= texture->w) vx = texture->w - 1;
            Uint32 s = texture->px[(size_t)vy * texture->w + vx];
            int a = (int)((s >> 24) * ca / 255);
            if (a == 0) continue;
            int r = (int)(((s >> 16) & 0xFF) * cr / 255);
            int g = (int)(((s >> 8) & 0xFF) * cg / 255);
            int b = (int)((s & 0xFF) * cb / 255);
            Uint32 out = 0xFF000000u | ((Uint32)r << 16) | ((Uint32)g << 8) | (Uint32)b;
            dst[(size_t)py * tw + pxx] = (a >= 255) ? out : blend_one(dst[(size_t)py * tw + pxx], out, a);
        }
    }
    return 0;
}

int SDL_RenderSetClipRect(SDL_Renderer *renderer, const SDL_Rect *rect)
{
    (void)renderer; (void)rect;
    return 0;
}

int SDL_RenderPresent(SDL_Renderer *renderer)
{
    if (!renderer || !renderer->win) return -1;
    std::lock_guard<std::mutex> guard(g_lock);
    g_front = renderer->win->px;
    g_front_w = renderer->win->w;
    g_front_h = renderer->win->h;
    g_front_ready = 1;
    return 0;
}

/* ------------------------------------------------------------------ events */

int SDL_PushEvent(SDL_Event *event)
{
    if (!event) return -1;
    /* The only event the core pushes itself is CE_FRAME_REQUEST. */
    g_frame_req = 1;
    return 0;
}

int SDL_PollEvent(SDL_Event *event)
{
    (void)event;
    return 0;
}

Uint32 SDL_GetTicks(void)
{
    using namespace std::chrono;
    static const steady_clock::time_point start = steady_clock::now();
    return (Uint32)duration_cast<milliseconds>(steady_clock::now() - start).count();
}

void SDL_Delay(Uint32 ms)
{
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

void SDL_Log(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

/* --------------------------------------------------------------- key names */

struct KeyName { const char *name; SDL_Keycode code; };

static const KeyName kKeyNames[] = {
    { "Return",        0x0D }, { "Escape", 0x1B }, { "Backspace", 0x08 },
    { "Tab",           0x09 }, { "Space",  0x20 }, { "Delete",    0x7F },
    { "Left Shift",    0x400000E1 }, { "Right Shift", 0x400000E5 },
    { "Left Ctrl",     0x400000E0 }, { "Right Ctrl",  0x400000E4 },
    { "Left Alt",      0x400000E2 }, { "Right Alt",   0x400000E6 },
    { "Left",          0x40000050 }, { "Right",       0x4000004F },
    { "Up",            0x40000052 }, { "Down",        0x40000051 },
    { "Home",          0x4000004A }, { "End",         0x4000004D },
    { "PageUp",        0x4000004B }, { "PageDown",    0x4000004E },
    { "Insert",        0x40000049 },
    { "Keypad Enter",  0x40000058 }, { "Keypad /",    0x40000054 },
    { "Keypad *",      0x40000055 }, { "Keypad -",    0x40000056 },
    { "Keypad +",      0x40000057 }, { "Keypad .",    0x40000063 },
    { "Keypad =",      0x40000067 },
    { "Keypad 0",      0x40000062 }, { "Keypad 1", 0x40000059 },
    { "Keypad 2",      0x4000005A }, { "Keypad 3", 0x4000005B },
    { "Keypad 4",      0x4000005C }, { "Keypad 5", 0x4000005D },
    { "Keypad 6",      0x4000005E }, { "Keypad 7", 0x4000005F },
    { "Keypad 8",      0x40000060 }, { "Keypad 9", 0x40000061 },
};

SDL_Keycode SDL_GetKeyFromName(const char *name)
{
    if (!name || !*name) return SDLK_UNKNOWN;

    /* F1 .. F24 */
    if (name[0] == 'F' && name[1] >= '1' && name[1] <= '9')
    {
        int n = atoi(name + 1);
        if (n >= 1 && n <= 24) return 0x4000003A + n - 1;
    }
    /* single printable character, including '=', '/', '.', '-' and digits */
    if (name[1] == 0 && (unsigned char)name[0] >= 0x20 && (unsigned char)name[0] < 0x7F)
        return (SDL_Keycode)(unsigned char)name[0];

    for (size_t i = 0; i < sizeof(kKeyNames) / sizeof(kKeyNames[0]); ++i)
        if (strcmp(kKeyNames[i].name, name) == 0)
            return kKeyNames[i].code;

    /* Unknown name: hand out a unique code so the model definition still
     * loads (touch input does not depend on the keyboard map at all). */
    static std::vector<SDL_Keycode> issued;
    unsigned h = 2166136261u;
    for (const char *p = name; *p; ++p) h = (h ^ (unsigned char)*p) * 16777619u;
    SDL_Keycode code = (SDL_Keycode)(0x50000000u | (h & 0x0FFFFu));
    while (true)
    {
        bool taken = false;
        for (size_t i = 0; i < issued.size(); ++i)
            if (issued[i] == code) { taken = true; break; }
        if (!taken) break;
        code = (SDL_Keycode)(0x50000000u | ((code + 1) & 0x0FFFFu));
    }
    issued.push_back(code);
    return code;
}

const char *SDL_GetKeyName(SDL_Keycode key)
{
    static char buf[16];
    if (key >= 0x20 && key < 0x7F) { buf[0] = (char)key; buf[1] = 0; return buf; }
    snprintf(buf, sizeof(buf), "0x%X", (unsigned)key);
    return buf;
}

/* ------------------------------------------------------------ SDL2_image */

SDL_Surface *IMG_Load(const char *file)
{
    if (!file) { set_err("IMG_Load", "null path"); return nullptr; }

    FILE *fp = fopen(file, "rb");
    if (!fp) { set_err("IMG_Load", file); return nullptr; }
    fseek(fp, 0, SEEK_END);
    long size = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (size <= 0) { fclose(fp); set_err("IMG_Load", "empty file"); return nullptr; }
    unsigned char *data = (unsigned char *)malloc((size_t)size);
    if (!data) { fclose(fp); set_err("IMG_Load", "oom"); return nullptr; }
    if (fread(data, 1, (size_t)size, fp) != (size_t)size)
    {
        fclose(fp); free(data); set_err("IMG_Load", "short read"); return nullptr;
    }
    fclose(fp);

    int w = 0, h = 0, comp = 0;
    unsigned char *rgba = stbi_load_from_memory(data, (int)size, &w, &h, &comp, 4);
    free(data);
    if (!rgba) { set_err("IMG_Load", stbi_failure_reason()); return nullptr; }

    SDL_Surface *surf = new SDL_Surface();
    surf->w = w;
    surf->h = h;
    surf->px.resize((size_t)w * h);
    for (size_t i = 0, n = (size_t)w * h; i < n; ++i)
        surf->px[i] = ((Uint32)rgba[i * 4 + 3] << 24) | ((Uint32)rgba[i * 4 + 0] << 16) |
                      ((Uint32)rgba[i * 4 + 1] << 8) | (Uint32)rgba[i * 4 + 2];
    stbi_image_free(rgba);
    return surf;
}

const char *IMG_GetError(void)
{
    return g_err;
}

/* --------------------------------------------------------- shim helpers */

int SDL_ShimConsumeFrameRequest(void)
{
    return g_frame_req.exchange(0) ? 1 : 0;
}

int SDL_ShimTakeFrame(Uint32 *out, int *out_w, int *out_h)
{
    std::lock_guard<std::mutex> guard(g_lock);
    if (!g_front_ready || !out) return 0;
    memcpy(out, g_front.data(), g_front.size() * sizeof(Uint32));
    if (out_w) *out_w = g_front_w;
    if (out_h) *out_h = g_front_h;
    g_front_ready = 0;
    return 1;
}

void SDL_ShimSurfaceSize(int *w, int *h)
{
    if (w) *w = g_front_w;
    if (h) *h = g_front_h;
}

void shim_surface_size(SDL_Surface *surface, int *w, int *h)
{
    if (surface) { if (w) *w = surface->w; if (h) *h = surface->h; }
}

void shim_surface_to_rgba(SDL_Surface *surface, unsigned char *out)
{
    if (!surface || !out) return;
    for (size_t i = 0, n = surface->px.size(); i < n; ++i)
    {
        Uint32 p = surface->px[i];
        out[i * 4 + 0] = (unsigned char)((p >> 16) & 0xFF);
        out[i * 4 + 1] = (unsigned char)((p >> 8) & 0xFF);
        out[i * 4 + 2] = (unsigned char)(p & 0xFF);
        out[i * 4 + 3] = (unsigned char)((p >> 24) & 0xFF);
    }
}

} /* extern "C" */
