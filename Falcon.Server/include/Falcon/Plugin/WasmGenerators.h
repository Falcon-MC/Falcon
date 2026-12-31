#pragma once

#include <falcon/falcon_api.h>
#include <wasmtime.h>

#include <functional>
#include <memory>
#include <mutex>
#include <vector>

class WasmPlugin;

// instances of a plugin's module that only make chunks, as many as threads ask at once: the plugin's own instance
// belongs to the main thread
class WasmGenerators {
public:
    // null when the module does not start
    using Factory = std::function<std::unique_ptr<WasmPlugin>()>;

    explicit WasmGenerators(Factory factory);

    ~WasmGenerators();

    // any thread
    bool run(uint32_t handler, const FalconChunkRequest &request, uint16_t *blocks, uint8_t *biomes);

private:
    Factory mFactory;
    std::mutex mMutex;
    std::vector<std::unique_ptr<WasmPlugin>> mIdle;
};
