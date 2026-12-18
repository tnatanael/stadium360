#include "gfx_xsdk_window.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <thread>
#include <vector>
#ifdef STADIUM360
#include <cstring>
#include <mutex>
#endif

#include "Context.h"
#include "gfx_xsdk.h"
#include "public/bridge/consolevariablebridge.h"
#include "window/Window.h"
#include "xsdk/gpu.h"
#include "xsdk/log.h"
#include "xsdk/present.h"
#include "xsdk/splash.h"
#include "xsdk/texture.h"

#ifdef STADIUM360
// L3/R3 no main360 pede uma captura marcada; o interpreter despeja os desenhos do quadro seguinte.
volatile int g_stadium_captura_pedida = 0;
extern volatile int g_stadium_despejar;
#endif

namespace Fast {
static constexpr uint32_t BUFFERS = 2;
static constexpr uint32_t SWAP_INTERVAL = 1;
static constexpr uint32_t REFRESH_RATE = 60;
// The Guide's first opening held a frame up 2.7 s (xsdk:docs/HARDWARE.md, "The Guide, milestone 37").
static constexpr uint32_t BEGIN_TIMEOUT_MS = 5000;

// The monotonic clock is the CPU's time base (xsdk:src/time.c:63-71).
static int64_t NowNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

// The frames game:\capture.txt names, whitespace apart, ascending; none without the file.
static std::vector<uint32_t> ReadCaptures(const char* path = "game:\\capture.txt") {
    std::vector<uint32_t> frames;
    FILE* file = std::fopen(path, "r");
    if (file == nullptr) {
        return frames;
    }
    unsigned frame;
    while (std::fscanf(file, "%u", &frame) == 1) {
        frames.push_back(frame);
    }
    std::fclose(file);
    std::sort(frames.begin(), frames.end());
    xsdk_log_write("gfx_xsdk: capturing %u frames named in %s", (unsigned)frames.size(), path);
    return frames;
}

// The frame resolved into a front buffer, which holds what B8G8R8A8 textures are resolved as (xsdk:src/gpu.c:617-620),
// read back once the GPU is done and written as a PPM.
static void Capture(volatile uint32_t* pixels, uint32_t width, uint32_t height, uint32_t frame,
                    const char* prefix = "game:\\") {
    const NTSTATUS waited = xsdk_gpu_wait(xsdk_gpu_fence(), 1000);
    XsdkTexture front;
    if (!NT_SUCCESS(waited) || !NT_SUCCESS(xsdk_texture_init(&front, XSDK_FORMAT_B8G8R8A8, width, height, 1, true))) {
        xsdk_log_write("gfx_xsdk: frame %u not captured", (unsigned)frame);
        return;
    }
    xsdk_texture_attach(&front, pixels);
    std::vector<uint8_t> bgra(width * height * 4);
    xsdk_texture_download_rows(&front, 0, 0, height, bgra.data(), width * 4);
    char path[64];
    std::snprintf(path, sizeof(path), "%scapture_%u.ppm", prefix, (unsigned)frame);
    FILE* file = std::fopen(path, "wb");
    if (file == nullptr) {
        xsdk_log_write("gfx_xsdk: %s not written", path);
        return;
    }
    std::fprintf(file, "P6\n%u %u\n255\n", (unsigned)width, (unsigned)height);
    std::vector<uint8_t> rgb(width * 3);
    for (uint32_t y = 0; y < height; y++) {
        for (uint32_t x = 0; x < width; x++) {
            const uint8_t* texel = &bgra[(y * width + x) * 4];
            rgb[x * 3] = texel[2];
            rgb[x * 3 + 1] = texel[1];
            rgb[x * 3 + 2] = texel[0];
        }
        std::fwrite(rgb.data(), 1, rgb.size(), file);
    }
    std::fclose(file);
    xsdk_log_write("gfx_xsdk: frame %u captured to %s", (unsigned)frame, path);
}

#ifdef STADIUM360
// Capturas durante o jogo no console (17/12, pedido do dono: "uma versão que vai tirando prints enquanto eu jogo").
// Liga com game:\stadium360_capturas (conteúdo "<intervalo em s> <máximo>", padrão 3 e 600): a cada intervalo o quadro
// apresentado vai para game:\capturas\<nº>_a_q<quadro>.ppm; L3 ou R3 (main360) marca: o quadro da hora vira _m_ e o
// seguinte, com os desenhos dele no log (interpreter.cpp, g_stadium_despejar), vira _d_. A leitura da tela (destilada
// pelo xsdk) é nesta thread; a conversão e a gravação, numa thread à parte, para não segurar o jogo.
namespace {
struct CapturaJogo {
    std::vector<uint8_t> bgra;
    uint32_t seq = 0, quadro = 0;
    char tipo = 'a';
    float segundos = 0, ms = 0;
};
std::mutex g_cap_trava;
std::vector<CapturaJogo*> g_cap_fila, g_cap_livres;
bool g_cap_ligado = false;
int64_t g_cap_intervalo_ns = 3000000000LL, g_cap_proxima_ns = 0, g_cap_inicio_ns = 0;
uint32_t g_cap_max = 600, g_cap_seq = 0, g_cap_puladas = 0;
char g_cap_pasta[48] = "game:\\capturas\\";

void GravadorDeCapturas(uint32_t largura, uint32_t altura) {
    std::vector<uint8_t> rgb(largura * altura * 3 + 32);
    for (;;) {
        CapturaJogo* c = nullptr;
        {
            std::lock_guard<std::mutex> t(g_cap_trava);
            if (!g_cap_fila.empty()) {
                c = g_cap_fila.front();
                g_cap_fila.erase(g_cap_fila.begin());
            }
        }
        if (c == nullptr) {
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
            continue;
        }
        const int cab = std::snprintf((char*)rgb.data(), 32, "P6\n%u %u\n255\n", (unsigned)largura, (unsigned)altura);
        uint8_t* d = rgb.data() + cab;
        const uint8_t* o = c->bgra.data();
        for (uint32_t i = 0, n = largura * altura; i < n; i++, o += 4, d += 3) {
            d[0] = o[2];
            d[1] = o[1];
            d[2] = o[0];
        }
        char caminho[96];
        std::snprintf(caminho, sizeof(caminho), "%s%05u_%c_q%u.ppm", g_cap_pasta, (unsigned)c->seq, c->tipo,
                      (unsigned)c->quadro);
        FILE* f = std::fopen(caminho, "wb");
        const size_t total = cab + (size_t)largura * altura * 3;
        const size_t gravado = f != nullptr ? std::fwrite(rgb.data(), 1, total, f) : 0;
        if (f != nullptr) {
            std::fclose(f);
        }
        xsdk_log_write("stadium360: captura %u (%s) do quadro %u aos %.1f s: leitura da tela %.1f ms, %s", (unsigned)c->seq,
                       c->tipo == 'a' ? "automática" : c->tipo == 'm' ? "MARCADA" : "marcada, com os desenhos",
                       (unsigned)c->quadro, c->segundos, c->ms, gravado == total ? caminho : "NÃO GRAVADA");
        std::lock_guard<std::mutex> t(g_cap_trava);
        g_cap_livres.push_back(c);
    }
}

void LigarCapturas(uint32_t largura, uint32_t altura) {
    FILE* f = std::fopen("game:\\stadium360_capturas", "r");
    if (f == nullptr) {
        return;
    }
    float intervalo = 4.0f;
    unsigned maximo = 600;
    if (std::fscanf(f, "%f %u", &intervalo, &maximo) < 1 || intervalo < 0.5f) {
        intervalo = 4.0f;
    }
    std::fclose(f);
    g_cap_intervalo_ns = (int64_t)(intervalo * 1e9f);
    g_cap_max = maximo;
    // A pasta é criada pelo PC (FTP); sem ela, as capturas vão para a pasta do jogo, e no Xenia (pasta do jogo só de
    // leitura) para o cache:\\.
    static const char* pastas[] = { "game:\\capturas\\", "game:\\cap_", "cache:\\cap_" };
    for (const char* pasta : pastas) {
        char teste[64];
        std::snprintf(teste, sizeof(teste), "%steste.tmp", pasta);
        if (FILE* t = std::fopen(teste, "wb")) {
            std::fclose(t);
            std::remove(teste);
            std::strcpy(g_cap_pasta, pasta);
            break;
        }
    }
    for (int i = 0; i < 3; i++) {
        CapturaJogo* c = new CapturaJogo();
        c->bgra.resize((size_t)largura * altura * 4);
        g_cap_livres.push_back(c);
    }
    g_cap_ligado = true;
    std::thread(GravadorDeCapturas, largura, altura).detach();
    xsdk_log_write("stadium360: capturas ligadas: a cada %.1f s, até %u, em %s (L3/R3 marca a tela)", intervalo, maximo,
                   g_cap_pasta);
}

void CapturarJogo(volatile uint32_t* pixels, uint32_t largura, uint32_t altura, uint32_t quadro, int64_t agora) {
    if (!g_cap_ligado) {
        return;
    }
    char tipo = 0;
    if (g_stadium_despejar == 3) {
        tipo = 'd';  // o quadro cujos desenhos foram ao log
        g_stadium_despejar = 0;
    } else if (g_stadium_captura_pedida) {
        g_stadium_captura_pedida = 0;
        tipo = 'm';
        if (g_stadium_despejar == 0) {
            g_stadium_despejar = 1;  // o próximo quadro despeja os desenhos e é capturado também
        }
    } else if (agora >= g_cap_proxima_ns && g_cap_seq < g_cap_max) {
        tipo = 'a';
    }
    if (tipo == 0) {
        return;
    }
    if (g_cap_inicio_ns == 0) {
        g_cap_inicio_ns = agora;
    }
    if (tipo == 'a') {
        g_cap_proxima_ns = agora + g_cap_intervalo_ns;
    }
    CapturaJogo* c = nullptr;
    {
        std::lock_guard<std::mutex> t(g_cap_trava);
        if (!g_cap_livres.empty()) {
            c = g_cap_livres.back();
            g_cap_livres.pop_back();
        }
    }
    if (c == nullptr) {
        if (g_cap_puladas++ < 20) {
            xsdk_log_write("stadium360: captura do quadro %u pulada (gravação atrasada)", (unsigned)quadro);
        }
        return;
    }
    const int64_t t0 = NowNs();
    XsdkTexture frente;
    if (!NT_SUCCESS(xsdk_gpu_wait(xsdk_gpu_fence(), 1000)) ||
        !NT_SUCCESS(xsdk_texture_init(&frente, XSDK_FORMAT_B8G8R8A8, largura, altura, 1, true))) {
        std::lock_guard<std::mutex> t(g_cap_trava);
        g_cap_livres.push_back(c);
        return;
    }
    xsdk_texture_attach(&frente, pixels);
    xsdk_texture_download_rows(&frente, 0, 0, altura, c->bgra.data(), largura * 4);
    c->seq = ++g_cap_seq;
    c->quadro = quadro;
    c->tipo = tipo;
    c->segundos = (float)((agora - g_cap_inicio_ns) / 1e9);
    c->ms = (float)((NowNs() - t0) / 1e6);
    std::lock_guard<std::mutex> t(g_cap_trava);
    g_cap_fila.push_back(c);
}
} // namespace
#endif

void GfxWindowBackendXsdk::Init(const char* gameName, const char* apiName, bool startFullScreen, uint32_t width,
                                uint32_t height, int32_t posX, int32_t posY) {
    mFullScreen = true;
    mWidth = 1280;
    mHeight = 720;
    NTSTATUS status = xsdk_gpu_open();
    if (!NT_SUCCESS(status)) {
        xsdk_log_write("gfx_xsdk: xsdk_gpu_open failed: 0x%08X", (unsigned)status);
    } else {
        mGpuOpen = true;
        // The logo stays up while the game starts, until the first frame (xsdk:include/xsdk/splash.h).
        status = xsdk_splash_begin();
        if (!NT_SUCCESS(status)) {
            xsdk_log_write("gfx_xsdk: xsdk_splash_begin failed: 0x%08X", (unsigned)status);
        }
        status = xsdk_present_open(XSDK_DISPLAY_720P, BUFFERS, SWAP_INTERVAL, &mWidth, &mHeight);
        if (!NT_SUCCESS(status)) {
            xsdk_log_write("gfx_xsdk: xsdk_present_open failed: 0x%08X", (unsigned)status);
            xsdk_splash_end();
        }
        mPresenting = NT_SUCCESS(status);
    }
    mFrameDueNs = NowNs();
    mCaptures = ReadCaptures();
#ifdef STADIUM360
    // stadium360: sem saída de vídeo (o Xenia não tem o controlador de tela que o xsdk usa), cada quadro vai para um
    // buffer próprio, e os quadros que cache:\capture.txt pede viram cache:\capture_<n>.ppm.
    if (!mPresenting) {
        mOffscreen = xsdk_gpu_alloc(xsdk_gpu_resolve_bytes(mWidth, mHeight));
        if (mOffscreen != nullptr) {
            mOffscreenAddress = xsdk_gpu_address(mOffscreen);
            mCaptures = ReadCaptures("cache:\\capture.txt");
            xsdk_log_write("gfx_xsdk: sem saída de vídeo; quadros num buffer fora da tela");
        }
    }
#endif
#ifdef STADIUM360
    LigarCapturas(mWidth, mHeight);
#endif
    // stadium360: sem ImGui (o menu do libultraship não existe neste port).
}

void GfxWindowBackendXsdk::Close() {
    mIsRunning = false;
}

void GfxWindowBackendXsdk::SetKeyboardCallbacks(bool (*onKeyDown)(int scancode), bool (*onKeyUp)(int scancode),
                                                void (*onAllKeysUp)()) {
    mOnKeyDown = onKeyDown;
    mOnKeyUp = onKeyUp;
}

void GfxWindowBackendXsdk::SetMouseCallbacks(bool (*onMouseButtonDown)(int btn), bool (*onMouseButtonUp)(int btn)) {
    mOnMouseButtonDown = onMouseButtonDown;
    mOnMouseButtonUp = onMouseButtonUp;
}

void GfxWindowBackendXsdk::SetFullscreenChangedCallback(void (*onFullscreenChanged)(bool is_now_fullscreen)) {
    mOnFullscreenChanged = onFullscreenChanged;
}

void GfxWindowBackendXsdk::SetFullscreen(bool fullscreen) {
}

void GfxWindowBackendXsdk::GetActiveWindowRefreshRate(uint32_t* refreshRate) {
    *refreshRate = REFRESH_RATE;
}

void GfxWindowBackendXsdk::SetCursorVisability(bool visability) {
}

void GfxWindowBackendXsdk::SetMousePos(int32_t posX, int32_t posY) {
}

void GfxWindowBackendXsdk::GetMousePos(int32_t* x, int32_t* y) {
    *x = 0;
    *y = 0;
}

void GfxWindowBackendXsdk::GetMouseDelta(int32_t* x, int32_t* y) {
    *x = 0;
    *y = 0;
}

void GfxWindowBackendXsdk::GetMouseWheel(float* x, float* y) {
    *x = 0.0f;
    *y = 0.0f;
}

bool GfxWindowBackendXsdk::GetMouseState(uint32_t btn) {
    return false;
}

void GfxWindowBackendXsdk::SetMouseCapture(bool capture) {
}

bool GfxWindowBackendXsdk::IsMouseCaptured() {
    return false;
}

void GfxWindowBackendXsdk::GetDimensions(uint32_t* width, uint32_t* height, int32_t* posX, int32_t* posY) {
    *width = mWidth;
    *height = mHeight;
    *posX = 0;
    *posY = 0;
}

void GfxWindowBackendXsdk::HandleEvents() {
    // stadium360: os eventos (controles) são do main, pelo SDL3; aqui não há nada a tratar.
}

// At the refresh rate or above, xsdk_present_begin paces each frame to vblank, as it waits for a buffer to come off
// screen; below it, frames are held here as well.
bool GfxWindowBackendXsdk::IsFrameReady() {
    const int64_t now = NowNs();
    if (mTargetFps <= 0 || (uint32_t)mTargetFps >= REFRESH_RATE) {
        mFrameDueNs = now;
        return true;
    }
    const int64_t periodNs = 1000000000LL / mTargetFps;
    if (mFrameDueNs > now) {
        std::this_thread::sleep_for(std::chrono::nanoseconds(mFrameDueNs - now));
    } else if (now - mFrameDueNs > periodNs) {
        // Too far behind to catch up: the frames from here are counted from now.
        mFrameDueNs = now;
    }
    mFrameDueNs += periodNs;
    return true;
}

void GfxWindowBackendXsdk::SwapBuffersBegin() {
    mPresented = false;
#ifdef STADIUM360
    if (!mPresenting && mOffscreen != nullptr) {
        if (mRenderer != nullptr) {
            mRenderer->KeepScreenForPresent();
        }
        xsdk_gpu_resolve(mOffscreenAddress, mWidth, mHeight, XSDK_CLEAR_ARGB);
        mPresented = true;
        mPresents++;
        if (!mCaptures.empty() && mCaptures.front() == mPresents) {
            mCaptures.erase(mCaptures.begin());
            Capture(mOffscreen, mWidth, mHeight, mPresents, "cache:\\");
        }
        CapturarJogo(mOffscreen, mWidth, mHeight, mPresents, NowNs());
        return;
    }
#endif
    if (!mPresenting) {
        return;
    }
    uint32_t address;
    const NTSTATUS status = xsdk_present_begin(&address, BEGIN_TIMEOUT_MS);
    if (!NT_SUCCESS(status)) {
        xsdk_log_write("gfx_xsdk: xsdk_present_begin failed: 0x%08X", (unsigned)status);
        return;
    }
#ifdef XSDK_FAST3D_NULL
    // Nothing draws: each frame clears to a blue a step brighter, so a title that stops shows a still screen.
    const uint32_t clear = 0xFF000000 | (mFrames++ & 0x7F) << 1;
#else
    // The screen gfx_xsdk drew, framebuffer 0, cleared for the next frame as GL clears (gfx_opengl.cpp:800).
    const uint32_t clear = XSDK_CLEAR_ARGB;
#endif
#ifdef STADIUM360
    if (mRenderer != nullptr) {
        mRenderer->KeepScreenForPresent();
    }
#endif
    xsdk_gpu_resolve(address, mWidth, mHeight, clear);
    xsdk_present_end();
    mPresented = true;
    mPresents++;
    if (!mCaptures.empty() && mCaptures.front() == mPresents) {
        mCaptures.erase(mCaptures.begin());
        Capture(xsdk_present_pixels(address), mWidth, mHeight, mPresents);
    }
#ifdef STADIUM360
    CapturarJogo(xsdk_present_pixels(address), mWidth, mHeight, mPresents, NowNs());
#endif
}

void GfxWindowBackendXsdk::SwapBuffersEnd() {
}

double GfxWindowBackendXsdk::GetTime() {
    return NowNs() / 1e9;
}

void GfxWindowBackendXsdk::SetTargetFPS(int fps) {
    mTargetFps = fps;
}

void GfxWindowBackendXsdk::SetMaxFrameLatency(int latency) {
}

const char* GfxWindowBackendXsdk::GetKeyName(int scancode) {
    return "";
}

bool GfxWindowBackendXsdk::CanDisableVsync() {
    return false;
}

bool GfxWindowBackendXsdk::IsRunning() {
    return mIsRunning;
}

void GfxWindowBackendXsdk::Destroy() {
    // What draws through the GPU goes before it closes: the backend's memory, then ImGui's, whose backend Gui::Init
    // started from Init above.
    if (mRenderer != nullptr) {
        mRenderer->Release();
    }
    if (mPresenting) {
        xsdk_present_close();
        mPresenting = false;
    }
    if (mGpuOpen) {
        const NTSTATUS status = xsdk_gpu_close();
        if (!NT_SUCCESS(status)) {
            xsdk_log_write("gfx_xsdk: xsdk_gpu_close failed: 0x%08X", (unsigned)status);
        }
        mGpuOpen = false;
    }
}

bool GfxWindowBackendXsdk::IsFullscreen() {
    return true;
}

void GfxWindowBackendXsdk::SetRenderer(GfxRenderingAPIXsdk* renderer) {
    mRenderer = renderer;
}

bool GfxWindowBackendXsdk::Presented() const {
    return mPresented;
}
} // namespace Fast
