// Xbox 360 (stadium360): o recompilador ao vivo (libtcc/sljit) não existe no 360. Estes tipos só existem para o
// overlays.cpp compilar; o caminho de JIT devolve falha e a runtime cai no interpretador MIPS (mips_interp.cpp).
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

namespace N64Recomp {
    constexpr uint16_t SectionAbsolute = (uint16_t)-2;
    struct Context {};
    struct TccRecompOutput {};
    inline bool discover_function_bounds(const uint8_t*, size_t, uint32_t, uint32_t, size_t&, std::string& err) {
        err = "sem JIT no Xbox 360";
        return false;
    }
}
