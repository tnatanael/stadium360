// stadium360: o Context do libultraship reduzido ao que o Fast3D chama. Não há arquivos OTR: o gerenciador de recursos
// não carrega nada, e o depurador gráfico nunca está ligado.
#pragma once
#include <memory>
#include <string>
#include <vector>
#include "resource/Resource.h"
#include "graphic/Fast3D/debug/GfxDebugger.h"

namespace Ship {
struct File {
    bool IsLoaded = false;
    std::shared_ptr<std::vector<char>> Buffer;
};

class ArchiveManager {
  public:
    std::shared_ptr<File> LoadFile(const std::string&) { return nullptr; }
};

class ResourceManager {
  public:
    std::shared_ptr<IResource> LoadResourceProcess(const std::string&) { return nullptr; }
    std::shared_ptr<IResource> LoadResourceProcess(const char*) { return nullptr; }
    bool OtrSignatureCheck(const char*) { return false; }
    ArchiveManager* GetArchiveManager() { return &mArchives; }

  private:
    ArchiveManager mArchives;
};

class Context {
  public:
    static std::shared_ptr<Context> GetInstance() {
        static std::shared_ptr<Context> instancia = std::make_shared<Context>();
        return instancia;
    }
    std::shared_ptr<ResourceManager> GetResourceManager() { return mResources; }
    std::shared_ptr<Fast::GfxDebugger> GetGfxDebugger() { return mDebugger; }

  private:
    std::shared_ptr<ResourceManager> mResources = std::make_shared<ResourceManager>();
    std::shared_ptr<Fast::GfxDebugger> mDebugger = std::make_shared<Fast::GfxDebugger>();
};
} // namespace Ship
