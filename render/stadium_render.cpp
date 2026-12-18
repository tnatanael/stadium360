#include <atomic>
// stadium360: o RendererContext da runtime (ultramodern) sobre o Fast3D do libultraship-xenon com o backend gfx_xsdk.
//
// A runtime chama tudo da thread de vídeo (events.cpp: create_render_context, send_dl, update_screen, shutdown).
// Cada tarefa gráfica do jogo (OSTask M_GFXTASK) traz em data_ptr o endereço N64 da display list F3DEX2; o Fast3D a
// interpreta direto da rdram, que no 360 está na ordem do N64. O quadro abre na primeira display list depois de uma
// apresentação e fecha (EndFrame, que apresenta) quando o VI pede para atualizar a tela.

#include <cstdint>
#include <cstdio>
#include <memory>
#include <unordered_map>
#include <vector>

#include "ultramodern/renderer_context.hpp"
#include "ultramodern/ultra64.h"

#include "graphic/Fast3D/interpreter.h"
#include "graphic/Fast3D/backends/gfx_xsdk.h"
#include "graphic/Fast3D/backends/gfx_xsdk_window.h"
#include "xsdk/log.h"

namespace Fast {
void GfxSetInstance(std::shared_ptr<Interpreter> gfx);
void Stadium360SetRdram(uint8_t* rdram);
} // namespace Fast

// Quadros apresentados até agora; o vigia do main360.cpp acusa quando param.
std::atomic<uint32_t> g_stadium_quadros{0};

namespace stadium360 {

// Tela 16:9 (1280x720): o Fast3D encolhe o X de tudo para a proporção 4:3 do jogo (AdjXForAspectRatio), então o 2D
// fica no centro na proporção certa e o 3D mostra mais dos lados. game:\stadium360_4x3 volta ao 4:3 com faixas pretas
// (960x720 no meio). Pedido do dono, 17/12.
uint32_t kLargura = 1280;
constexpr uint32_t kAltura = 720;

class RenderContextFast3D final : public ultramodern::renderer::RendererContext {
  public:
    RenderContextFast3D(uint8_t* rdram) : mRdram(rdram) {
        Fast::Stadium360SetRdram(rdram);
        mWindow = new Fast::GfxWindowBackendXsdk();
        mRapi = new Fast::GfxRenderingAPIXsdk(mWindow);
        mInterp = std::make_shared<Fast::Interpreter>();
        Fast::GfxSetInstance(mInterp);
        // O jogo é 4:3: desenha em 960x720 no meio da tela de 1280x720 (faixas pretas dos lados). Em 16:9 o 3D ocupava
        // a tela toda e o 2D (fundos, textos) ficava no centro, desencontrado.
        if (FILE* f = std::fopen("game:\\stadium360_4x3", "rb")) {
            std::fclose(f);
            kLargura = 960;
        }
        xsdk_log_write("stadium360: tela %ux%u (%s)", (unsigned)kLargura, (unsigned)kAltura,
                       kLargura == 1280 ? "16:9" : "4:3");
        mInterp->Init(mWindow, mRapi, "Pokemon Stadium", true, kLargura, kAltura, 0, 0);
        // Desenho direto na tela é o padrão; o arquivo cache:\\stadium360_fb volta ao framebuffer à parte (que, sem o
        // ImGui, ninguém copia para a tela). O teste A/B de 16/12 mostrou que a queda no malloc não vem daqui.
        if (FILE* f = std::fopen("cache:\\stadium360_fb", "rb")) {
            std::fclose(f);
            mDesenhoDireto = false;
        }
        xsdk_log_write("stadium360: desenho direto na tela: %s", mDesenhoDireto ? "sim" : "não");
        setup_result = ultramodern::renderer::SetupResult::Success;
        chosen_api = ultramodern::renderer::GraphicsApi::Auto;
        xsdk_log_write("stadium360: Fast3D pronto");
    }

    ~RenderContextFast3D() override = default;

    bool valid() override { return true; }

    bool update_config(const ultramodern::renderer::GraphicsConfig&, const ultramodern::renderer::GraphicsConfig&) override {
        return false;
    }

    void enable_instant_present() override {}

    void send_dl(const OSTask* task) override {
        const uint32_t dl = (uint32_t)task->t.data_ptr;
        if (!mFrameOpen) {
            // Sem o ImGui, ninguém define a área de jogo, e o interpretador desenharia num framebuffer à parte que
            // só o ImGui copia para a tela (ficava tudo preto). Com a área = tela inteira, ele desenha direto na tela.
            if (mDesenhoDireto) {
                mInterp->mGameWindowViewport = {(int16_t)((1280 - kLargura) / 2), 0, kLargura, kAltura};
            }
            // Resolução nativa do quadro = a do vídeo do N64: o título é 320x240, os menus 640x480 (VI de 640 de
            // largura, entrelaçado). Com 320 fixo, o Fast3D dobrava as coordenadas dos menus (imagem ampliada e
            // cortada, 16/12).
            if (const auto* vi = ultramodern::renderer::get_vi_regs()) {
                const unsigned largura = vi->VI_WIDTH_REG & 0xFFFu;
                if (largura == 320 || largura == 640) {
                    mInterp->mNativeDimensions.width = largura;
                    mInterp->mNativeDimensions.height = largura * 3 / 4;
                }
            }
            mInterp->StartFrame();
            mFrameOpen = true;
        }
        // Diagnóstico: os números de display list em cache:\\despejo.txt viram cache:\\rdram_<n>.bin (8 MB da RAM do
        // N64 antes de interpretar) e cache:\\rdram_<n>.txt (endereço da lista), para decodificar no PC.
        if (!mDespejosLidos) {
            mDespejosLidos = true;
            if (FILE* f = std::fopen("cache:\\despejo.txt", "r")) {
                unsigned n;
                while (std::fscanf(f, "%u", &n) == 1) mDespejos.push_back(n);
                std::fclose(f);
            }
        }
        for (unsigned n : mDespejos) {
            if (n == mDisplayLists) {
                char nome[64];
                std::snprintf(nome, sizeof(nome), "cache:\\rdram_%u.bin", n);
                if (FILE* f = std::fopen(nome, "wb")) {
                    std::fwrite(mRdram, 1, 0x800000, f);
                    std::fclose(f);
                }
                std::snprintf(nome, sizeof(nome), "cache:\\rdram_%u.txt", n);
                if (FILE* f = std::fopen(nome, "w")) {
                    std::fprintf(f, "dl=0x%08X data_size=0x%X ucode=0x%08X ucode_data=0x%08X\n", dl,
                                 (unsigned)task->t.data_size, (unsigned)task->t.ucode, (unsigned)task->t.ucode_data);
                    std::fclose(f);
                }
                xsdk_log_write("stadium360: despejei a RAM na display list %u (dl 0x%08X)", n, dl);
            }
        }
        mInterp->Run(reinterpret_cast<Gfx*>(mRdram + (dl & 0x00FFFFFFu)), mNoReplacements);
        mDisplayLists++;
    }

    void update_screen() override {
        // Diagnóstico: largura e escala do vídeo do N64 quando mudam (o título é 320; os menus parecem usar outra).
        if (const auto* vi = ultramodern::renderer::get_vi_regs()) {
            if (vi->VI_WIDTH_REG != mViLargura || vi->VI_X_SCALE_REG != mViEscalaX || vi->VI_Y_SCALE_REG != mViEscalaY) {
                mViLargura = vi->VI_WIDTH_REG;
                mViEscalaX = vi->VI_X_SCALE_REG;
                mViEscalaY = vi->VI_Y_SCALE_REG;
                xsdk_log_write("stadium360: VI no quadro %u: largura %u, escala X 0x%X, escala Y 0x%X, origem 0x%X, status 0x%X",
                               (unsigned)mFrames, mViLargura, mViEscalaX, mViEscalaY, vi->VI_ORIGIN_REG,
                               vi->VI_STATUS_REG);
            }
        }
        if (mFrameOpen) {
            mInterp->EndFrame();
            mFrameOpen = false;
            mFrames++;
            g_stadium_quadros.store((uint32_t)mFrames, std::memory_order_relaxed);
            if (mFrames == 1 || (mFrames % 600) == 0) {
                xsdk_log_write("stadium360: quadro %u (%u display lists até aqui)", (unsigned)mFrames,
                               (unsigned)mDisplayLists);
            }
        }
    }

    void shutdown() override {
        if (mFrameOpen) {
            mInterp->EndFrame();
            mFrameOpen = false;
        }
        mInterp->Destroy();
    }

    uint32_t get_display_framerate() const override { return 60; }
    float get_resolution_scale() const override { return 1.0f; }

  private:
    unsigned mViLargura = 0, mViEscalaX = 0, mViEscalaY = 0;
    uint8_t* mRdram;
    Fast::GfxWindowBackendXsdk* mWindow = nullptr;
    Fast::GfxRenderingAPIXsdk* mRapi = nullptr;
    std::shared_ptr<Fast::Interpreter> mInterp;
    std::unordered_map<Mtx*, MtxF> mNoReplacements;
    bool mFrameOpen = false;
    bool mDesenhoDireto = true;
    bool mDespejosLidos = false;
    std::vector<unsigned> mDespejos;
    uint32_t mFrames = 0;
    uint32_t mDisplayLists = 0;
};

std::unique_ptr<ultramodern::renderer::RendererContext> create_render_context(uint8_t* rdram,
                                                                              ultramodern::renderer::WindowHandle,
                                                                              bool) {
    return std::make_unique<RenderContextFast3D>(rdram);
}

} // namespace stadium360
