#include "Falcon/Plugin/WasmServiceValues.h"

#include "Falcon/Plugin/PluginText.h"
#include "Falcon/Plugin/WasmPlugin.h"

#include <cstring>

namespace {
    const char *const OUT_OF_BOUNDS = "out of bounds service value";

    uint32_t elementSize(FalconServiceValueType type) {
        switch (type) {
            case FALCON_SERVICE_VALUE_INTS:
            case FALCON_SERVICE_VALUE_FLOATS:
                return 4;
            case FALCON_SERVICE_VALUE_LONGS:
            case FALCON_SERVICE_VALUE_DOUBLES:
            case FALCON_SERVICE_VALUE_TEXTS:
                return 8;
            default:
                return 1;
        }
    }

    uint32_t guestAlignment(FalconServiceValueType type) {
        return type == FALCON_SERVICE_VALUE_TEXTS ? 4 : elementSize(type);
    }

    wasm_trap_t *trapOf(const char *message) {
        return wasmtime_trap_new(message, std::strlen(message));
    }

    wasm_trap_t *storeTexts(WasmPlugin &plugin, const FalconServiceValue &value, uint32_t &address) {
        const auto *texts = static_cast<const FalconServiceText *>(value.data);
        std::vector<uint32_t> entries((size_t) value.count * 2);
        for (uint32_t index = 0; index < value.count; ++index) {
            entries[(size_t) index * 2 + 1] = texts[index].size;
            if (wasm_trap_t *trap = WasmServiceValues::store(plugin, texts[index].data, texts[index].size, 1,
                                                             entries[(size_t) index * 2]))
                return trap;
        }
        return WasmServiceValues::store(plugin, entries.data(), entries.size() * 4, 4, address);
    }
}

const char *WasmServiceValues::read(WasmPlugin &plugin, uint32_t address, uint32_t count) {
    size_t memorySize = 0;
    const uint8_t *memory = plugin.memoryData(memorySize);
    if ((uint64_t) address + (uint64_t) count * GUEST_SIZE > memorySize)
        return OUT_OF_BOUNDS;
    if (count > UINT8_MAX)
        return "too many service values";

    mBudget = memorySize;
    mValues.reserve(count);
    for (uint32_t index = 0; index < count; ++index) {
        const uint8_t *entry = memory + address + (size_t) index * GUEST_SIZE;
        FalconServiceValue value{entry[0], 0, 0, 0, nullptr};
        const char *problem = nullptr;
        if (value.type > FALCON_SERVICE_VALUE_TEXTS) {
            problem = "invalid variant discriminant";
        } else if (value.type == FALCON_SERVICE_VALUE_BOOL) {
            value.integer = entry[8] != 0 ? 1 : 0;
        } else if (value.type == FALCON_SERVICE_VALUE_INTEGER) {
            std::memcpy(&value.integer, entry + 8, 8);
        } else if (value.type == FALCON_SERVICE_VALUE_NUMBER) {
            std::memcpy(&value.number, entry + 8, 8);
        } else if (value.type != FALCON_SERVICE_VALUE_NULL) {
            uint32_t data = 0;
            std::memcpy(&data, entry + 8, 4);
            std::memcpy(&value.count, entry + 12, 4);
            problem = value.type == FALCON_SERVICE_VALUE_TEXTS
                              ? _copyTexts(memory, memorySize, data, value.count, value.data)
                              : _copy(memory, memorySize, data, (uint64_t) value.count * elementSize(value.type),
                                      value.data);
            if (problem == nullptr && value.type == FALCON_SERVICE_VALUE_TEXT && value.count != 0
                && !PluginText::isUtf8({static_cast<const char *>(value.data), value.count}))
                problem = "string is not valid UTF-8";
        }
        if (problem != nullptr)
            return problem;
        mValues.push_back(value);
    }
    return nullptr;
}

const char *WasmServiceValues::_copy(const uint8_t *memory, size_t memorySize, uint32_t address, uint64_t size,
                                     const void *&out) {
    if (address + size > memorySize)
        return OUT_OF_BOUNDS;
    if (size > mBudget)
        return "the service values are larger than the memory they are in";
    mBudget -= size;
    if (size == 0)
        return nullptr;
    std::vector<uint64_t> &block = mBlocks.emplace_back((size + 7) / 8);
    std::memcpy(block.data(), memory + address, size);
    out = block.data();
    return nullptr;
}

const char *WasmServiceValues::_copyTexts(const uint8_t *memory, size_t memorySize, uint32_t address, uint32_t count,
                                          const void *&out) {
    const uint64_t size = (uint64_t) count * 8;
    if (address + size > memorySize)
        return OUT_OF_BOUNDS;
    if (size > mBudget)
        return "the service values are larger than the memory they are in";
    mBudget -= size;
    std::vector<FalconServiceText> &texts = mTexts.emplace_back(count);
    for (uint32_t index = 0; index < count; ++index) {
        uint32_t entry[2];
        std::memcpy(entry, memory + address + (size_t) index * 8, 8);
        const void *data = nullptr;
        if (const char *problem = _copy(memory, memorySize, entry[0], entry[1], data))
            return problem;
        if (entry[1] != 0 && !PluginText::isUtf8({static_cast<const char *>(data), entry[1]}))
            return "string is not valid UTF-8";
        texts[index] = FalconServiceText{static_cast<const char *>(data), entry[1]};
    }
    out = texts.data();
    return nullptr;
}

wasm_trap_t *WasmServiceValues::lower(WasmPlugin &plugin, const FalconServiceValue *values, uint32_t count,
                                      uint8_t *out) {
    std::memset(out, 0, (size_t) count * GUEST_SIZE);
    for (uint32_t index = 0; index < count; ++index) {
        const FalconServiceValue &value = values[index];
        uint8_t *entry = out + (size_t) index * GUEST_SIZE;
        if (value.type > FALCON_SERVICE_VALUE_TEXTS)
            continue;
        entry[0] = (uint8_t) value.type;
        if (value.type == FALCON_SERVICE_VALUE_BOOL) {
            entry[8] = value.integer != 0 ? 1 : 0;
        } else if (value.type == FALCON_SERVICE_VALUE_INTEGER) {
            std::memcpy(entry + 8, &value.integer, 8);
        } else if (value.type == FALCON_SERVICE_VALUE_NUMBER) {
            std::memcpy(entry + 8, &value.number, 8);
        } else if (value.type != FALCON_SERVICE_VALUE_NULL) {
            uint32_t address = 0;
            wasm_trap_t *trap = value.type == FALCON_SERVICE_VALUE_TEXTS
                                        ? storeTexts(plugin, value, address)
                                        : store(plugin, value.data, (size_t) value.count * elementSize(value.type),
                                                guestAlignment(value.type), address);
            if (trap != nullptr)
                return trap;
            std::memcpy(entry + 8, &address, 4);
            std::memcpy(entry + 12, &value.count, 4);
        }
    }
    return nullptr;
}

wasm_trap_t *WasmServiceValues::store(WasmPlugin &plugin, const void *data, size_t size, uint32_t alignment,
                                      uint32_t &address) {
    if (size > 0x7fffffffu)
        return trapOf("value too large for guest memory");
    if (wasm_trap_t *trap = plugin.allocate(alignment, (uint32_t) size, address))
        return trap;
    size_t memorySize = 0;
    uint8_t *memory = plugin.memoryData(memorySize);
    if ((uint64_t) address + size > memorySize)
        return trapOf("cabi_realloc returned memory out of bounds");
    if (size != 0)
        std::memcpy(memory + address, data, size);
    return nullptr;
}
