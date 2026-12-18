// stadium360: das pontes do libultraship, só as que o Fast3D usa.
#pragma once
#include <cstdint>
#include "public/bridge/consolevariablebridge.h"
#include "public/bridge/gfxbridge.h"

// Recursos de arquivo OTR: este port não tem nenhum.
inline const char* ResourceGetNameByCrc(uint64_t) { return nullptr; }
inline void* ResourceGetDataByName(const char*) { return nullptr; }
inline void* ResourceGetDataByCrc(uint64_t) { return nullptr; }

// O host é big-endian como os dados do N64 (libultraship utils/binarytools/endianness.h:58).
#ifndef BE16SWAP
#define BE16SWAP(x) (x)
#define BE32SWAP(x) (x)
#endif
