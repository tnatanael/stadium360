// stadium360: sem depurador gráfico (ImGui); nunca está depurando.
#pragma once
#include <vector>
#include "graphic/Fast3D/lus_gbi.h"
namespace Fast {
class GfxDebugger {
  public:
    void RequestDebugging() {}
    bool IsDebugging() const { return false; }
    bool IsDebuggingRequested() const { return false; }
    void DebugDisplayList(F3DGfx*) {}
    void ResumeGame() {}
    bool HasBreakPoint(const std::vector<const F3DGfx*>&) const { return false; }
    void SetBreakPoint(const std::vector<const F3DGfx*>&) {}
};
} // namespace Fast
