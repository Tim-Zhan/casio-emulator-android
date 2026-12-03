#ifndef CASIO_SHIM_SDL_IMAGE_H
#define CASIO_SHIM_SDL_IMAGE_H

#include "SDL.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Only PNG is needed by the model definitions, and stb_image covers it. */
SDL_Surface *IMG_Load(const char *file);
const char  *IMG_GetError(void);

#ifdef __cplusplus
}
#endif

#endif /* CASIO_SHIM_SDL_IMAGE_H */
