#include "Falcon/Plugin/WasmGenerators.h"

#include "Falcon/Plugin/WasmPlugin.h"

#include <utility>

WasmGenerators::WasmGenerators(Factory factory) : mFactory(std::move(factory)) {}

WasmGenerators::~WasmGenerators() = default;

bool WasmGenerators::run(uint32_t handler, const FalconChunkRequest &request, uint16_t *blocks, uint8_t *biomes) {
    std::unique_ptr<WasmPlugin> instance;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        if (!mIdle.empty()) {
            instance = std::move(mIdle.back());
            mIdle.pop_back();
        }
    }
    if (instance == nullptr)
        instance = mFactory();
    if (instance == nullptr)
        return false;

    const bool made = instance->generateChunk(handler, request, blocks, biomes);
    // a trapped instance may hold broken invariants: the next chunk gets a fresh one
    if (!instance->isFaulted()) {
        std::lock_guard<std::mutex> lock(mMutex);
        mIdle.push_back(std::move(instance));
    }
    return made;
}
