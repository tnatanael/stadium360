// stadium360: o main do Pokémon Stadium no Xbox 360 (xsdk). Equivale ao src/main/main.cpp do PokemonStadiumRecomp
// (mstan), reduzido ao que o jogo precisa: registro do jogo, microcódigos do RSP, vídeo pelo Fast3D, áudio e
// controles pelo SDL3 (SDL-xenon).
//
// A ROM (US v1.0) mora ao lado do .xex como pokestadium.us.1.0.z64: é o "ROM guardado" que a runtime procura em
// config_path / game_id + ".z64" (recomp.cpp, load_stored_rom), e ela confere o hash antes de usar.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#include <SDL3/SDL.h>

#include "recomp.h"
#include "librecomp/game.hpp"
#include "librecomp/overlays.hpp"
#include "librecomp/rsp.hpp"
#include "librecomp/addresses.hpp"
#include "librecomp/audio_uaf_protect.hpp"
#include "ultramodern/ultra_trace.hpp"
#include "ultramodern/scheduler_tick.hpp"

extern std::atomic<uint32_t> g_stadium_quadros;  // stadium_render.cpp
uint8_t* g_stadium_rdram_diag = nullptr;
extern "C" void stadium_redirecionar_pacote(uint32_t original, uint32_t novo, uint32_t tamanho);  // extras.c
extern "C" uint32_t ultramodern_diag_vi_voltas(void);
extern "C" int ultramodern_diag_message_mutex_livre(void);
extern "C" uint32_t ultramodern_diag_action_queue(void);
extern "C" uint32_t ultramodern_diag_sp_task_queue(void);
extern "C" uint32_t ultramodern_diag_external_pending(void);
extern "C" void ultramodern_diag_vi_estado(char* saida, size_t tamanho);
extern "C" uint32_t g_stadium_threads[32];
extern "C" void ultramodern_diag_enviar_externo(uint32_t mq, uint32_t msg);
extern "C" uint64_t ultramodern_sp_complete_count(void);
extern "C" void ultramodern_audio_esperas(uint32_t* esperas, uint32_t* estouradas);
extern "C" uint64_t g_stadium_perder_sp_em;
extern "C" int g_stadium_n_threads;
extern "C" void ultramodern_get_event_queues(uint32_t* out, int count);
extern "C" void ultramodern_mesg_recent_copy(void* out, size_t cap, size_t* n_written, uint64_t* next_seq_out);
extern "C" size_t ultramodern_mesg_event_size(void);
// Espelho de mesg_log::Event (runtime/ultramodern/src/mesgqueue.cpp); o tamanho é conferido antes de usar.
struct EventoMesg {
    uint64_t seq, ms;
    uint32_t mq, msg, thread;
    uint16_t thread_id, valid_before, valid_after;
    uint8_t op, block, game_thread, pad;
    uint16_t reserved;
};
extern uint8_t* g_stadium_rdram_diag;  // preenchido no init
extern "C" uint8_t* g_xsdk_rdram_base;
extern "C" uint32_t g_xsdk_rdram_paginas;
#include "ultramodern/ultramodern.hpp"
#include "ultramodern/error_handling.hpp"
#include "ultramodern/events.hpp"
#include "ultramodern/input.hpp"
#include "ultramodern/renderer_context.hpp"
#include "ultramodern/threads.hpp"
#include "xsdk/log.h"
#include "xsdk/kernel.h"
#include "xsdk/thread.h"
#include "xsdk/audio.h"

#define ARRLEN(x) (sizeof(x) / sizeof((x)[0]))
#include "recomp_overlays.inl"

extern volatile int g_stadium_captura_pedida;  // gfx_xsdk_window.cpp: L3/R3 marca a tela

gpr get_entrypoint_address();
extern "C" void recomp_entrypoint(uint8_t* rdram, recomp_context* ctx);

extern RspUcodeFunc aspMain;
extern RspUcodeFunc gbTowerMain;
extern RspUcodeFunc gbTowerColorMain;
extern RspUcodeFunc njpgdspMain;

namespace recomp {
void set_save_root(const std::filesystem::path& root);
}

namespace stadium360 {
std::unique_ptr<ultramodern::renderer::RendererContext> create_render_context(uint8_t* rdram,
                                                                              ultramodern::renderer::WindowHandle,
                                                                              bool);
}
namespace pokestadium::rsp {
void register_pre_task_hooks();
}

// ---- Caminhos de arquivo da runtime (app_paths.h do PC): no 360, tudo mora ao lado do .xex, em game:\ ----------------

namespace pkmnstadium {
std::filesystem::path exe_dir() {
    return std::filesystem::path("game:\\");
}
std::filesystem::path app_file(const std::string& name) {
    return std::filesystem::path("game:\\" + name);
}
}  // namespace pkmnstadium

extern "C" const char* psr_app_file_c(const char* name, char* out, unsigned long out_size) {
    if (out == nullptr || out_size == 0) {
        return "";
    }
    std::snprintf(out, out_size, "game:\\%s", name != nullptr ? name : "");
    return out;
}

// ---- O que o port de PC define no servidor de depuração e no post-mortem e a runtime referencia -----------------------

namespace pkmnstadium::dbg {
std::atomic<uint64_t> g_frame_count{0};
std::atomic<uint64_t> g_send_dl_count{0};
}  // namespace pkmnstadium::dbg

extern "C" void psr_post_mortem_dump(const char* reason, void*) {
    xsdk_log_write("stadium360: post-mortem: %s", reason != nullptr ? reason : "?");
}

namespace {

// ---- Seções e overlays gerados (o register_overlays.cpp do PC) -------------------------------------------------

void registrar_overlays() {
    recomp::overlays::overlay_section_table_data_t sections{
        .code_sections = section_table,
        .num_code_sections = ARRLEN(section_table),
        .total_num_sections = num_sections,
    };
    recomp::overlays::overlays_by_index_t overlays{
        .table = overlay_sections_by_index,
        .len = ARRLEN(overlay_sections_by_index),
    };
    recomp::overlays::register_overlays(sections, overlays);
}

// ---- RSP ---------------------------------------------------------------------------------------------------------

// Palavra big-endian da rdram (no 360 ela está na ordem do N64).
bool palavra_rdram(uint8_t* rdram, uint32_t vaddr, uint32_t esperado) {
    const uint32_t paddr = vaddr & 0x1FFFFFFFu;
    if (paddr > 0x800000u - 4) {
        return false;
    }
    const uint32_t valor = ((uint32_t)rdram[paddr] << 24) | ((uint32_t)rdram[paddr + 1] << 16) |
                           ((uint32_t)rdram[paddr + 2] << 8) | (uint32_t)rdram[paddr + 3];
    return valor == esperado;
}

bool boot_casa(uint8_t* rdram, const OSTask* task, uint32_t tamanho, uint32_t w0, uint32_t w1) {
    const uint32_t boot = (uint32_t)task->t.ucode_boot;
    return boot != 0 && (uint32_t)task->t.ucode_boot_size == tamanho && palavra_rdram(rdram, boot, w0) &&
           palavra_rdram(rdram, boot + 4, w1);
}

RspUcodeFunc* microcodigo(uint8_t* rdram, const OSTask* task) {
    if (boot_casa(rdram, task, 0xA40, 0x401A6000u, 0xC800207Cu)) {
        return gbTowerMain;
    }
    if (boot_casa(rdram, task, 0x9E4, 0x401A6000u, 0xC800207Cu)) {
        return gbTowerColorMain;
    }
    switch (task->t.type) {
        case M_AUDTASK:
            return aspMain;
        case M_NJPEGTASK: {
            // Diagnóstico: as primeiras tarefas JPEG (saída em data_ptr/output_buff).
            static unsigned n_jpeg = 0;
            if (n_jpeg++ < 4) {
                xsdk_log_write("stadium360: tarefa JPEG %u: data 0x%08X tamanho 0x%X out 0x%08X", n_jpeg,
                               (unsigned)task->t.data_ptr, (unsigned)task->t.data_size, (unsigned)task->t.output_buff);
            }
            return njpgdspMain;
        }
        default:
            xsdk_log_write("stadium360: tarefa RSP desconhecida %u", (unsigned)task->t.type);
            return nullptr;
    }
}

// ---- Áudio (SDL3) --------------------------------------------------------------------------------------------------
// As amostras chegam como ponteiro para a rdram: int16 estéreo intercalado. No 360 a rdram está na ordem do N64, que
// é a do host, então vão direto (no PC o main troca os canais por causa da memória invertida).

SDL_AudioStream* g_audio = nullptr;
SDL_AudioSpec g_audio_spec{SDL_AUDIO_S16, 2, 32000};

void audio_abrir() {
    // Diagnóstico (16/12): cache:\\stadium360_sem_audio deixa o título mudo, sem abrir o áudio do SDL.
    if (FILE* f = std::fopen("cache:\\stadium360_sem_audio", "rb")) {
        std::fclose(f);
        xsdk_log_write("stadium360: áudio desligado (cache:\\stadium360_sem_audio)");
        return;
    }
    g_audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &g_audio_spec, nullptr, nullptr);
    if (g_audio == nullptr) {
        xsdk_log_write("stadium360: áudio não abriu: %s", SDL_GetError());
        return;
    }
    // Fica pausado até a fila ter a folga (queue_samples retoma).
}

// Diagnóstico: com stadium360_audio em cache:\\ (Xenia) ou game:\\ (console: a pasta do jogo, que o FTP alcança)
// presente, as primeiras ~60 s de amostras (int16 estéreo, na ordem do host = big-endian) vão para audio_dump.raw no
// mesmo lugar, para analisar no PC (o Xenia do teste é mudo).
bool g_audio_esperando = true;   // começa enchendo a folga
bool g_audio_tocou = false;
unsigned g_audio_faltas = 0;
int g_audio_menor = 0x7FFFFFFF;
FILE* g_audio_dump = nullptr;
size_t g_audio_dump_bytes = 0;
bool g_audio_dump_conferido = false;
// O arquivo-sinal pode dizer "<início em s> <duração em s>" (ex.: "200 90" para pegar a batalha); vazio = 0 60.
int g_audio_dump_inicio = 0, g_audio_dump_duracao = 60;
uint64_t g_audio_quadros_total = 0;
// Cliques (17/12, o dono ainda ouve chiado no console): segunda diferença |s[n] - 2s[n-1] + s[n-2]| acima do limiar,
// contada na emenda entre buffers do AI (as 2 primeiras amostras de cada canal) e no meio deles. Emenda rasgada aparece
// na emenda; som velho emendado pelo próprio jogo (anéis da voz e da plateia) aparece no meio.
constexpr int kLimiarClique = 12000;
int16_t g_ultimas[2][2] = {};
uint32_t g_cliques_emenda = 0, g_cliques_meio = 0, g_buffers_audio = 0, g_amostras_audio = 0;
uint32_t g_buffers_relatorio = 0;
extern "C" void ultramodern_audtask_stats(uint32_t* n, uint32_t* media_us, uint32_t* max_us);
extern "C" uint64_t ultramodern_submit_audio_count(void);

void queue_samples(int16_t* amostras, size_t quantidade) {
    if (!g_audio_dump_conferido) {
        g_audio_dump_conferido = true;
        const char* sinal = nullptr;
        const char* saida = nullptr;
        FILE* f = std::fopen("cache:\\stadium360_gravar_audio", "rb");
        if (f != nullptr) {
            sinal = "cache";
            saida = "cache:\\audio_dump.raw";
        } else if ((f = std::fopen("game:\\stadium360_gravar_audio", "rb")) != nullptr) {
            sinal = "game";
            saida = "game:\\audio_dump.raw";
        }
        if (f != nullptr) {
            int a = 0, b = 60;
            if (std::fscanf(f, "%d %d", &a, &b) == 2 && a >= 0 && b > 0 && b <= 600) {
                g_audio_dump_inicio = a;
                g_audio_dump_duracao = b;
            }
            std::fclose(f);
            g_audio_dump = std::fopen(saida, "wb");
            xsdk_log_write("stadium360: gravando o áudio em %s:\\audio_dump.raw de %d s a %d s (%d Hz)", sinal,
                           g_audio_dump_inicio, g_audio_dump_inicio + g_audio_dump_duracao, g_audio_spec.freq);
        }
    }
    g_audio_quadros_total += quantidade / 2;
    if (quantidade >= 4) {
        g_buffers_audio++;
        g_amostras_audio += (uint32_t)(quantidade / 2);
        for (int c = 0; c < 2; c++) {
            int a = g_ultimas[c][0], b = g_ultimas[c][1];  // s[n-2], s[n-1]
            for (size_t i = c, k = 0; i < quantidade; i += 2, k++) {
                const int x = amostras[i];
                const int d2 = x - 2 * b + a;
                if (d2 > kLimiarClique || d2 < -kLimiarClique) {
                    (k < 2 ? g_cliques_emenda : g_cliques_meio)++;
                }
                a = b;
                b = x;
            }
            g_ultimas[c][0] = (int16_t)a;
            g_ultimas[c][1] = (int16_t)b;
        }
    }
    if (g_audio_dump != nullptr && quantidade > 0 &&
        g_audio_quadros_total >= (uint64_t)g_audio_dump_inicio * (uint64_t)g_audio_spec.freq) {
        std::fwrite(amostras, sizeof(int16_t), quantidade, g_audio_dump);
        g_audio_dump_bytes += quantidade * sizeof(int16_t);
        // Tamanho de cada buffer gravado (17/12): liga os saltos medidos contra o ares aos quadros de áudio.
        static uint16_t tamanhos[4000];
        static uint32_t n_tamanhos = 0;
        if (n_tamanhos < 4000) tamanhos[n_tamanhos++] = (uint16_t)(quantidade / 2);
        if (n_tamanhos == 4000 || g_audio_dump_bytes > (size_t)g_audio_spec.freq * 4 * g_audio_dump_duracao) {
            for (uint32_t i = 0; i < n_tamanhos; i += 50) {
                char linha[400];
                int k = 0;
                for (uint32_t j = i; j < n_tamanhos && j < i + 50; j++) k += std::snprintf(linha + k, sizeof(linha) - k, " %u", tamanhos[j]);
                xsdk_log_write("stadium360: buffers gravados %u:%s", (unsigned)i, linha);
            }
            n_tamanhos = 4001;
        }
        if (g_audio_dump_bytes > (size_t)g_audio_spec.freq * 4 * g_audio_dump_duracao) {
            std::fclose(g_audio_dump);
            g_audio_dump = nullptr;
            xsdk_log_write("stadium360: gravação de áudio encerrada (%u bytes)", (unsigned)g_audio_dump_bytes);
        }
    }
    if (g_audio != nullptr && quantidade > 0) {
        // Começa a tocar só com 80 ms na fila. Depois, conta as vezes em que a fila estava seca ao chegar mais som
        // (diagnóstico do som "um pouco distorcido" da abertura no console, 17/12).
        const int alvo = g_audio_spec.freq * 4 * 80 / 1000;
        const int antes = SDL_GetAudioStreamQueued(g_audio);
        // Só conta: pausar para reencher a cada fila seca virava buraco de 80 ms se a fila do SDL vivesse perto do zero
        // (no Xenia ela fica em 0-30 ms o tempo todo, com o dispositivo puxando aos pedaços).
        if (antes <= 0 && g_audio_tocou) {
            g_audio_faltas++;
        }
        SDL_PutAudioStreamData(g_audio, amostras, (int)(quantidade * sizeof(int16_t)));
        const int depois = SDL_GetAudioStreamQueued(g_audio);
        if (g_audio_esperando && depois >= alvo) {
            g_audio_esperando = false;
            g_audio_tocou = true;
            SDL_ResumeAudioStreamDevice(g_audio);
        }
        if (depois < g_audio_menor) {
            g_audio_menor = depois;
        }
    }
}

// Sonda dos anéis de voz e plateia (17/12). O alimentador do jogo (func_80044EA4, n_mainbus) copia a cada quadro de
// áudio as últimas N amostras decodificadas de uma stream da ROM para um anel de ~2 quadros; se a stream tem menos de N
// decodificadas, a cópia leva som velho (as emendas medidas no Xenia, e o "chiado da batalha" que o projeto original
// deixou aberto). Lida da RAM do N64 a cada ~1 ms: quanto a stream tem decodificado e a folga do anel.
struct SondaAnel {
    uint32_t leituras = 0, decod_min = 0xFFFFFFFFu, decod_baixo = 0, margem_min = 0xFFFFFFFFu, margem_baixa = 0;
    uint32_t meio_min = 0xFFFFFFFFu, meio_baixo = 0;  // só com blocos ainda por decodificar (não é o fim da fala)
};
SondaAnel g_sonda[2];
// Experimento (17/12): stadium360_decod<N> em cache:\\ ou game:\\ põe N blocos de 160 amostras por quadro na
// decodificação da stream (o jogo usa 2), para ver se as emendas somem.
int g_decod_blocos = -1;
uint32_t n64_u32(uint32_t a) { return *(const volatile uint32_t*)(g_xsdk_rdram_base + (a & 0x7FFFFCu)); }
uint8_t n64_u8(uint32_t a) { return *(const volatile uint8_t*)(g_xsdk_rdram_base + (a & 0x7FFFFFu)); }
// Sonda do cache de DMA do áudio (17/12): __amDMA (3D140.c) devolve lixo quando a lista de livres acaba, e reaproveita
// buffers de 2 quadros atrás. dmaState em 0x800FCAB8 = { u8 initialized; firstUsed; firstFree }; AMDMABuffer =
// { next, prev, startAddr, lastFrame, ptr }.
struct SondaDma {
    uint32_t leituras = 0, livres_min = 0xFFFFFFFFu, vazias = 0, usados_max = 0;
} g_sonda_dma;
static uint32_t lista_tamanho(uint32_t p) {
    uint32_t n = 0;
    while (n < 256 && (p & 0xFF800000u) == 0x80000000u) {
        n++;
        p = n64_u32(p);
    }
    return n;
}
void sondar_aneis() {
    if (g_xsdk_rdram_base == nullptr) {
        return;
    }
    if (n64_u8(0x800FCAB8u) != 0) {
        g_sonda_dma.leituras++;
        const uint32_t livres = lista_tamanho(n64_u32(0x800FCAC0u)), usados = lista_tamanho(n64_u32(0x800FCABCu));
        g_sonda_dma.livres_min = std::min(g_sonda_dma.livres_min, livres);
        g_sonda_dma.vazias += livres == 0;
        g_sonda_dma.usados_max = std::max(g_sonda_dma.usados_max, usados);
    }
    if (g_decod_blocos < 0) {
        g_decod_blocos = 0;
        for (int n = 3; n <= 8; n++) {
            char nome[2][48];
            std::snprintf(nome[0], sizeof(nome[0]), "cache:\\stadium360_decod%d", n);
            std::snprintf(nome[1], sizeof(nome[1]), "game:\\stadium360_decod%d", n);
            for (auto* c : nome) {
                if (FILE* f = std::fopen(c, "rb")) {
                    std::fclose(f);
                    g_decod_blocos = n;
                }
            }
        }
        if (g_decod_blocos > 0) {
            xsdk_log_write("stadium360: experimento: stream de voz/plateia com %d blocos por quadro", g_decod_blocos);
        }
    }
    for (int i = 0; i < 2; i++) {
        const uint32_t p = n64_u32(0x800FCED8u + 4 * i);
        if ((p & 0xFF800000u) != 0x80000000u || n64_u8(p + 0x25D1) != 3) {
            continue;  // stream parada (estado 3 = tocando)
        }
        SondaAnel& s = g_sonda[i];
        s.leituras++;
        if (g_decod_blocos > 0 && n64_u8(p + 0x25D2) != (uint8_t)g_decod_blocos) {
            *(volatile uint8_t*)(g_xsdk_rdram_base + ((p + 0x25D2) & 0x7FFFFFu)) = (uint8_t)g_decod_blocos;
        }
        const uint32_t dec = n64_u32(p + 0x25CC) - n64_u32(p + 0x25C8);
        const uint32_t restam = (n64_u32(p + 0x2598) >> 16) & 0xFFFF;
        if (restam > 0 && restam < 0x8000) {
            s.meio_min = std::min(s.meio_min, dec);
            s.meio_baixo += dec < 0x200;
        }
        const uint32_t f30 = n64_u32(0x800FCF30u + 4 * i) % 2208, f38 = n64_u32(0x800FCF38u + 4 * i) % 2208;
        const uint32_t margem = (f38 + 2208 - f30) % 2208;
        s.decod_min = std::min(s.decod_min, dec);
        s.decod_baixo += dec < 0x200;
        s.margem_min = std::min(s.margem_min, margem);
        s.margem_baixa += margem < 0x100;
    }
}

// Para o log: faltas (fila seca) e o menor nível da fila desde a última chamada.
void audio_relatorio() {
    static unsigned faltas_antes = 0;
    if (g_audio == nullptr) {
        return;
    }
    const int bytes_ms = g_audio_spec.freq * 4 / 1000;
    uint32_t esperas = 0, estouradas = 0;
    ultramodern_audio_esperas(&esperas, &estouradas);
    xsdk_log_write("stadium360: áudio: %u faltas (total %u), fila agora %d ms, menor %d ms; buffer esperou a tarefa %u "
                   "vezes (%u passaram de 100 ms)", g_audio_faltas - faltas_antes,
                   g_audio_faltas, SDL_GetAudioStreamQueued(g_audio) / bytes_ms,
                   g_audio_menor == 0x7FFFFFFF ? -1 : g_audio_menor / bytes_ms, (unsigned)esperas, (unsigned)estouradas);
    faltas_antes = g_audio_faltas;
    g_audio_menor = 0x7FFFFFFF;
    // A saída: quadros de 5,3 ms que o kernel tocou mudos porque a thread do SDL atrasou (xsdk:include/xsdk/audio.h).
    XsdkAudioStats st{};
    xsdk_audio_stats(&st);
    static uint32_t mudos_antes = 0, tocados_antes = 0, quadros_antes = 0;
    static auto t_antes = std::chrono::steady_clock::now();
    const auto agora = std::chrono::steady_clock::now();
    const double seg = std::chrono::duration<double>(agora - t_antes).count();
    const uint32_t quadros = g_stadium_quadros.load(std::memory_order_relaxed);
    xsdk_log_write("stadium360: áudio: em %.1f s, %u buffers do AI (%u amostras/s), cliques %u na emenda e %u no meio; "
                   "saída %u quadros tocados, %u mudos (total %u), menor fila %u, maior espera %u us; jogo a %.1f qps",
                   seg, (unsigned)g_buffers_audio, (unsigned)(seg > 0 ? g_amostras_audio / seg : 0),
                   (unsigned)g_cliques_emenda, (unsigned)g_cliques_meio, (unsigned)(st.played - tocados_antes),
                   (unsigned)(st.silent - mudos_antes), (unsigned)st.silent, (unsigned)st.fewest_queued,
                   (unsigned)st.longest_wait_us, seg > 0 ? (quadros - quadros_antes) / seg : 0.0);
    mudos_antes = st.silent;
    tocados_antes = st.played;
    quadros_antes = quadros;
    t_antes = agora;
    g_buffers_relatorio = g_buffers_audio;
    g_buffers_audio = g_amostras_audio = g_cliques_emenda = g_cliques_meio = 0;
    {
        // Quadros de áudio criados (buffers que chegaram) x tarefas de áudio que o jogo mandou ao RSP: a diferença são
        // tarefas descartadas pelo agendador do jogo (5580.c), cada uma um estalo.
        uint32_t n = 0, media = 0, maximo = 0;
        ultramodern_audtask_stats(&n, &media, &maximo);
        static uint64_t enviadas_antes = 0;
        const uint64_t enviadas = ultramodern_submit_audio_count();
        xsdk_log_write("stadium360: tarefas de áudio: %u enviadas ao RSP para %u buffers (%d perdidas); %u rodadas, "
                       "média %u us, máx %u us", (unsigned)(enviadas - enviadas_antes), (unsigned)g_buffers_relatorio,
                       (int)g_buffers_relatorio - (int)(enviadas - enviadas_antes), (unsigned)n, (unsigned)media,
                       (unsigned)maximo);
        enviadas_antes = enviadas;
    }
    if (g_sonda_dma.leituras > 0) {
        xsdk_log_write("stadium360: DMA do áudio: %u leituras, livres mín %u (lista vazia em %u), usados máx %u, "
                       "buffer de %u bytes", (unsigned)g_sonda_dma.leituras, (unsigned)g_sonda_dma.livres_min,
                       (unsigned)g_sonda_dma.vazias, (unsigned)g_sonda_dma.usados_max, (unsigned)n64_u32(0x800FCB04u));
        g_sonda_dma = SondaDma{};
    }
    for (int i = 0; i < 2; i++) {
        SondaAnel& s = g_sonda[i];
        if (s.leituras > 0) {
            xsdk_log_write("stadium360: anel %d (voz/plateia): %u leituras tocando, decodificado mín %u (abaixo de 512 em "
                           "%u; no meio da fala mín %u, abaixo de 512 em %u), folga do anel mín %u bytes (abaixo de 256 "
                           "em %u)", i, (unsigned)s.leituras, (unsigned)s.decod_min, (unsigned)s.decod_baixo,
                           (unsigned)s.meio_min, (unsigned)s.meio_baixo, (unsigned)s.margem_min,
                           (unsigned)s.margem_baixa);
        }
        s = SondaAnel{};
    }
}

size_t get_frames_remaining() {
    if (g_audio == nullptr) {
        return 0;
    }
    const int bytes = SDL_GetAudioStreamQueued(g_audio);
    return bytes > 0 ? (size_t)bytes / (2 * sizeof(int16_t)) : 0;
}

void set_frequency(uint32_t freq) {
    xsdk_log_write("stadium360: frequência de áudio %u Hz", (unsigned)freq);
    g_audio_spec.freq = (int)freq;
    if (g_audio != nullptr) {
        SDL_SetAudioStreamFormat(g_audio, &g_audio_spec, nullptr);
    }
}

// ---- Controles (SDL3) ----------------------------------------------------------------------------------------------
// O mapa padrão do PC (input_bindings.cpp): A=A, B=B, Z=gatilhos, Start, D-pad, L=LB, R=RB, C=analógico direito,
// analógico=analógico esquerdo.

constexpr int kPortas = 4;
SDL_Gamepad* g_pads[kPortas] = {};

void abrir_pads() {
    int n = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&n);
    for (int i = 0; i < kPortas; i++) {
        if (g_pads[i] != nullptr && !SDL_GamepadConnected(g_pads[i])) {
            SDL_CloseGamepad(g_pads[i]);
            g_pads[i] = nullptr;
        }
    }
    for (int i = 0; ids != nullptr && i < n; i++) {
        bool aberto = false;
        for (int p = 0; p < kPortas; p++) {
            if (g_pads[p] != nullptr && SDL_GetGamepadID(g_pads[p]) == ids[i]) {
                aberto = true;
            }
        }
        if (aberto) {
            continue;
        }
        for (int p = 0; p < kPortas; p++) {
            if (g_pads[p] == nullptr) {
                g_pads[p] = SDL_OpenGamepad(ids[i]);
                break;
            }
        }
    }
    SDL_free(ids);
}

void poll_input() {
    SDL_UpdateGamepads();
}

float eixo(SDL_Gamepad* pad, SDL_GamepadAxis a) {
    return SDL_GetGamepadAxis(pad, a) / 32767.0f;
}

bool get_input(int porta, uint16_t* botoes, float* x, float* y) {
    *botoes = 0;
    *x = 0.0f;
    *y = 0.0f;
    if (porta < 0 || porta >= kPortas || g_pads[porta] == nullptr) {
        return false;
    }
    SDL_Gamepad* pad = g_pads[porta];
    constexpr float kLimiar = 0.5f;
    uint16_t b = 0;
    // Mapa do 360 (17/12, pedido do dono: "confuso saber que botão apertar"). A e B do N64 nos A e B do controle, as
    // mesmas letras que o jogo mostra e cita ("Botão A: Sim  Botão B: Não"); antes era o padrão do Starship (B = X),
    // e o B do controle virava C▼. Os golpes da batalha são os quatro botões C (o jogo não os lista; R "Checar" mostra
    // qual é qual): ficam em X (C◀), Y (C▲), RT (C▶) e LT (C▼), e também no analógico direito. L = LB, R = RB,
    // Z (só a Galeria usa) = BACK.
    const bool rt = eixo(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > kLimiar;
    const bool lt = eixo(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > kLimiar;
    if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_SOUTH)) b |= 0x8000;           // A
    if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_EAST)) b |= 0x4000;            // B
    if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_BACK)) b |= 0x2000;            // Z (BACK)
    if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_START)) b |= 0x1000;
    if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_UP)) b |= 0x0800;
    if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_DOWN)) b |= 0x0400;
    if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_LEFT)) b |= 0x0200;
    if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) b |= 0x0100;
    // O Stadium ignora o analógico nos menus (medido no Xenia, 17/12): ele vale também como direcional, como o dono
    // esperava. Continua indo como analógico para o que o usa (minijogos).
    {
        const float sx = eixo(pad, SDL_GAMEPAD_AXIS_LEFTX), sy = eixo(pad, SDL_GAMEPAD_AXIS_LEFTY);
        if (sy < -kLimiar) b |= 0x0800;
        if (sy > kLimiar) b |= 0x0400;
        if (sx < -kLimiar) b |= 0x0200;
        if (sx > kLimiar) b |= 0x0100;
    }
    if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER)) b |= 0x0020;   // L (LB)
    if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER)) b |= 0x0010;  // R (RB)
    const float cx = eixo(pad, SDL_GAMEPAD_AXIS_RIGHTX), cy = eixo(pad, SDL_GAMEPAD_AXIS_RIGHTY);
    if (cy < -kLimiar || SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_NORTH)) b |= 0x0008;  // C▲ (Y)
    if (cy > kLimiar || lt) b |= 0x0004;                                                      // C▼ (LT)
    if (cx < -kLimiar || SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_WEST)) b |= 0x0002;   // C◀ (X)
    if (cx > kLimiar || rt) b |= 0x0001;                                                      // C▶ (RT)
    *botoes = b;
    // L3 ou R3 (o N64 não tem): com as capturas ligadas, marca a tela (gfx_xsdk_window.cpp); vibra curto ao marcar.
    if (porta == 0) {
        static bool apertado = false;
        const bool agora = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_LEFT_STICK) ||
                           SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_RIGHT_STICK);
        if (agora && !apertado) {
            g_stadium_captura_pedida = 1;
            SDL_RumbleGamepad(pad, 0x9000, 0x9000, 150);
        }
        apertado = agora;
    }
    // O analógico do N64 chega a ~85 de 127; Y positivo é para cima.
    constexpr float kAlcance = 85.0f / 127.0f;
    float lx = eixo(pad, SDL_GAMEPAD_AXIS_LEFTX), ly = -eixo(pad, SDL_GAMEPAD_AXIS_LEFTY);
    constexpr float kMorta = 0.15f;
    lx = (lx > -kMorta && lx < kMorta) ? 0.0f : lx;
    ly = (ly > -kMorta && ly < kMorta) ? 0.0f : ly;
    *x = lx * kAlcance;
    *y = ly * kAlcance;
    return true;
}

void set_rumble(int porta, bool ligado) {
    if (porta >= 0 && porta < kPortas && g_pads[porta] != nullptr) {
        SDL_RumbleGamepad(g_pads[porta], ligado ? 0xA000 : 0, ligado ? 0xA000 : 0, ligado ? 1000 : 0);
    }
}

ultramodern::input::connected_device_info_t get_connected_device_info(int porta) {
    if (porta >= 0 && porta < kPortas && g_pads[porta] != nullptr) {
        return {ultramodern::input::Device::Controller, ultramodern::input::Pak::RumblePak};
    }
    return {ultramodern::input::Device::None, ultramodern::input::Pak::None};
}

// ---- Vídeo / laço principal ------------------------------------------------------------------------------------------

ultramodern::gfx_callbacks_t::gfx_data_t create_gfx() {
    return nullptr;
}

ultramodern::renderer::WindowHandle create_window(ultramodern::gfx_callbacks_t::gfx_data_t) {
    return {};
}

#ifdef STADIUM360_GUARDA_MALLOC
extern "C" void guarda_varrer(void);
#endif

// Memória livre do título no log, para acompanhar o consumo (páginas de 4 KB).
void registrar_memoria(const char* quando) {
    MM_QUERY_STATISTICS_RESULT m{};
    m.size = sizeof(m);
    if (MmQueryStatistics(&m) >= 0) {
        xsdk_log_write("stadium360: memória (%s): %u MB livres, título com %u MB (heap %u, virtual %u, imagem %u)",
                       quando, (unsigned)(m.title.available_pages / 256), (unsigned)(m.title.physical_pages / 256),
                       (unsigned)(m.title.heap_pages / 256), (unsigned)(m.title.virtual_pages / 256),
                       (unsigned)(m.title.image_pages / 256));
    }
}

// Vigia de travamento: se os quadros param por ~8 s depois de começarem, despeja uma vez os últimos eventos do anel
// de rastreio da libultra (quem chamou o quê, de que thread), para achar a fila em que o jogo ficou esperando.
void vigiar_quadros() {
    static uint32_t ultimo = 0, parado = 0;
    static bool despejado = false;
    const uint32_t q = g_stadium_quadros.load(std::memory_order_relaxed);
    if (q == 0 || q != ultimo) {
        ultimo = q;
        parado = 0;
        return;
    }
    if (++parado < 4 || despejado) {
        return;
    }
    despejado = true;
    const uint64_t fim = recomp_ultra_trace_write_idx();
    const uint64_t janela = std::min<uint64_t>(fim, recomp_ultra_trace_capacity());
    xsdk_log_write("stadium360: TRAVOU no quadro %u (eventos da libultra: %llu)", (unsigned)q, (unsigned long long)fim);
    {
        const uint32_t vi1 = ultramodern_diag_vi_voltas();
        int livre = 0;
        for (int k = 0; k < 10; k++) {  // ~100 ms tentando: mutex segurado o tempo todo = alguém preso com ele
            livre += ultramodern_diag_message_mutex_livre();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        const uint32_t vi2 = ultramodern_diag_vi_voltas();
        xsdk_log_write("stadium360: vídeo do host %u -> %u voltas em 300 ms; mutex de mensagens livre em %d de 10; "
                       "fila de ações %u, tarefas do RSP %u, mensagens externas pendentes %u",
                       vi1, vi2, livre, ultramodern_diag_action_queue(), ultramodern_diag_sp_task_queue(),
                       ultramodern_diag_external_pending());
        char vi[256];
        ultramodern_diag_vi_estado(vi, sizeof(vi));
        xsdk_log_write("stadium360: %s", vi);
        // Em que fila cada thread espera: OSThread.queue (offset 8) aponta para mq->blocked_on_recv (+0) ou
        // blocked_on_send (+4). Comparar com as filas dos eventos do hardware.
        if (g_stadium_rdram_diag != nullptr) {
            uint8_t* r = g_stadium_rdram_diag;
            auto w32 = [r](uint32_t va) -> uint32_t {
                const uint32_t p = va & 0x00FFFFFFu;
                return p < 0x800000u - 4 ? ((uint32_t)r[p] << 24 | (uint32_t)r[p + 1] << 16 | (uint32_t)r[p + 2] << 8 | r[p + 3]) : 0;
            };
            uint32_t ev[5] = {};
            ultramodern_get_event_queues(ev, 5);
            xsdk_log_write("  filas do hardware: SP=%08X DP=%08X AI=%08X SI=%08X VI=%08X", ev[0], ev[1], ev[2], ev[3], ev[4]);
            for (int k = 0; k < g_stadium_n_threads; k++) {
                const uint32_t t = g_stadium_threads[k];
                const uint32_t prio = w32(t + 4), fila = w32(t + 8), estado = w32(t + 0x10) >> 16, id = w32(t + 0x14);
                const char* nomes[] = { "parada", "na fila", "rodando", "bloqueada" };
                char extra[160] = "";
                if (fila != 0 && estado == 3) {
                    // Bloqueada para receber (queue == &mq->blocked_on_recv) ou para enviar (&mq->blocked_on_send).
                    for (uint32_t d = 0; d <= 4; d += 4) {
                        const uint32_t mq = fila - d;
                        const uint32_t valid = w32(mq + 8), cnt = w32(mq + 16);
                        if (cnt > 0 && cnt <= 256 && valid <= cnt) {
                            std::snprintf(extra, sizeof(extra), " em mq=%08X (%s) mensagens %u de %u", mq,
                                          d == 0 ? "recebe" : "envia", valid, cnt);
                            break;
                        }
                    }
                }
                xsdk_log_write("  thread t%u (%08X) prio %u: %s, fila %08X%s", id, t, prio,
                               estado < 4 ? nomes[estado] : "?", fila, extra);
            }
        }
        // Histórico da fila do escalonador do jogo (0x800A6CD0) sem os retraces (0x66): o que aconteceu com cada aviso
        // de SP (0x64), DP (0x65) e pedido de tarefa (0x67).
        if (ultramodern_mesg_event_size() == sizeof(EventoMesg)) {
            static std::vector<EventoMesg> evs(65536);
            size_t n = 0;
            uint64_t prox = 0;
            ultramodern_mesg_recent_copy(evs.data(), evs.size(), &n, &prox);
            const char* ops[] = { "?", "envia(jogo)", "envia(externo)", "recv-entra", "recv-bloqueia", "recv-ok",
                                  "externo-entregue", "externo-cheia-reenfileira", "envio-bloqueia", "externo-DESCARTADO",
                                  "envio-DESCARTADO" };
            std::vector<size_t> sel;
            for (size_t i = n; i > 0 && sel.size() < 40; --i) {
                const EventoMesg& e = evs[i - 1];
                if (e.mq == 0x800A6CD0u && e.msg != 0x66u && e.op != 3 && e.op != 4) sel.push_back(i - 1);
            }
            xsdk_log_write("  fila do escalonador (sem retraces), %u eventos, do mais novo:", (unsigned)sel.size());
            for (size_t i : sel) {
                const EventoMesg& e = evs[i];
                xsdk_log_write("    [%llu] %llu ms t%u %s msg=%08X fila %u->%u", (unsigned long long)e.seq,
                               (unsigned long long)e.ms, e.thread_id, e.op < 11 ? ops[e.op] : "?", e.msg, e.valid_before,
                               e.valid_after);
            }
        } else {
            xsdk_log_write("  (mesg_log com tamanho %u, espelho %u: não lido)", (unsigned)ultramodern_mesg_event_size(),
                           (unsigned)sizeof(EventoMesg));
        }
        // Último laço de cada thread (pontos de laço do código gerado): quem gira, onde, e quantas voltas em 300 ms.
        const uint32_t cap = ultramodern_loop_checkpoint_capacity();
        std::vector<ultramodern_loop_checkpoint_event> antes(cap), depois(cap);
        std::vector<int> tem(cap, 0);
        for (uint32_t t = 0; t < cap; t++) tem[t] = ultramodern_loop_checkpoint_get(t, &antes[t]);
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        for (uint32_t t = 0; t < cap; t++) {
            if (tem[t] && ultramodern_loop_checkpoint_get(t, &depois[t])) {
                xsdk_log_write("  laço t%u: pc=%08X (antes %08X) voltas +%llu em 300 ms, último em %u ms", t,
                               depois[t].pc, antes[t].pc, (unsigned long long)(depois[t].count - antes[t].count),
                               depois[t].ms);
            }
        }
    }
    // Último evento de cada thread (até 64 ids) e de cada evento da runtime (nomes com '~').
    struct Ultimo { bool tem; recomp_ultra_trace_event ev; };
    static Ultimo por_thread[64];
    static Ultimo por_evento[16];
    static char nomes_evento[16][40];
    int n_eventos = 0;
    std::vector<recomp_ultra_trace_event> recentes;
    for (uint64_t i = fim; i > fim - janela; --i) {
        recomp_ultra_trace_event ev{};
        if (!recomp_ultra_trace_get(i - 1, &ev)) continue;
        if (ev.name[0] == '~') {
            int k = 0;
            while (k < n_eventos && std::strcmp(nomes_evento[k], ev.name) != 0) k++;
            if (k == n_eventos && n_eventos < 16) { std::strcpy(nomes_evento[k], ev.name); n_eventos++; }
            if (k < 16 && !por_evento[k].tem) por_evento[k] = {true, ev};
        } else if (ev.thread_id < 64 && !por_thread[ev.thread_id].tem) {
            por_thread[ev.thread_id] = {true, ev};
        }
        // Fora da rotina: o ciclo de cada VI (retrace, escalonador mandando VTRE, áudio) se repete igual e esconde o
        // que interessa (tarefas do SP, avisos de SP/DP, envios às filas das tarefas).
        const bool rotina =
            std::strncmp(ev.name, "osWritebackDCache", 17) == 0 || std::strncmp(ev.name, "osInvalDCache", 13) == 0 ||
            std::strcmp(ev.name, "osAiSetNextBuffer_recomp") == 0 || std::strcmp(ev.name, "osGetTime_recomp") == 0 ||
            std::strcmp(ev.name, "~vi_retrace") == 0 ||
            ((ev.thread_id == 3 || ev.thread_id == 4) &&
             (ev.a0 == 0x800A6CD0u || ev.a0 == 0x800A8640u || ev.a0 == 0x80083E60u));
        if (recentes.size() < 80 && !rotina) {
            recentes.push_back(ev);
        }
    }
    auto escrever = [](const char* rotulo, const recomp_ultra_trace_event& ev) {
        xsdk_log_write("  %s [%llu] %llu ms t%u %s pc=%08X a0=%08X a1=%08X a2=%08X a3=%08X", rotulo,
                       (unsigned long long)ev.seq, (unsigned long long)ev.ms, (unsigned)ev.thread_id, ev.name, ev.pc,
                       ev.a0, ev.a1, ev.a2, ev.a3);
    };
    xsdk_log_write("stadium360: último evento de cada thread:");
    for (int t = 0; t < 64; t++) if (por_thread[t].tem) escrever("thread", por_thread[t].ev);
    xsdk_log_write("stadium360: último de cada evento da runtime:");
    for (int k = 0; k < n_eventos; k++) if (por_evento[k].tem) escrever("runtime", por_evento[k].ev);
    xsdk_log_write("stadium360: 80 eventos mais recentes fora da rotina do VI/áudio, do mais novo:");
    for (const auto& ev : recentes) escrever("recente", ev);
    xsdk_log_write("stadium360: fim do despejo");
}

// Rede de proteção contra a trava do boot (16/12): às vezes o escalonador do jogo (thread 3, fila 0x800A6CD0) perde um
// aviso de fim de SP (0x64) e passa a crer para sempre que o RSP está ocupado; nenhuma tarefa sai mais e o jogo para.
// Sinal: a tarefa corrente dele (D_800A62E0.unk_A14, em 0x800A6CF4) parada no mesmo valor, nenhum fim de SP na runtime
// por mais de ~2 s e nenhuma tarefa pendente. Aí o aviso é reenviado. Com tarefa corrente nula, nunca (o tratador do
// 0x64 a usa sem checar).
void proteger_escalonador() {
    static uint32_t a14_antes = 0;
    static uint64_t sp_antes = 0;
    static int iguais = 0;
    static unsigned resgates = 0;
    uint8_t* r = g_stadium_rdram_diag;
    if (r == nullptr) {
        return;
    }
    const uint32_t p = 0x000A6CF4u;
    const uint32_t a14 = (uint32_t)r[p] << 24 | (uint32_t)r[p + 1] << 16 | (uint32_t)r[p + 2] << 8 | r[p + 3];
    const uint64_t sp = ultramodern_sp_complete_count();
    if (a14 != 0 && a14 == a14_antes && sp == sp_antes && ultramodern_diag_sp_task_queue() == 0) {
        if (++iguais >= 2) {
            iguais = 0;
            resgates++;
            ultramodern_diag_enviar_externo(0x800A6CD0u, 0x64u);
            xsdk_log_write("stadium360: RESGATE %u: escalonador preso na tarefa %08X sem fim de SP; aviso 0x64 reenviado",
                           resgates, a14);
        }
    } else {
        iguais = 0;
    }
    a14_antes = a14;
    sp_antes = sp;
}

// Chamado pela runtime a cada ~1 ms na thread principal: cuida dos eventos do SDL (controle entrando e saindo).
void update_gfx(void*) {
    static uint32_t chamadas = 0;
    if ((chamadas % 20000) == 0) {
        registrar_memoria("a cada ~20 s");
    }
    if ((chamadas % 1000) == 0) {
        proteger_escalonador();
    }
    sondar_aneis();
    if ((chamadas % 10000) == 5000) {
        audio_relatorio();
    }
    if ((chamadas++ % 2000) == 0) {
        vigiar_quadros();
    }
#ifdef STADIUM360_GUARDA_MALLOC
    static uint32_t passos = 0;
    if ((++passos % 20) == 0) {
        guarda_varrer();
    }
#endif
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_EVENT_GAMEPAD_ADDED || ev.type == SDL_EVENT_GAMEPAD_REMOVED) {
            abrir_pads();
        }
    }
}

void message_box(const char* msg) {
    xsdk_log_write("stadium360: ERRO: %s", msg);
}

std::string nome_da_thread(const OSThread* t) {
    return "N64 " + std::to_string(t->id);
}

// ---- Falha de CPU no console ---------------------------------------------------------------------------------------
// No 360 de verdade o jogo caía com "Fatal Crash" logo na abertura, e o log só parava (17/12). O kernel chama um
// tratador posto com RtlSetVectoredExceptionHandler (0x36D) na própria thread que falhou; o layout do registro e do
// contexto é o medido pelo xsdk (docs/HARDWARE.md, "How the kernel hands a title its faults"). Aqui ele grava o
// endereço, os registradores e a pilha no log e encerra o título. O Xenia não chama isto.
uint32_t falha_palavra(uint32_t a) { return *(volatile const uint32_t*)a; }

bool falha_na_pilha(uint32_t a, uint32_t n) {
    uint32_t pcr;
    __asm__("mr %0, 13" : "=r"(pcr));
    const uint32_t alto = falha_palavra(pcr + 0x70);
    const uint32_t baixo = falha_palavra(pcr + 0x74);
    return a >= baixo && a < alto && n <= alto - a;
}

uint32_t g_falha_dentro = 0;
uint32_t g_paginas_sob_demanda = 0;

// Acesso a página só reservada da memória do N64: ocupa a página (zerada) e deixa a instrução rodar de novo.
bool ocupar_sob_demanda(uint32_t reg) {
    if (falha_palavra(reg) != 0xC0000005u || g_xsdk_rdram_base == nullptr || falha_palavra(reg + 16) < 2) {
        return false;
    }
    const uint32_t base = (uint32_t)(uintptr_t)g_xsdk_rdram_base;
    const uint32_t alvo = falha_palavra(reg + 24);
    if (alvo < base || alvo - base >= (uint32_t)recomp::allocation_size) {
        return false;
    }
    const uint32_t passo = g_xsdk_rdram_paginas ? 0x10000u : 0x1000u;
    void* p = (void*)(uintptr_t)(alvo & ~(passo - 1));
    uint32_t n = passo;
    if (NtAllocateVirtualMemory(&p, &n, MEM_COMMIT | g_xsdk_rdram_paginas, PAGE_READWRITE, 0) < 0) {
        return false;
    }
    std::memset(p, 0, n);
    if (++g_paginas_sob_demanda <= 64) {
        xsdk_log_write("stadium360: página do N64 0x%08X ocupada sob demanda (%s em %08X, instrução %08X)",
                       (unsigned)(0x80000000u + ((uint32_t)(uintptr_t)p - base)),
                       falha_palavra(reg + 20) ? "escrita" : "leitura", (unsigned)alvo, (unsigned)falha_palavra(reg + 12));
    }
    return true;
}

int32_t tratar_falha(uint32_t primeiro, uint32_t segundo, uint32_t, uint32_t) {
    if (__atomic_exchange_n(&g_falha_dentro, 1, __ATOMIC_ACQUIRE)) {
        return 0;
    }
    uint32_t reg = 0, ctx = 0;
    if (falha_na_pilha(primeiro, 8) && falha_na_pilha(falha_palavra(primeiro), 0x50) &&
        falha_na_pilha(falha_palavra(primeiro + 4), 4)) {
        reg = falha_palavra(primeiro);
        ctx = falha_palavra(primeiro + 4);
    } else if (falha_na_pilha(primeiro, 0x50) && falha_na_pilha(segundo, 4)) {
        reg = primeiro;
        ctx = segundo;
    }
    if (reg != 0 && ocupar_sob_demanda(reg)) {
        __atomic_store_n(&g_falha_dentro, 0, __ATOMIC_RELEASE);
        return -1;
    }
    xsdk_log_write("stadium360: FALHA DE CPU na thread de hardware %u (argumentos %08X %08X)",
                   (unsigned)xsdk_thread_hardware_thread(), (unsigned)primeiro, (unsigned)segundo);
    if (reg != 0) {
        xsdk_log_write("stadium360: FALHA código %08X no endereço %08X, parâmetros %08X %08X %08X",
                       (unsigned)falha_palavra(reg), (unsigned)falha_palavra(reg + 12), (unsigned)falha_palavra(reg + 20),
                       (unsigned)falha_palavra(reg + 24), (unsigned)falha_palavra(reg + 28));
        const uint32_t iar = falha_palavra(ctx + 8), lr = falha_palavra(ctx + 12);
        auto r = [ctx](int i) { return falha_palavra(ctx + 0x18 + 8 * i + 4); };
        xsdk_log_write("stadium360: FALHA IAR %08X LR %08X CTR %08X r1 %08X", (unsigned)iar, (unsigned)lr,
                       (unsigned)falha_palavra(ctx + 0x14), (unsigned)r(1));
        for (int i = 0; i < 32; i += 8) {
            xsdk_log_write("stadium360: FALHA r%d-r%d %08X %08X %08X %08X %08X %08X %08X %08X", i, i + 7,
                           (unsigned)r(i), (unsigned)r(i + 1), (unsigned)r(i + 2), (unsigned)r(i + 3),
                           (unsigned)r(i + 4), (unsigned)r(i + 5), (unsigned)r(i + 6), (unsigned)r(i + 7));
        }
        uint32_t quadro = r(1);
        for (int i = 0; i < 32 && falha_na_pilha(quadro, 8); i++) {
            const uint32_t prox = falha_palavra(quadro);
            if (!falha_na_pilha(prox, 8) || prox <= quadro) {
                break;
            }
            xsdk_log_write("stadium360: FALHA pilha %d: retorno %08X", i, (unsigned)falha_palavra(prox + 4));
            quadro = prox;
        }
    } else {
        xsdk_log_write("stadium360: FALHA sem registro legível");
    }
    xsdk_log_write("stadium360: encerrando o título depois da falha");
    XamLoaderTerminateTitle();
    return 0;
}

void instalar_tratador_de_falha() {
    HANDLE kernel = 0;
    void* set = nullptr;
    if (XexGetModuleHandle("xboxkrnl.exe", &kernel) != 0 || XexGetProcedureAddress(kernel, 0x36D, &set) < 0 ||
        set == nullptr) {
        xsdk_log_write("stadium360: sem RtlSetVectoredExceptionHandler; falhas não serão registradas");
        return;
    }
    const uint32_t f = (uint32_t)(uintptr_t)&tratar_falha;
    const uint32_t res = reinterpret_cast<uint32_t (*)(uint32_t, uint32_t)>(set)(f, f);
    xsdk_log_write("stadium360: tratador de falhas instalado (%08X)", (unsigned)res);
}

}  // namespace

int main(int, char**) {
    xsdk_log_write("stadium360: início");
    instalar_tratador_de_falha();
#ifdef STADIUM360_GUARDA_MALLOC
    xsdk_log_write("stadium360: GUARDA de malloc ligada (diagnóstico)");
#endif
    registrar_memoria("início");

    // A thread de áudio do SDL vai para a thread de hardware 4, onde o kernel chama o áudio a cada 5,33 ms; sem a dica,
    // ela ficava na 0 com o jogo (ver set_native_thread_name em ultramodern/threads.cpp, 17/12).
    if (FILE* f = std::fopen("cache:\\stadium360_um_nucleo", "rb")) {
        std::fclose(f);
    } else {
        SDL_SetHint(SDL_HINT_AUDIO_XSDK_HARDWARE_THREAD, "4");
    }
    if (!SDL_Init(SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) {
        xsdk_log_write("stadium360: SDL_Init falhou: %s", SDL_GetError());
    }
    audio_abrir();
    abrir_pads();

    recomp::register_config_path(std::filesystem::path("game:\\"));
    // Saves em game:\saves; se game:\ for só leitura (o Xenia), em cache:\saves.
    if (FILE* teste = std::fopen("game:\\stadium360.gravavel", "wb")) {
        std::fclose(teste);
        std::remove("game:\\stadium360.gravavel");
        xsdk_log_write("stadium360: saves em game:\\saves");
    } else {
        recomp::set_save_root(std::filesystem::path("cache:\\"));
        xsdk_log_write("stadium360: game:\\ é só leitura; saves em cache:\\saves");
    }

    recomp::GameEntry jogo{};
    jogo.rom_hash = 0x6E46EACF8F27011DULL;  // XXH3_64 da ROM US v1.0 (tools/compute_rom_hash do PC)
    jogo.internal_name = "POKEMON STADIUM";
    jogo.game_id = u8"pokestadium.us.1.0";
    jogo.mod_game_id = "";
    jogo.save_type = recomp::SaveType::Flashram;  // FlashRAM de 1 Mbit
    jogo.is_enabled = true;
    jogo.has_compressed_code = false;
    jogo.entrypoint_address = get_entrypoint_address();
    jogo.entrypoint = recomp_entrypoint;
    // gExpansionRAMStart (0x80068B90) = 1: o caminho de 6 MB do Util_InitMainPools, que o hardware de verdade liga
    // por um efeito colateral que a HLE não tem (main.cpp do PC). No 360 a palavra vai na ordem do N64.
    jogo.on_init_callback = [](uint8_t* rdram, recomp_context*) {
        constexpr uint32_t paddr = 0x00068B90u;
        rdram[paddr + 0] = 0;
        rdram[paddr + 1] = 0;
        rdram[paddr + 2] = 0;
        rdram[paddr + 3] = 1;
        xsdk_log_write("stadium360: gExpansionRAMStart = 1");
        g_stadium_rdram_diag = rdram;
        if (FILE* f = std::fopen("cache:\\stadium360_perder_sp", "rb")) {  // teste da rede de proteção
            std::fclose(f);
            g_stadium_perder_sp_em = 2000;
            xsdk_log_write("stadium360: TESTE: o fim de SP 2000 não será avisado");
        }
    };
    recomp::register_game(jogo);
    registrar_overlays();
    pokestadium::rsp::register_pre_task_hooks();

    // Proteção de áudio do port de PC (main.cpp do PokemonStadiumRecomp): quando o jogo libera o banco de som
    // (main_pool_pop_state, p.ex. ao sair do fragmento 36), silencia as vozes que ainda apontam para ele. Sem isto a
    // voz continua tocando memória liberada; suspeita do acorde preso a partir de ~30 s (16/12). Offsets copiados de lá.
    {
        librecomp::audio_uaf::VoiceLayout layout{};
        layout.n_syn_var_vaddr               = 0x80078584u;
        layout.alloc_list_offset             = 0x0Cu;
        layout.lame_list_offset              = 0x14u;
        layout.voice_em_motion_offset        = 0x84u;
        layout.voice_dc_table_offset         = 0x20u;
        layout.voice_em_motion_stopped_value = 0u;
        layout.max_voice_count               = 64u;
        layout.voice_dc_state_offset         = 0x0Cu;
        layout.voice_dc_sample_offset        = 0x30u;
        layout.voice_dc_lastsam_offset       = 0x34u;
        layout.voice_dc_first_offset         = 0x38u;
        librecomp::audio_uaf::register_voice_layout(layout);

        librecomp::audio_uaf::SecondaryVoiceTableLayout sec{};
        sec.count_vaddr          = 0x800FC7CCu;
        sec.array_ptr_vaddr      = 0x800FC7D0u;
        sec.voice_size           = 0x150u;
        sec.max_voice_count      = 64u;
        sec.chain_step_count     = 2u;
        sec.chain_offsets[0]     = 0x90u;
        sec.chain_offsets[1]     = 0x2Cu;
        sec.silence_field_offset = 0x38u;
        sec.silence_value        = 0u;
        librecomp::audio_uaf::register_secondary_voice_table(sec);
        xsdk_log_write("stadium360: proteção de áudio registrada");
    }

    std::u8string id = jogo.game_id;
    if (!recomp::load_stored_rom(id)) {
        xsdk_log_write("stadium360: a ROM game:\\pokestadium.us.1.0.z64 não abriu ou não é a US v1.0");
    } else {
        xsdk_log_write("stadium360: ROM ok");
        // Tradução PT-BR da Nintendo BR (Joelson Kamppello, v1.0, 2011): o patch IPS deles ao lado do .xex, aplicado à
        // ROM em memória (a do usuário fica intacta). Usa ä/ö no lugar de ã/õ, que as fontes abaixo desenham com til.
        if (FILE* f = std::fopen("game:\\stadium360_ptbr.ips", "rb")) {
            std::fseek(f, 0, SEEK_END);
            const long tamanho = std::ftell(f);
            std::fseek(f, 0, SEEK_SET);
            std::vector<uint8_t> ips(tamanho > 0 ? (size_t)tamanho : 0);
            const bool lido = tamanho > 8 && std::fread(ips.data(), 1, ips.size(), f) == ips.size();
            std::fclose(f);
            const size_t registros = lido ? recomp::rom_set_ips(ips.data(), ips.size()) : 0;
            xsdk_log_write("stadium360: tradução PT-BR (Nintendo BR): %u registros do IPS aplicados", (unsigned)registros);
        }
        // Tradução PT-BR: pacotes refeitos ao lado do .xex (ferramentas/textos_pacote.py e fonte_ptbr.py). Vão para
        // depois do fim da ROM, e a carga dos originais passa a ler estes (extras.c).
        struct { const char* arquivo; uint32_t original; const char* oque; } pacotes[] = {
            { "game:\\stadium360_ptbr.bin", 0x00783760u, "textos" },
            { "game:\\stadium360_ptbr_fontes.bin", 0x003BA190u, "fontes" },
        };
        for (const auto& p : pacotes) {
            FILE* f = std::fopen(p.arquivo, "rb");
            if (f == nullptr) {
                continue;
            }
            std::fseek(f, 0, SEEK_END);
            const long tamanho = std::ftell(f);
            std::fseek(f, 0, SEEK_SET);
            std::vector<uint8_t> pacote(tamanho > 0 ? (size_t)tamanho : 0);
            const bool lido = tamanho > 16 && std::fread(pacote.data(), 1, pacote.size(), f) == pacote.size();
            std::fclose(f);
            if (!lido) {
                xsdk_log_write("stadium360: %s não pôde ser lido; %s originais", p.arquivo, p.oque);
                continue;
            }
            const uint32_t onde = recomp::rom_append(pacote.data(), pacote.size());
            stadium_redirecionar_pacote(p.original, onde, (uint32_t)pacote.size());
            xsdk_log_write("stadium360: %s em PT-BR (%u bytes) na ROM em 0x%08X", p.oque, (unsigned)pacote.size(),
                           (unsigned)onde);
        }
    }

    // Como no PC: dar ao VI um momento para instalar o modo de vídeo de mentira antes de o jogo começar.
    std::thread([id]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        recomp::start_game(id);
        xsdk_log_write("stadium360: start_game");
    }).detach();

    recomp::rsp::callbacks_t rsp_callbacks{.get_rsp_microcode = microcodigo};
    ultramodern::renderer::callbacks_t renderer_callbacks{.create_render_context = stadium360::create_render_context};
    ultramodern::audio_callbacks_t audio_callbacks{
        .queue_samples = queue_samples,
        .get_frames_remaining = get_frames_remaining,
        .set_frequency = set_frequency,
    };
    ultramodern::input::callbacks_t input_callbacks{
        .poll_input = poll_input,
        .get_input = get_input,
        .set_rumble = set_rumble,
        .get_connected_device_info = get_connected_device_info,
    };
    ultramodern::gfx_callbacks_t gfx_callbacks{
        .create_gfx = create_gfx,
        .create_window = create_window,
        .update_gfx = update_gfx,
    };
    ultramodern::events::callbacks_t events_callbacks{.vi_callback = [] { pkmnstadium::dbg::g_frame_count++; }};
    ultramodern::error_handling::callbacks_t error_callbacks{.message_box = message_box};
    ultramodern::threads::callbacks_t threads_callbacks{.get_game_thread_name = nome_da_thread};

    recomp::Version versao{};
    versao.major = 0;
    versao.minor = 1;
    versao.patch = 0;

    recomp::start(versao, {}, rsp_callbacks, renderer_callbacks, audio_callbacks, input_callbacks, gfx_callbacks,
                  events_callbacks, error_callbacks, threads_callbacks);

    xsdk_log_write("stadium360: fim");
    SDL_Quit();
    return 0;
}
