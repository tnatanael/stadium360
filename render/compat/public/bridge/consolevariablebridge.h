// stadium360: sem console de variáveis; toda CVar vale o padrão pedido.
#pragma once
#include <cstdint>
#define CVAR_INTERNAL_RESOLUTION "gInternalResolution"
#define CVAR_MSAA_VALUE "gMSAAValue"
#define CVAR_Z_FIGHTING_MODE "gZFightingMode"
#define CVAR_IMGUI_CONTROLLER_NAV "gControlNav"
#define CVAR_SDL_WINDOWED_FULLSCREEN "gSdlWindowedFullscreen"
#define CVAR_TEXTURE_FILTER "gTextureFilter"
inline int32_t CVarGetInteger(const char*, int32_t def) { return def; }
inline float CVarGetFloat(const char*, float def) { return def; }
inline const char* CVarGetString(const char*, const char* def) { return def; }
inline void CVarSetInteger(const char*, int32_t) {}
inline void CVarSetFloat(const char*, float) {}
