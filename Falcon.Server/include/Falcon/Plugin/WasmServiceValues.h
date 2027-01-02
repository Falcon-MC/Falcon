#pragma once

#include <falcon/falcon_api.h>
#include <wasm.h>

#include <cstdint>
#include <deque>
#include <string>
#include <vector>

class WasmPlugin;

// service values of a guest, copied: its memory moves when it grows, and a service can call it back
class WasmServiceValues {
public:
    // the variant service-value: a tag, then 8 bytes at offset 8
    static constexpr uint32_t GUEST_SIZE = 16;
    static constexpr uint32_t GUEST_ALIGNMENT = 8;

    // null, or what is wrong with them
    const char *read(WasmPlugin &plugin, uint32_t address, uint32_t count);

    const FalconServiceValue *data() const {
        return mValues.data();
    }

    uint32_t size() const {
        return (uint32_t) mValues.size();
    }

    // allocates what the values point to in the guest and writes count entries of GUEST_SIZE to out, for the caller to
    // place; an object becomes none
    static wasm_trap_t *lower(WasmPlugin &plugin, const FalconServiceValue *values, uint32_t count, uint8_t *out);

    // allocates and fills guest memory
    static wasm_trap_t *store(WasmPlugin &plugin, const void *data, size_t size, uint32_t alignment,
                              uint32_t &address);

private:
    const char *_copy(const uint8_t *memory, size_t memorySize, uint32_t address, uint64_t size, const void *&out);

    const char *_copyTexts(const uint8_t *memory, size_t memorySize, uint32_t address, uint32_t count,
                           const void *&out);

    std::vector<FalconServiceValue> mValues;
    // stable addresses; 8 byte words so that every element type is aligned
    std::deque<std::vector<uint64_t>> mBlocks;
    std::deque<std::vector<FalconServiceText>> mTexts;
    // lists may overlap in the guest: without a budget a small one could make the server copy gigabytes
    uint64_t mBudget = 0;
};
