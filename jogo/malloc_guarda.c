// stadium360 (diagnóstico, só com -DSTADIUM360_GUARDA_MALLOC=ON): malloc com guardas para achar quem corrompe o heap.
//
// Cada bloco pedido por malloc/calloc/realloc/memalign (ligados por -Wl,--wrap, o que pega também o operator new da
// libstdc++) ganha:
//   [cabeçalho de 32 bytes: marca, tamanho, 2 chamadores, elos da lista][dados][rodapé de 16 bytes de marca]
// Os blocos vivos ficam numa lista. free/realloc conferem o bloco; guarda_varrer() confere todos. Ao achar uma marca
// pisada, grava no log do título o bloco, o lado e os chamadores de quem o alocou, e encerra o título.
#include <sched.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "xsdk/log.h"

void* __real_malloc(size_t n);
void __real_free(void* p);
void* __real_memalign(size_t a, size_t n);
void* __real_realloc(void* p, size_t n);

#define MARCA_CAB 0xC0FFEE11u
#define MARCA_ROD 0xFEEDFACEu
#define CAB 32u
#define ROD 16u

typedef struct Bloco {
    uint32_t marca;
    uint32_t tamanho;
    uint32_t chamador0;
    uint32_t chamador1;
    struct Bloco* ant;
    struct Bloco* prox;
    uint32_t base_desloc;  // do início do pedaço real até o cabeçalho (memalign)
    uint32_t marca2;
} Bloco;

_Static_assert(sizeof(Bloco) == CAB, "cabeçalho de 32 bytes");

// Trava de giro atômica: a pthread estática do xsdk se inicializa alocando, e a primeira alocação (embrulhada) pedia a
// mesma trava: o título travava antes de abrir o log.
static volatile int g_trava_giro = 0;
static void travar(void) {
    while (__sync_lock_test_and_set(&g_trava_giro, 1)) {
        while (g_trava_giro) sched_yield();
    }
}
static void destravar(void) {
    __sync_lock_release(&g_trava_giro);
}
static Bloco* g_lista = NULL;
static uint32_t g_vivos = 0;
// Depois de achar uma marca pisada, o log (que aloca) não pode pedir a trava de novo: tudo passa direto.
static volatile int g_falhou = 0;

// A falha é anotada com a trava presa e relatada DEPOIS de soltá-la: escrever no log segurando a trava inverte a
// ordem com a trava do próprio log (outra thread dentro do log alocando) e trava as duas.
static struct {
    int houve;
    const void* bloco;
    uint32_t tamanho, chamador0, chamador1, visto;
    char lado[8];
    uint8_t depois[16];
} g_falha;

static void anotar(const Bloco* b, const char* lado, uint32_t visto) {
    if (g_falha.houve) return;
    g_falhou = 1;
    g_falha.houve = 1;
    g_falha.bloco = (const void*)(b + 1);
    g_falha.tamanho = b->tamanho;
    g_falha.chamador0 = b->chamador0;
    g_falha.chamador1 = b->chamador1;
    g_falha.visto = visto;
    strncpy(g_falha.lado, lado, sizeof(g_falha.lado) - 1);
    if (lado[0] == 'd') memcpy(g_falha.depois, (const uint8_t*)(b + 1) + b->tamanho, 16);
}

// Chamada sem a trava presa.
static void relatar_se_houve(void) {
    if (!g_falha.houve) return;
    const uint8_t* r = g_falha.depois;
    xsdk_log_write("GUARDA: marca %s pisada no bloco %p (%u bytes), alocado por %08X <- %08X; lido %08X", g_falha.lado,
                   g_falha.bloco, (unsigned)g_falha.tamanho, (unsigned)g_falha.chamador0, (unsigned)g_falha.chamador1,
                   (unsigned)g_falha.visto);
    xsdk_log_write("GUARDA: depois dos dados: %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X "
                   "%02X %02X", r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7], r[8], r[9], r[10], r[11], r[12], r[13],
                   r[14], r[15]);
    abort();
}

static int conferir(const Bloco* b) {
    if (b->marca != MARCA_CAB || b->marca2 != MARCA_CAB) {
        anotar(b, "antes", b->marca);
        return 0;
    }
    uint32_t r[ROD / 4];
    memcpy(r, (const uint8_t*)(b + 1) + b->tamanho, ROD);
    for (unsigned i = 0; i < ROD / 4; i++) {
        if (r[i] != MARCA_ROD) {
            anotar(b, "depois", r[i]);
            return 0;
        }
    }
    return 1;
}

static void* embrulhar(void* bruto, uint32_t desloc, size_t n, uint32_t c0, uint32_t c1) {
    Bloco* b = (Bloco*)((uint8_t*)bruto + desloc);
    b->marca = MARCA_CAB;
    b->marca2 = MARCA_CAB;
    b->tamanho = (uint32_t)n;
    b->chamador0 = c0;
    b->chamador1 = c1;
    b->base_desloc = desloc;
    const uint32_t rod = MARCA_ROD;
    for (unsigned i = 0; i < ROD / 4; i++) {
        memcpy((uint8_t*)(b + 1) + n + i * 4, &rod, 4);
    }
    travar();
    b->ant = NULL;
    b->prox = g_lista;
    if (g_lista) g_lista->ant = b;
    g_lista = b;
    g_vivos++;
    destravar();
    return b + 1;
}

static Bloco* desembrulhar(void* p) {
    Bloco* b = (Bloco*)p - 1;
    travar();
    conferir(b);
    if (b->ant) b->ant->prox = b->prox; else g_lista = b->prox;
    if (b->prox) b->prox->ant = b->ant;
    g_vivos--;
    destravar();
    relatar_se_houve();
    b->marca = 0xDEADDEADu;
    return b;
}

#define CHAMADORES \
    uint32_t c0 = (uint32_t)(uintptr_t)__builtin_return_address(0); \
    uint32_t c1 = (uint32_t)(uintptr_t)__builtin_extract_return_addr(__builtin_return_address(1));

void* __wrap_malloc(size_t n) {
    if (g_falhou) return __real_malloc(n);
    CHAMADORES
    void* bruto = __real_malloc(n + CAB + ROD);
    return bruto ? embrulhar(bruto, 0, n, c0, c1) : NULL;
}

void* __wrap_calloc(size_t a, size_t b) {
    if (g_falhou) { void* q = __real_malloc(a * b); if (q) memset(q, 0, a * b); return q; }
    CHAMADORES
    const size_t n = a * b;
    void* bruto = __real_malloc(n + CAB + ROD);
    if (!bruto) return NULL;
    void* p = embrulhar(bruto, 0, n, c0, c1);
    memset(p, 0, n);
    return p;
}

// Um ponteiro sem a marca pode ser de alocação interna da newlib (strdup, fopen...), que não passa pelo embrulho: só é
// corrupção se estiver na lista.
static int na_lista(const Bloco* alvo) {
    int achou = 0;
    travar();
    for (Bloco* b = g_lista; b; b = b->prox) {
        if (b == alvo) {
            achou = 1;
            break;
        }
    }
    destravar();
    return achou;
}

// Quarentena: o bloco liberado é preenchido com 0xDD e só volta ao heap depois de QUARENTENA outros. Escrita num
// bloco liberado (use-after-free) estraga o padrão, e a varredura acusa, com quem tinha alocado o bloco.
#define QUARENTENA 8192
static Bloco* g_quar[QUARENTENA];
static uint32_t g_quar_pos = 0;

static int padrao_intacto(const Bloco* b, uint32_t* desloc, uint8_t* visto) {
    const uint8_t* d = (const uint8_t*)(b + 1);
    for (uint32_t i = 0; i < b->tamanho; i++) {
        if (d[i] != 0xDD) {
            *desloc = i;
            *visto = d[i];
            return 0;
        }
    }
    return 1;
}

static struct {
    int houve;
    const void* bloco;
    uint32_t tamanho, chamador0, chamador1, desloc;
    uint8_t visto;
} g_uaf;

static void anotar_uaf(const Bloco* b, uint32_t desloc, uint8_t visto) {
    if (g_uaf.houve) return;
    g_falhou = 1;
    g_uaf.houve = 1;
    g_uaf.bloco = (const void*)(b + 1);
    g_uaf.tamanho = b->tamanho;
    g_uaf.chamador0 = b->chamador0;
    g_uaf.chamador1 = b->chamador1;
    g_uaf.desloc = desloc;
    g_uaf.visto = visto;
}

static void relatar_uaf_se_houve(void) {
    if (!g_uaf.houve) return;
    xsdk_log_write("GUARDA: escrita DEPOIS DE LIBERAR no bloco %p (%u bytes), alocado por %08X <- %08X: deslocamento %u "
                   "virou %02X", g_uaf.bloco, (unsigned)g_uaf.tamanho, (unsigned)g_uaf.chamador0,
                   (unsigned)g_uaf.chamador1, (unsigned)g_uaf.desloc, (unsigned)g_uaf.visto);
    abort();
}

static void quarentenar(Bloco* b) {
    memset(b + 1, 0xDD, b->tamanho);
    Bloco* sai = NULL;
    travar();
    sai = g_quar[g_quar_pos];
    g_quar[g_quar_pos] = b;
    g_quar_pos = (g_quar_pos + 1) % QUARENTENA;
    if (sai) {
        uint32_t desloc;
        uint8_t visto;
        if (!padrao_intacto(sai, &desloc, &visto)) anotar_uaf(sai, desloc, visto);
    }
    destravar();
    relatar_uaf_se_houve();
    if (sai) __real_free((uint8_t*)sai - sai->base_desloc);
}

void __wrap_free(void* p) {
    if (!p || g_falhou) return;
    Bloco* b = (Bloco*)p - 1;
    if (b->marca == 0xDEADDEADu && b->marca2 == MARCA_CAB) {
        // Liberação dupla: o bloco já passou por aqui (e ainda não foi reaproveitado).
        g_falhou = 1;
        xsdk_log_write("GUARDA: liberação dupla do bloco %p (%u bytes), alocado por %08X <- %08X, liberado de novo "
                       "por %08X <- %08X", p, (unsigned)b->tamanho, (unsigned)b->chamador0, (unsigned)b->chamador1,
                       (unsigned)(uintptr_t)__builtin_return_address(0),
                       (unsigned)(uintptr_t)__builtin_extract_return_addr(__builtin_return_address(1)));
        abort();
    }
    if ((b->marca != MARCA_CAB || b->marca2 != MARCA_CAB) && !na_lista(b)) {
        __real_free(p);
        return;
    }
    b = desembrulhar(p);
    quarentenar(b);
}

void* __wrap_realloc(void* p, size_t n) {
    CHAMADORES
    if (!p) {
        void* bruto = __real_malloc(n + CAB + ROD);
        return bruto ? embrulhar(bruto, 0, n, c0, c1) : NULL;
    }
    if (n == 0) {
        __wrap_free(p);
        return NULL;
    }
    void* bruto = __real_malloc(n + CAB + ROD);
    if (!bruto) return NULL;
    void* q = embrulhar(bruto, 0, n, c0, c1);
    Bloco* velho = (Bloco*)p - 1;
    if ((velho->marca != MARCA_CAB || velho->marca2 != MARCA_CAB) && !na_lista(velho)) {
        // Bloco da newlib sem embrulho: não se sabe o tamanho; o realloc real resolve.
        __wrap_free(q);
        return __real_realloc(p, n);
    }
    memcpy(q, p, velho->tamanho < n ? velho->tamanho : n);
    __wrap_free(p);
    return q;
}

void* __wrap_memalign(size_t a, size_t n) {
    CHAMADORES
    if (a < 16) a = 16;
    // Pede a mais para caber o cabeçalho antes do endereço alinhado.
    void* bruto = __real_malloc(n + CAB + ROD + a);
    if (!bruto) return NULL;
    uintptr_t dados = ((uintptr_t)bruto + CAB + a - 1) & ~(uintptr_t)(a - 1);
    return embrulhar(bruto, (uint32_t)(dados - CAB - (uintptr_t)bruto), n, c0, c1);
}

void* __wrap_aligned_alloc(size_t a, size_t n) {
    return __wrap_memalign(a, n);
}

int __wrap_posix_memalign(void** saida, size_t a, size_t n) {
    void* p = __wrap_memalign(a, n);
    if (!p) return 12;  // ENOMEM
    *saida = p;
    return 0;
}

// Confere todos os blocos vivos; chamada periodicamente pelo main.
void guarda_varrer(void) {
    travar();
    uint32_t n = 0;
    for (Bloco* b = g_lista; b; b = b->prox) {
        conferir(b);
        n++;
    }
    for (uint32_t i = 0; i < QUARENTENA; i++) {
        const Bloco* q = g_quar[i];
        uint32_t desloc;
        uint8_t visto;
        if (q && !padrao_intacto(q, &desloc, &visto)) {
            anotar_uaf(q, desloc, visto);
            break;
        }
    }
    destravar();
    relatar_se_houve();
    relatar_uaf_se_houve();
    // O log aloca: só depois de soltar a trava (com ela presa, a alocação do log travava a thread em si mesma).
    static uint32_t vezes = 0;
    if ((++vezes % 500) == 1) {
        xsdk_log_write("GUARDA: %u blocos vivos conferidos", (unsigned)n);
    }
}
