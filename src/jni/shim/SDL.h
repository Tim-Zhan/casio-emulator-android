/*
 * Minimal SDL2 / SDL2_image compatibility layer.
 *
 * The CasioEmuNeo core only touches a handful of SDL entry points: create a
 * window + renderer, blit sprites from a texture with per-blit colour and
 * alpha modulation, and present. Reproducing exactly those semantics on a
 * plain software canvas lets the emulator sources compile unmodified for
 * Android (no SDL, no OpenGL in the core), which is what this header is for.
 *
 * Only the symbols actually referenced by the core are declared. Anything the
 * GUI needs (events pump, imgui, game controller) is deliberately absent.
 */
#ifndef CASIO_SHIM_SDL_H
#define CASIO_SHIM_SDL_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef uint8_t  Uint8;
typedef uint16_t Uint16;
typedef uint32_t Uint32;
typedef uint64_t Uint64;
typedef int32_t  Sint32;

#define SDL_zero(x) memset(&(x), 0, sizeof(x))

/* ---- rectangles ---------------------------------------------------------- */
typedef struct SDL_Rect { int x, y, w, h; } SDL_Rect;
typedef struct SDL_Point { int x, y; } SDL_Point;

typedef struct SDL_Color {
    Uint8 r, g, b, a;
} SDL_Color;

/* ---- window / renderer --------------------------------------------------- */
typedef struct SDL_Window SDL_Window;

#define SDL_WINDOWPOS_UNDEFINED 0x1FFF0000u
#define SDL_WINDOWPOS_CENTERED  0x2FFF0000u

enum {
    SDL_WINDOW_FULLSCREEN         = 0x00000001,
    SDL_WINDOW_SHOWN              = 0x00000004,
    SDL_WINDOW_RESIZABLE          = 0x00000020,
    SDL_WINDOW_ALLOW_HIGHDPI      = 0x00002000
};

typedef struct SDL_Renderer SDL_Renderer;
typedef struct SDL_Texture  SDL_Texture;
typedef struct SDL_Surface  SDL_Surface;

enum {
    SDL_PIXELFORMAT_UNKNOWN = 0,
    SDL_PIXELFORMAT_ARGB8888 = 0x16362004,
    SDL_PIXELFORMAT_ABGR8888 = 0x16762004,
    SDL_PIXELFORMAT_RGBA8888 = 0x16462004
};

enum {
    SDL_TEXTUREACCESS_STATIC = 0,
    SDL_TEXTUREACCESS_STREAMING = 1,
    SDL_TEXTUREACCESS_TARGET = 2
};

typedef enum {
    SDL_BLENDMODE_NONE = 0x00000000,
    SDL_BLENDMODE_BLEND = 0x00000001,
    SDL_BLENDMODE_ADD = 0x00000002,
    SDL_BLENDMODE_MOD = 0x00000004
} SDL_BlendMode;

/* ---- events (just the fields the core reads) ----------------------------- */
enum {
    SDL_FIRSTEVENT = 0,
    SDL_QUIT = 0x100,
    SDL_KEYDOWN = 0x300,
    SDL_KEYUP,
    SDL_MOUSEMOTION = 0x400,
    SDL_MOUSEBUTTONDOWN,
    SDL_MOUSEBUTTONUP,
    SDL_MOUSEWHEEL,
    SDL_USEREVENT = 0x8000
};

#define SDL_PRESSED  1
#define SDL_RELEASED 0

enum { SDL_BUTTON_LEFT = 1, SDL_BUTTON_MIDDLE = 2, SDL_BUTTON_RIGHT = 3 };
#define SDL_BUTTON(X) (1 << ((X)-1))

typedef Sint32 SDL_Keycode;
#define SDLK_UNKNOWN 0

typedef struct SDL_Keysym {
    Sint32      scancode;
    SDL_Keycode sym;
    Uint16      mod;
    Uint32      unused;
} SDL_Keysym;

typedef struct SDL_KeyboardEvent {
    Uint32      type;
    Uint32      timestamp;
    Uint32      windowID;
    Uint8       state;
    Uint8       repeat;
    SDL_Keysym  keysym;
} SDL_KeyboardEvent;

typedef struct SDL_MouseButtonEvent {
    Uint32  type;
    Uint32  timestamp;
    Uint32  windowID;
    Uint32  which;
    Uint8   button;
    Uint8   state;
    Uint8   clicks;
    Sint32  x, y;
} SDL_MouseButtonEvent;

typedef struct SDL_MouseMotionEvent {
    Uint32  type;
    Uint32  timestamp;
    Uint32  windowID;
    Uint32  which;
    Uint32  state;
    Sint32  x, y;
    Sint32  xrel, yrel;
} SDL_MouseMotionEvent;

typedef struct SDL_MouseWheelEvent {
    Uint32  type;
    Uint32  timestamp;
    Uint32  windowID;
    Uint32  which;
    Sint32  x, y;
    float   preciseX, preciseY;
} SDL_MouseWheelEvent;

typedef struct SDL_UserEvent {
    Uint32  type;
    Uint32  timestamp;
    Uint32  windowID;
    Sint32  code;
    void   *data1;
    void   *data2;
} SDL_UserEvent;

/* A plain struct rather than a union: the core sets `type` and then fills the
 * matching member, which works identically and keeps the shim readable. */
typedef struct SDL_Event {
    Uint32               type;
    Uint32               timestamp;
    Uint32               windowID;
    SDL_KeyboardEvent    key;
    SDL_MouseButtonEvent button;
    SDL_MouseMotionEvent motion;
    SDL_MouseWheelEvent  wheel;
    SDL_UserEvent        user;
} SDL_Event;

/* ---- hints --------------------------------------------------------------- */
#define SDL_HINT_RENDER_SCALE_QUALITY "SDL_RENDER_SCALE_QUALITY"
#define SDL_HINT_RENDER_DRIVER        "SDL_RENDER_DRIVER"

/* ---- API ----------------------------------------------------------------- */
SDL_Window   *SDL_CreateWindow(const char *title, int x, int y, int w, int h, Uint32 flags);
void          SDL_DestroyWindow(SDL_Window *window);
SDL_Renderer *SDL_CreateRenderer(SDL_Window *window, int index, Uint32 flags);
void          SDL_DestroyRenderer(SDL_Renderer *renderer);
void          SDL_SetHint(const char *name, const char *value);
const char   *SDL_GetError(void);

int           SDL_GetWindowSize(SDL_Window *window, int *w, int *h);
Uint32        SDL_GetWindowID(SDL_Window *window);

SDL_Texture  *SDL_CreateTexture(SDL_Renderer *renderer, Uint32 format, int access,
                                int w, int h);
SDL_Texture  *SDL_CreateTextureFromSurface(SDL_Renderer *renderer, SDL_Surface *surface);
void          SDL_FreeSurface(SDL_Surface *surface);
void          SDL_DestroyTexture(SDL_Texture *texture);
int           SDL_QueryTexture(SDL_Texture *texture, Uint32 *format, int *access,
                               int *w, int *h);
int           SDL_UpdateTexture(SDL_Texture *texture, const SDL_Rect *rect,
                                const void *pixels, int pitch);

int           SDL_SetRenderTarget(SDL_Renderer *renderer, SDL_Texture *texture);
int           SDL_SetRenderDrawColor(SDL_Renderer *renderer, Uint8 r, Uint8 g, Uint8 b, Uint8 a);
int           SDL_SetRenderDrawBlendMode(SDL_Renderer *renderer, SDL_BlendMode mode);
int           SDL_RenderClear(SDL_Renderer *renderer);
int           SDL_RenderFillRect(SDL_Renderer *renderer, const SDL_Rect *rect);
int           SDL_RenderCopy(SDL_Renderer *renderer, SDL_Texture *texture,
                             const SDL_Rect *srcrect, const SDL_Rect *dstrect);
int           SDL_RenderPresent(SDL_Renderer *renderer);
int           SDL_RenderSetClipRect(SDL_Renderer *renderer, const SDL_Rect *rect);

int           SDL_SetTextureColorMod(SDL_Texture *texture, Uint8 r, Uint8 g, Uint8 b);
int           SDL_SetTextureAlphaMod(SDL_Texture *texture, Uint8 alpha);
int           SDL_SetTextureBlendMode(SDL_Texture *texture, SDL_BlendMode blendMode);

int           SDL_PushEvent(SDL_Event *event);
int           SDL_PollEvent(SDL_Event *event);

Uint32        SDL_GetTicks(void);
void          SDL_Delay(Uint32 ms);
void          SDL_Log(const char *fmt, ...);

SDL_Keycode   SDL_GetKeyFromName(const char *name);
const char   *SDL_GetKeyName(SDL_Keycode key);

#ifdef __cplusplus
} /* extern "C" */
#endif

/* ---- shim-only helpers (used by the host program, not by the core) ------- */
#ifdef __cplusplus
extern "C" {
#endif

/* Returns 1 (and clears the flag) when the core asked for a repaint. */
int            SDL_ShimConsumeFrameRequest(void);
/* Copies the last presented frame out (ARGB8888, row-major). Returns 0 when no
 * frame has been presented since the previous call. */
int            SDL_ShimTakeFrame(Uint32 *out, int *out_w, int *out_h);
/* Current presentation size, valid as soon as the renderer exists. */
void           SDL_ShimSurfaceSize(int *w, int *h);
/* Copies a decoded surface out as tightly packed RGBA8888 (for upload to GL). */
void           shim_surface_to_rgba(SDL_Surface *surface, unsigned char *out);
void           shim_surface_size(SDL_Surface *surface, int *w, int *h);

#ifdef __cplusplus
}
#endif

#endif /* CASIO_SHIM_SDL_H */
