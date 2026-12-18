# stadium360: Pokémon Stadium (N64, US v1.0) nativo no Xbox 360, pelo xsdk.
#
#   cmake -S . -B build -GNinja -DCMAKE_TOOLCHAIN_FILE=$XS/xsdk/cmake/xsdk.cmake -DCMAKE_BUILD_TYPE=Release
#   cmake --build build
#
# Precisa de: gerado/ (ferramentas/desduplicar.py), o port de PC em ../PokemonStadiumRecomp (rotinas RSP) e os
# repositórios da xenosworks em XENOSWORKS (xsdk, SDL-xenon já compilado em build-xsdk, glslang-xenon).
cmake_minimum_required(VERSION 3.25)
project(stadium360 C CXX)

set(XENOSWORKS "${CMAKE_SOURCE_DIR}/../xenosworks" CACHE PATH "pasta com xsdk, SDL-xenon e glslang-xenon")

# O Xenia pula a instrução rldic em silêncio; o launcher a troca por sldi + clrldi, que dão o mesmo resultado no
# console (ferramentas/sem_rldic.py). Vale para tudo que este projeto compila, glslang incluído.
set(CMAKE_C_COMPILER_LAUNCHER python3 -I "${CMAKE_SOURCE_DIR}/ferramentas/sem_rldic.py")
set(CMAKE_CXX_COMPILER_LAUNCHER python3 -I "${CMAKE_SOURCE_DIR}/ferramentas/sem_rldic.py")
set(PSR "${CMAKE_SOURCE_DIR}/../PokemonStadiumRecomp" CACHE PATH "clone do mstan/PokemonStadiumRecomp (rotinas RSP e cabeçalhos)")
set(RT "${CMAKE_SOURCE_DIR}/runtime")
set(RENDER "${CMAKE_SOURCE_DIR}/render")

# ---- glslang (o gfx_xsdk compila no console os shaders que o Fast3D gera), como o libultraship-xenon faz ----------
set(ENABLE_OPT OFF CACHE BOOL "" FORCE)
set(ENABLE_HLSL OFF CACHE BOOL "" FORCE)
set(ENABLE_GLSLANG_BINARIES OFF CACHE BOOL "" FORCE)
set(GLSLANG_TESTS OFF CACHE BOOL "" FORCE)
set(BUILD_EXTERNAL OFF CACHE BOOL "" FORCE)
set(GLSLANG_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
add_subdirectory("${XENOSWORKS}/glslang-xenon" glslang EXCLUDE_FROM_ALL)

# ---- Código do jogo convertido (C), uma biblioteca à parte para as flags próprias --------------------------------
if(NOT EXISTS "${CMAKE_SOURCE_DIR}/gerado/lookup.cpp")
    message(FATAL_ERROR "Falta gerado/, o código do jogo convertido a partir da SUA ROM: gere com o N64Recomp "
                        "(recompilacao/game360.toml) e ferramentas/desduplicar.py, como o README explica.")
endif()
file(GLOB GERADO_C CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/gerado/funcs_*.c")
add_library(jogo_gerado STATIC ${GERADO_C} "${CMAKE_SOURCE_DIR}/gerado/lookup.cpp")
target_include_directories(jogo_gerado PRIVATE "${CMAKE_SOURCE_DIR}/include" "${PSR}/include" "${CMAKE_SOURCE_DIR}/gerado")
# O gerador chama funções da runtime sem protótipo (implícitas); as rotinas são void, o que o ABI aceita.
# -fno-strict-aliasing é OBRIGATÓRIO: o código gerado grava uma palavra com MEM_W e relê a metade com MEM_H na mesma
# memória; com strict aliasing o GCC antecipa a leitura e pega o valor velho (16/12: o fundo da tela de título saía
# com x = y = 0 em todos os blocos).
# -fno-tree-pre: com -fno-strict-aliasing, o PRE do GCC 15 explode no funcs_16.c (mais de 1 h, contra 38 s sem ele).
target_compile_options(jogo_gerado PRIVATE $<$<COMPILE_LANGUAGE:C>:-std=gnu17 -w -Wno-implicit-function-declaration> -O2
    -fno-strict-aliasing -fno-tree-pre)

# ---- Executável -----------------------------------------------------------------------------------------------------
file(GLOB ULTRAMODERN_SRC CONFIGURE_DEPENDS "${RT}/ultramodern/src/*.cpp")
file(GLOB LIBRECOMP_SRC CONFIGURE_DEPENDS "${RT}/librecomp/src/*.cpp")
# Sem mods no 360: eles dependem do recompilador inteiro (ver NOTAS.md).
list(FILTER LIBRECOMP_SRC EXCLUDE REGEX "/(mods|mod_[a-z_]+)\\.cpp$")
file(GLOB_RECURSE PRISM_SRC CONFIGURE_DEPENDS "${RENDER}/terceiros/prism/src/prism/*.cpp" "${RENDER}/terceiros/prism/src/prism/*.c")

# Microcódigo de áudio do RSP sem o rastro de PC por rótulo (17/12, ferramentas/rsp_sem_rastro.py): a tarefa de áudio
# levava 7-10 ms no Xenia (1-2 no N64) e, passando de um quadro, o agendador do jogo descarta a seguinte (estalo).
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/aspMain_rapido.cpp"
    COMMAND python3 "${CMAKE_SOURCE_DIR}/ferramentas/rsp_sem_rastro.py" "${PSR}/rsp/aspMain.cpp" "${CMAKE_BINARY_DIR}/aspMain_rapido.cpp"
    DEPENDS "${PSR}/rsp/aspMain.cpp" "${CMAKE_SOURCE_DIR}/ferramentas/rsp_sem_rastro.py")
add_executable(stadium360
    jogo/main360.cpp
    jogo/rsp_aspmain_hook.cpp
    jogo/extras.c
    jogo/gb_audio.cpp
    "${CMAKE_BINARY_DIR}/aspMain_rapido.cpp"
    "${PSR}/rsp/gbTowerMain.cpp"
    "${PSR}/rsp/gbTowerColorMain.cpp"
    "${PSR}/rsp/njpgdspMain.cpp"
    ${ULTRAMODERN_SRC}
    ${LIBRECOMP_SRC}
    "${RT}/thirdparty/o1heap/o1heap/o1heap.c"
    "${RT}/thirdparty/xxHash/xxhash.c"
    "${RENDER}/graphic/Fast3D/interpreter.cpp"
    "${RENDER}/graphic/Fast3D/backends/gfx_xsdk.cpp"
    "${RENDER}/graphic/Fast3D/backends/gfx_xsdk_glsl.cpp"
    "${RENDER}/graphic/Fast3D/backends/gfx_xsdk_shader.cpp"
    "${RENDER}/graphic/Fast3D/backends/gfx_xsdk_window.cpp"
    "${RENDER}/stadium_render.cpp"
    ${PRISM_SRC}
)
set_target_properties(stadium360 PROPERTIES CXX_STANDARD 23 CXX_EXTENSIONS ON C_STANDARD 17 C_EXTENSIONS ON)
# MOODYCAMEL_NO_THREAD_LOCAL: a fila sem trava identifica threads pelo endereço de uma variável __thread; com o GCC do
# xsdk (--disable-tls) ela é emutls, liberada quando a thread acaba e reaproveitada por outra. Com isto, usa o id de
# thread do sistema (suspeita da queda intermitente em _malloc_r, 16/12).
target_compile_definitions(stadium360 PRIVATE STADIUM360 MOODYCAMEL_NO_THREAD_LOCAL)
target_compile_options(stadium360 PRIVATE -O2 -w -fno-strict-aliasing)
# O include/ do projeto vem primeiro: o recomp.h do 360 tem de vencer o do N64Recomp.
target_include_directories(stadium360 PRIVATE
    "${CMAKE_SOURCE_DIR}/include"
    "${CMAKE_SOURCE_DIR}/jogo"
    "${CMAKE_SOURCE_DIR}/gerado"
    "${PSR}/include"
    "${RT}/librecomp/include"
    "${RT}/librecomp/src"
    "${RT}/ultramodern/include"
    "${RT}/thirdparty"
    "${RT}/thirdparty/concurrentqueue"
    "${RT}/thirdparty/o1heap"
    "${RT}/thirdparty/miniz"
    "${RT}/thirdparty/json/include"
    "${RENDER}/compat"
    "${RENDER}"
    "${RENDER}/graphic/Fast3D"
    "${RENDER}/terceiros/prism/src"
    "${XENOSWORKS}/glslang-xenon"
    "${XENOSWORKS}/SDL-xenon/include"
)
# O librecomp inclui cabeçalhos próprios sem o prefixo librecomp/.
set_source_files_properties(${LIBRECOMP_SRC} PROPERTIES INCLUDE_DIRECTORIES "${RT}/librecomp/include/librecomp")

target_link_libraries(stadium360 PRIVATE
    jogo_gerado
    glslang
    glslang-default-resource-limits
    "${XENOSWORKS}/SDL-xenon/build-xsdk/libSDL3.a"
)

# Diagnóstico de corrupção do heap (jogo/malloc_guarda.c): -DSTADIUM360_GUARDA_MALLOC=ON.
option(STADIUM360_GUARDA_MALLOC "malloc com guardas e varredura periódica" OFF)
if (STADIUM360_GUARDA_MALLOC)
    target_sources(stadium360 PRIVATE jogo/malloc_guarda.c)
    target_compile_definitions(stadium360 PRIVATE STADIUM360_GUARDA_MALLOC)
    target_link_options(stadium360 PRIVATE -Wl,--wrap=malloc,--wrap=free,--wrap=calloc,--wrap=realloc
        -Wl,--wrap=memalign,--wrap=aligned_alloc,--wrap=posix_memalign)
endif()

xsdk_add_xex(stadium360 TITLE_ID 0x50534D33 NAME "Pokemon Stadium" VERSION 0.1.0.0)
