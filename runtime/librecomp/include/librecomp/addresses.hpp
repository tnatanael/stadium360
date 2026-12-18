// N64ModernRuntime — modifications in this file by Matthew Stanley
// (mstan fork). Per GPL-3.0 §5(a), changes are noted below; original
// file copyright remains with the original authors. See COPYING.
//
// Modified 2026 by Matthew Stanley:
//   - Address-region constants for the kseg1 ROM mirror and the
//     framework-level libultra ring.
//
// Copyright (c) 2026 Matthew Stanley
//
// ---------------------------------------------------------------------

#ifndef __RECOMP_ADDRESSES_HPP__
#define __RECOMP_ADDRESSES_HPP__

#include <cstdint>
#include "ultramodern/ultra64.h"
#include "recomp.h"

namespace recomp {
    // 1GB readable region. The first 512MB covers cached RDRAM
    // (kuseg/kseg0). The next 512MB covers kseg1's mirror of
    // physical addresses 0x00000000-0x1FFFFFFF, which includes the
    // MMIO region at 0xA3F00000-0xA4FFFFFF (RI/MI/VI/AI/PI/SI regs)
    // and the cart at 0xA0000000+. Direct hardware-register polls
    // (e.g., libleo's LeoDriveExist polling PI_STATUS at 0xA4600010)
    // map into this region, where the zero-initialized pages give
    // the correct "no DMA in progress / no device present" semantics
    // without faulting.
#ifdef __XSDK__
    // Xbox 360: 512 MB de ENDEREÇOS reservados (RECOMP_MEM_MASK + 1). Só se ocupam as faixas abaixo (zeradas); o resto
    // fica reservado e um acesso lá derruba o título (no PC ele leria zero). Medir o que o jogo toca e enxugar.
    constexpr size_t mem_size = 32ULL * 1024ULL * 1024ULL;          // rdram 8 MB + handles/patch + heap
    constexpr size_t allocation_size = 512ULL * 1024ULL * 1024ULL;
    constexpr size_t kseg1_rom_offset = (0xB0000000u - 0x80000000u) & RECOMP_MEM_MASK;  // 0x10000000
    constexpr size_t kseg1_rom_max = 64ULL * 1024ULL * 1024ULL;
    struct XsdkCommitRange { size_t offset; size_t size; };
    constexpr XsdkCommitRange xsdk_commit_ranges[] = {
        { 0x00000000, mem_size },                    // 0x80000000: rdram, runtime, heap
        { 0x04000000, 32ULL * 1024ULL * 1024ULL },   // 0xA4000000: registradores do RCP, PI/SI e do 64DD (libleo)
        { 0x06000000, 4ULL * 1024ULL * 1024ULL },    // 0xA6000000: ROM do 64DD (LeoDriveExist lê 0xA6001010)
        { 0x08000000, 16ULL * 1024ULL * 1024ULL },   // 0xA8000000: SRAM/flash lidas direto
        { kseg1_rom_offset, kseg1_rom_max },         // 0xB0000000: espelho da ROM
    };
#else
    constexpr size_t mem_size = 1024ULL * 1024ULL * 1024ULL;
    // 4GB (the full address space)
    constexpr size_t allocation_size = 4096ULL * 1024ULL * 1024ULL;
#endif
    // We need a place in rdram to hold the PI handles, so pick an address in extended rdram
    constexpr int32_t cart_handle = 0x80800000;
    constexpr int32_t drive_handle = (int32_t)(cart_handle + sizeof(OSPiHandle));
    constexpr int32_t flash_handle = (int32_t)(drive_handle + sizeof(OSPiHandle));
    constexpr int32_t flash_handle_end = (int32_t)(flash_handle + sizeof(OSPiHandle));
    constexpr int32_t patch_rdram_start = 0x80801000;
    static_assert(patch_rdram_start >= flash_handle_end);
    constexpr int32_t mod_rdram_start = 0x81000000;

    // Flashram occupies the same physical address as sram, but that issue is avoided because libultra exposes
    // a high-level interface for flashram. Because that high-level interface is reimplemented, low level accesses
    // that involve physical addresses don't need to be handled for flashram.
    constexpr uint32_t sram_base = 0x08000000;
    constexpr uint32_t rom_base = 0x10000000;
    constexpr uint32_t drive_base = 0x06000000;

    void register_heap_exports();
    void init_heap(uint8_t* rdram, uint32_t address);
    void* alloc(uint8_t* rdram, size_t size);
    void free(uint8_t* rdram, void* mem);
}

extern "C" void recomp_alloc(uint8_t* rdram, recomp_context* ctx);
extern "C" void recomp_free(uint8_t* rdram, recomp_context* ctx);

#endif
