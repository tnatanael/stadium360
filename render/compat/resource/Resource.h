// stadium360: versão mínima do Resource.h do libultraship. O Pokémon Stadium não usa arquivos OTR: as texturas e as
// display lists vêm da rdram, então nenhum recurso é carregado (o gerenciador devolve nulo).
#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace Ship {
enum class Endianness { Little = 0, Big = 1, Native = 1 };

struct ResourceInitData {
    std::string Path;
    Endianness ByteOrder = Endianness::Native;
    uint32_t Type = 0;
    int32_t ResourceVersion = 0;
    uint64_t Id = 0;
    bool IsCustom = false;
    std::string Format;
};

class IResource {
  public:
    inline static const std::string gAltAssetPrefix = "alt/";
    IResource(std::shared_ptr<ResourceInitData> initData = nullptr) : mInitData(std::move(initData)) {}
    virtual ~IResource() = default;
    virtual void* GetRawPointer() = 0;
    virtual size_t GetPointerSize() = 0;
    bool IsDirty() { return mIsDirty; }
    void Dirty() { mIsDirty = true; }
    std::shared_ptr<ResourceInitData> GetInitData() { return mInitData; }

  private:
    std::shared_ptr<ResourceInitData> mInitData;
    bool mIsDirty = false;
};

template <class T> class Resource : public IResource {
  public:
    using IResource::IResource;
    virtual T* GetPointer() = 0;
    void* GetRawPointer() override { return static_cast<void*>(GetPointer()); }
};
} // namespace Ship
