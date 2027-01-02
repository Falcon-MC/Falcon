#include "Falcon/Plugin/WasmPlugin.h"
#include "Falcon/Plugin/WasmGenerators.h"
#include "Falcon/Plugin/WasmServiceValues.h"

#include "World/Actor/Mob/MobActor.h"
#include "World/Level/Map/ImageMap.h"
#include "World/Level/Level.h"
#include "World/Level/WorldManager.h"
#include "Network/ServerNetworkHandler.h"
#include "Falcon/Plugin/PluginApiHelpers.h"
#include "Falcon/Plugin/PluginApiGuard.h"
#include "Falcon/Plugin/PluginEvent.h"
#include "Falcon/Plugin/PluginServerApi.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// canonical abi lowering of falcon.wit: guest arguments checked before the c api: it trusts its pointers
// costs paid only when the plugin calls: a scan per player/level handle, one copy per string

namespace {
    using Call = WasmCall;
    using Binding = WasmPlugin::Binding;
    using Export = WasmPlugin::Export;

    const FalconServerApi &api() {
        return PluginServerApi::get();
    }

    ServerNetworkHandler &owner() {
        return PluginManager::getInstance().getOwner();
    }

    FalconPlayer *player(uint64_t id) {
        return PluginApiHelpers::toHandle(MobActor::findPlayer(owner(), id));
    }

    FalconEntity *entity(uint64_t id) {
        return api().serverEntity(id);
    }

    uint64_t idOf(FalconEntity *value) {
        return api().entityRuntimeId(value);
    }

    uint64_t idOf(FalconPlayer *value) {
        return api().entityRuntimeId(api().playerEntity(value));
    }

    bool isLoaded(FalconLevel *value) {
        if (value == nullptr)
            return false;

        for (World *world: owner().getWorlds().getWorlds()) {
            for (Level *level: world->getLevels()) {
                if (PluginApiHelpers::toHandle(level) == value)
                    return true;
            }
        }
        return false;
    }

    FalconLevel *level(Call &call, size_t index) {
        FalconLevel *value = call.plugin().getLevel(call.u32(index));
        return isLoaded(value) ? value : nullptr;
    }

    FalconItem *item(Call &call, size_t index) {
        return call.plugin().getItem(call.u32(index));
    }

    FalconEvent *event(Call &call) {
        return call.plugin().getEvent();
    }

    const PluginEvent *currentEvent(Call &call) {
        FalconEvent *current = event(call);
        if (current == nullptr || !PluginApiGuard::onMainThread() || !PluginApiGuard::isLive(current))
            return nullptr;
        return PluginApiHelpers::event(current);
    }

    FalconEntity *readEntity(Call &call, uint64_t id) {
        // the spawn callback can inspect its actor before it joins the runtime id index
        FalconEvent *current = event(call);
        if (current != nullptr && api().eventType(current) == FALCON_EVENT_ENTITY_SPAWN) {
            FalconEntity *pending = api().eventEntity(current);
            if (pending != nullptr && idOf(pending) == id)
                return pending;
        }
        return entity(id);
    }

    FalconPlugin *self(Call &call) {
        return call.plugin().getHandle();
    }

    void returnPlayer(Call &call, size_t index, FalconPlayer *value) {
        call.returnOptionalU64(index, value != nullptr, value == nullptr ? 0 : idOf(value));
    }

    void returnEntity(Call &call, size_t index, FalconEntity *value) {
        call.returnOptionalU64(index, value != nullptr, value == nullptr ? 0 : idOf(value));
    }

    void returnLevel(Call &call, size_t index, FalconLevel *value) {
        call.returnOptionalHandle(index, call.plugin().addLevel(value));
    }

    void returnItem(Call &call, size_t index, FalconItem *value, bool owned) {
        call.returnOptionalHandle(index, call.plugin().addItem(value, owned, !owned));
    }

    // an empty slot is none: the plugin never sees an air stack it would have to drop
    void returnFilledItem(Call &call, size_t index, FalconItem *value) {
        if (value != nullptr && api().itemIsEmpty(value) != 0) {
            api().itemDestroy(value);
            value = nullptr;
        }
        returnItem(call, index, value, true);
    }

    // nan or inf from the guest would reach chunk lookups and physics: the c api passes values straight through
    bool finite(Call &call, double value) {
        if (std::isfinite(value))
            return true;
        call.fail("number is not finite");
        return false;
    }

    bool vec3(Call &call, size_t index, FalconVec3 &out) {
        out = FalconVec3{call.f64(index), call.f64(index + 1), call.f64(index + 2)};
        return finite(call, out.x) && finite(call, out.y) && finite(call, out.z);
    }

    // bounds checked before allocating
    bool bytes(Call &call, uint32_t address, uint32_t length, std::vector<uint8_t> &out) {
        size_t memorySize = 0;
        call.plugin().memoryData(memorySize);
        if ((uint64_t) address + length > memorySize) {
            call.fail("out of bounds list");
            return false;
        }

        out.resize(length);
        return length == 0 || call.read(address, out.data(), length);
    }

    FalconBlockPos blockPos(const Call &call, size_t index) {
        return FalconBlockPos{call.s32(index), call.s32(index + 1), call.s32(index + 2)};
    }

    // false for a stale handle
    bool optionalItem(Call &call, size_t index, FalconItem *&out) {
        bool present = false;
        if (!call.option(call.u32(index), present))
            return false;

        out = present ? call.plugin().getItem(call.u32(index + 1)) : nullptr;
        return !present || call.plugin().isItem(call.u32(index + 1));
    }

    bool optionalString(Call &call, size_t index, bool &present, std::string &out) {
        return call.option(call.u32(index), present) && (!present || call.string(index + 1, out));
    }

    // option<effect>: discriminant byte, the record from offset 4
    bool returnOptionalEffect(Call &call, size_t index, bool present, const FalconEffect &value) {
        uint8_t buffer[20] = {};
        buffer[0] = present ? 1 : 0;
        if (present) {
            std::memcpy(buffer + 4, &value.type, 4);
            std::memcpy(buffer + 8, &value.duration, 4);
            std::memcpy(buffer + 12, &value.amplifier, 4);
            buffer[16] = value.showParticles != 0 ? 1 : 0;
            buffer[17] = value.ambient != 0 ? 1 : 0;
        }
        return call.write(call.u32(index), buffer, sizeof(buffer));
    }

    bool returnOptionalS32(Call &call, size_t index, bool present, int32_t value) {
        uint8_t buffer[8] = {};
        buffer[0] = present ? 1 : 0;
        std::memcpy(buffer + 4, &value, 4);
        return call.write(call.u32(index), buffer, sizeof(buffer));
    }

    bool returnOptionalAttribute(Call &call, size_t index, bool present, const FalconAttribute &value) {
        uint8_t buffer[20] = {};
        buffer[0] = present ? 1 : 0;
        if (present) {
            const float fields[4] = {value.value, value.minimum, value.maximum, value.defaultValue};
            std::memcpy(buffer + 4, fields, sizeof(fields));
        }
        return call.write(call.u32(index), buffer, sizeof(buffer));
    }

    const uint8_t *guestList(Call &call, uint32_t address, uint32_t count, uint32_t elementSize) {
        size_t memorySize = 0;
        const uint8_t *memory = call.plugin().memoryData(memorySize);
        if (memory == nullptr || (uint64_t) address + (uint64_t) count * elementSize > memorySize) {
            call.fail("out of bounds list");
            return nullptr;
        }
        return memory + address;
    }

    bool returnList(Call &call, size_t result, const void *data, uint32_t count, uint32_t size, uint32_t alignment) {
        uint32_t address = 0;
        if (!call.lower(data, (size_t) count * size, alignment, address))
            return false;
        const uint32_t list[] = {address, count};
        return call.write(call.u32(result), list, sizeof(list));
    }

    struct GuestItemInfo {
        uint32_t mPresent = 1;
        uint32_t mName = 0;
        uint32_t mNameLength;
        uint32_t mMaxStackSize;
        int32_t mMaxDurability;
        uint32_t mToolType;
        uint32_t mToolTier;
        int32_t mAttackDamage;
        uint32_t mArmorSlot;
        int32_t mArmorPoints;
        int32_t mArmorToughness;
        int32_t mNutrition;
        float mSaturation;
    };

    struct GuestBlockInfo {
        uint32_t mPresent = 1;
        uint32_t mName = 0;
        uint32_t mNameLength;
        float mHardness;
        float mBlastResistance;
        uint32_t mToolType;
        uint32_t mToolTier;
        int32_t mLightEmission;
        uint8_t mTransparent;
        uint8_t mSolid;
        uint16_t mPadding = 0;
        int32_t mFlameEncouragement;
        int32_t mFlammability;
        uint32_t mMaxStackSize;
    };

    static_assert(sizeof(GuestItemInfo) == 52);
    static_assert(sizeof(GuestBlockInfo) == 48);

    bool returnImageGrid(Call &call, size_t result, const int64_t *ids, uint32_t count, uint32_t columns,
                         uint32_t rows) {
        if (count == 0) {
            const uint8_t absent = 0;
            return call.write(call.u32(result), &absent, 1);
        }
        uint32_t address = 0;
        if (!call.lower(ids, (size_t) count * sizeof(*ids), alignof(int64_t), address))
            return false;
        const uint32_t grid[] = {1, address, count, columns, rows};
        return call.write(call.u32(result), grid, sizeof(grid));
    }

    void runWindowClose(FalconPlayer *player, uint32_t window, void *userData) {
        auto *target = static_cast<WasmPlugin::WindowClose *>(userData);
        const auto close = target->mPlugin.takeWindowClose(target);
        if (!close)
            return;
        wasmtime_val_raw_t values[3];
        values[0].i32 = (int32_t) close->mHandler;
        values[1].i64 = (int64_t) idOf(player);
        values[2].i32 = (int32_t) window;
        close->mPlugin.call(Export::WindowClose, values, 3);
    }

    void runContainerClose(FalconPlayer *player, FalconContainerCloseReason reason, void *userData) {
        auto *target = static_cast<WasmPlugin::WindowClose *>(userData);
        const auto close = target->mPlugin.takeWindowClose(target);
        if (!close)
            return;
        wasmtime_val_raw_t values[3];
        values[0].i32 = (int32_t) close->mHandler;
        values[1].i64 = (int64_t) idOf(player);
        values[2].i32 = (int32_t) reason;
        close->mPlugin.call(Export::ContainerClose, values, 3);
    }

    void runMiddleware(const FalconMiddlewareCall *waiting, void *userData) {
        const WasmPlugin::GuestMiddleware &middleware = *static_cast<WasmPlugin::GuestMiddleware *>(userData);
        WasmPlugin &plugin = middleware.mPlugin;
        // a guest that trapped never answers
        if (!plugin.runMiddleware(middleware.mHandler, idOf(waiting->player), *waiting))
            api().middlewareSettle(plugin.getHandle(), waiting->token, FALCON_MIDDLEWARE_DROP, nullptr);
    }

    void releaseMiddleware(void *userData) {
        WasmPlugin::releaseMiddleware(static_cast<WasmPlugin::GuestMiddleware *>(userData));
    }

    // the record middleware, flattened from first on
    void registerMiddleware(Call &call, size_t first, bool forPlayer, FalconPlayer *target) {
        constexpr uint32_t MAX_PACKETS = 1024;
        const uint32_t count = call.u32(first + 4);
        std::string name;
        uint32_t priority = 0;
        if (count > MAX_PACKETS) {
            call.fail("a middleware has too many packets");
            return;
        }
        std::vector<uint32_t> packets(count);
        if (!call.string(first, name) || !call.choice(first + 5, 6, priority)
            || (count > 0 && !call.read(call.u32(first + 3), packets.data(), count * (uint32_t) sizeof(uint32_t))))
            return;
        WasmPlugin &plugin = call.plugin();
        if (!plugin.hasExport(Export::Middleware)) {
            call.fail("on-middleware is not exported");
            return;
        }
        if (forPlayer && target == nullptr) {
            call.resultS64(0);
            return;
        }
        WasmPlugin::GuestMiddleware *middleware = plugin.addMiddleware(call.u32(first + 8));
        if (middleware == nullptr) {
            call.fail("the plugin has too many middlewares");
            return;
        }

        const FalconMiddlewareDescriptor descriptor{name.c_str(), call.u32(first + 2), packets.data(), count, priority,
                                                    call.flag(first + 6) ? 1 : 0, call.u32(first + 7), &runMiddleware,
                                                    &releaseMiddleware, middleware};
        const uint64_t id = forPlayer ? api().playerRegisterMiddleware(self(call), target, &descriptor)
                                      : api().registerMiddleware(self(call), &descriptor);
        if (id == 0)
            WasmPlugin::releaseMiddleware(middleware);
        call.resultS64((int64_t) id);
    }

    // block-filter: two string lists, then the exclude flag; filter points into the lists, so it is never copied
    struct GuestBlockFilter {
        std::vector<std::string> mTypes;
        std::vector<std::string> mTags;
        std::vector<const char *> mTypeNames;
        std::vector<const char *> mTagNames;
        FalconBlockFilter mFilter{};

        GuestBlockFilter() = default;
        GuestBlockFilter(const GuestBlockFilter &) = delete;
        GuestBlockFilter &operator=(const GuestBlockFilter &) = delete;

        bool read(Call &call, size_t index) {
            if (!call.stringList(call.u32(index), call.u32(index + 1), mTypes)
                || !call.stringList(call.u32(index + 2), call.u32(index + 3), mTags))
                return false;
            for (const std::string &type: mTypes)
                mTypeNames.push_back(type.c_str());
            for (const std::string &tag: mTags)
                mTagNames.push_back(tag.c_str());
            mFilter = FalconBlockFilter{(uint32_t) sizeof(FalconBlockFilter), mTypeNames.data(),
                                        (uint32_t) mTypeNames.size(), mTagNames.data(), (uint32_t) mTagNames.size(),
                                        call.flag(index + 4) ? 1 : 0};
            return true;
        }
    };

    // list<item>: owned handles; an item the full table cannot take is dropped
    void returnItems(Call &call, size_t result, FalconItem **items, uint32_t count) {
        std::vector<uint32_t> handles;
        for (uint32_t index = 0; index < count; ++index) {
            const uint32_t handle = call.plugin().addItem(items[index], true, false);
            if (handle == 0)
                api().itemDestroy(items[index]);
            else
                handles.push_back(handle);
        }
        returnList(call, result, handles.data(), (uint32_t) handles.size(), sizeof(uint32_t), alignof(uint32_t));
    }

    // list<message-part>: the kind on one byte, the number of parameters, the text; the parts point into the texts
    struct GuestMessage {
        static constexpr uint32_t ENTRY = 16;
        static constexpr uint32_t MAX_PARTS = 256;

        std::vector<std::string> mTexts;
        std::vector<FalconMessagePart> mParts;

        GuestMessage() = default;
        GuestMessage(const GuestMessage &) = delete;
        GuestMessage &operator=(const GuestMessage &) = delete;

        // a list too long is read as an empty one, which every function refuses
        bool read(Call &call, size_t index) {
            const uint32_t count = call.u32(index + 1) > MAX_PARTS ? 0 : call.u32(index + 1);
            std::vector<uint8_t> records;
            if (!bytes(call, call.u32(index), count * ENTRY, records))
                return false;

            mTexts.resize(count);
            mParts.resize(count);
            for (uint32_t part = 0; part < count; ++part) {
                const uint8_t *record = records.data() + (size_t) part * ENTRY;
                uint32_t fields[3] = {};
                std::memcpy(fields, record + 4, sizeof(fields));
                if (!call.readString(fields[1], fields[2], mTexts[part]))
                    return false;
                mParts[part] = FalconMessagePart{record[0], fields[0], mTexts[part].c_str()};
            }
            return true;
        }

        uint32_t count() const {
            return (uint32_t) mParts.size();
        }
    };

    // the most a loot roll gives back: tables roll far fewer stacks
    constexpr uint32_t MAX_LOOT = 256;

    // native collision scans run outside the guest's instruction budget
    bool collisionBounds(const FalconVec3 &lower, const FalconVec3 &upper) {
        const double a[] = {lower.x, lower.y, lower.z};
        const double b[] = {upper.x, upper.y, upper.z};
        double cells = 1;
        for (size_t axis = 0; axis < 3; ++axis) {
            if (std::abs(a[axis]) > 30'000'000 || std::abs(b[axis]) > 30'000'000)
                return false;
            cells *= std::abs(std::floor(a[axis]) - std::floor(b[axis])) + 2;
        }
        return cells <= 65'536;
    }

    int runCommand(FalconCommandSender *sender, const char *const *arguments, uint32_t count, void *userData) {
        auto &binding = *static_cast<Binding *>(userData);
        return binding.mPlugin->runCommand(binding.mFirst, sender, arguments, count) ? 1 : 0;
    }

    void runTask(void *userData) {
        // the task may cancel itself and free the binding: nothing read from it after the call
        const auto &binding = *static_cast<Binding *>(userData);
        WasmPlugin &plugin = *binding.mPlugin;
        const uint64_t id = binding.mId;
        const bool once = binding.mPeriod == 0;

        wasmtime_val_raw_t values[1];
        values[0].i64 = (int64_t) binding.mToken;
        plugin.call(Export::Task, values, 1);
        if (once)
            plugin.forgetTask(id);
    }

    const char *runService(const char *request, void *userData) {
        auto &binding = *static_cast<Binding *>(userData);
        return binding.mPlugin->runService(binding, request);
    }

    void runServiceValues(const FalconServiceValue *arguments, uint32_t count, FalconServiceReply reply,
                          void *replyData, void *userData) {
        const auto &binding = *static_cast<const Binding *>(userData);
        binding.mPlugin->runServiceValues(binding.mName, arguments, count, reply, replyData);
    }

    void registerServiceValues(Call &call) {
        std::string name;
        if (!call.string(0, name))
            return;
        if (!call.plugin().hasExport(Export::ServiceValues)) {
            call.fail("on-service-values is not exported");
            return;
        }
        if (!call.plugin().hasBindingRoom()) {
            call.fail("the plugin has too many subscriptions, commands or services");
            return;
        }
        Binding &binding = call.plugin().addBinding();
        binding.mName = name;
        call.resultS32(api().registerServiceValues(self(call), name.c_str(), &runServiceValues, &binding) != 0);
    }

    // option<service-value>: a byte, the variant from offset 8
    void callServiceValues(Call &call) {
        struct Answer {
            Call &mCall;
            uint8_t mOption[8 + WasmServiceValues::GUEST_SIZE] = {};

            static void receive(const FalconServiceValue *value, void *userData) {
                auto &answer = *static_cast<Answer *>(userData);
                wasm_trap_t *trap = WasmServiceValues::lower(answer.mCall.plugin(), value, 1, answer.mOption + 8);
                if (trap != nullptr)
                    answer.mCall.fail(trap);
                answer.mOption[0] = 1;
            }
        };

        std::string name;
        if (!call.string(0, name))
            return;
        WasmServiceValues arguments;
        if (const char *problem = arguments.read(call.plugin(), call.u32(2), call.u32(3))) {
            call.fail(problem);
            return;
        }
        Answer answer{call};
        api().callServiceValues(name.c_str(), arguments.data(), arguments.size(), &Answer::receive, &answer);
        if (!call.failed())
            call.write(call.u32(4), answer.mOption, sizeof(answer.mOption));
    }

    int generateChunk(const FalconChunkRequest *request, uint16_t *blocks, uint8_t *biomes, void *userData) {
        const auto &binding = *static_cast<const Binding *>(userData);
        return binding.mPlugin->getGenerators()->run(binding.mFirst, *request, blocks, biomes) ? 1 : 0;
    }

    // list<generator-block>: 20 bytes each, name, states tag at 8, states at 12
    bool readGeneratorBlocks(Call &call, uint32_t address, uint32_t count,
                             std::vector<std::pair<std::string, std::string>> &out) {
        constexpr uint32_t ENTRY = 20;
        if (count > FALCON_GENERATOR_MAX_BLOCKS) {
            call.fail("a generator has too many blocks");
            return false;
        }
        for (uint32_t index = 0; index < count; index++) {
            uint32_t entry[ENTRY / 4];
            std::string name;
            std::string states;
            bool hasStates = false;
            if (!call.read(address + index * ENTRY, entry, ENTRY) || !call.readString(entry[0], entry[1], name)
                || !call.option(entry[2] & 0xff, hasStates)
                || (hasStates && !call.readString(entry[3], entry[4], states)))
                return false;
            out.emplace_back(std::move(name), std::move(states));
        }
        return true;
    }

    void registerGenerator(Call &call) {
        std::string name;
        std::vector<std::pair<std::string, std::string>> blocks;
        std::vector<std::string> biomes;
        if (!call.string(0, name) || !readGeneratorBlocks(call, call.u32(2), call.u32(3), blocks)
            || !call.stringList(call.u32(4), call.u32(5), biomes))
            return;
        if (call.plugin().getGenerators() == nullptr) {
            call.fail("on-generate-chunk is not exported");
            return;
        }
        if (!call.plugin().hasBindingRoom()) {
            call.fail("the plugin has too many subscriptions, commands or services");
            return;
        }

        std::vector<FalconGeneratorBlock> entries;
        for (const auto &[block, states]: blocks)
            entries.push_back({block.c_str(), states.empty() ? nullptr : states.c_str()});
        std::vector<const char *> biomeNames;
        for (const std::string &biome: biomes)
            biomeNames.push_back(biome.c_str());

        Binding &binding = call.plugin().addBinding();
        binding.mFirst = call.u32(6);
        const FalconGeneratorDescriptor descriptor{name.c_str(), entries.data(), (uint32_t) entries.size(),
                                                   biomeNames.data(), (uint32_t) biomeNames.size(), &generateChunk,
                                                   &binding};
        call.resultS32(api().registerGenerator(self(call), &descriptor) != 0);
    }

    bool callBoolean(WasmPlugin &plugin, Export which, wasmtime_val_raw_t *values, size_t count) {
        return plugin.call(which, values, count) && values[0].i32 != 0;
    }

    int runItemUse(FalconPlayer *user, FalconItem *used, void *userData) {
        auto &binding = *static_cast<Binding *>(userData);
        WasmPlugin &plugin = *binding.mPlugin;
        const uint32_t handle = plugin.addItem(used, false, false);
        if (handle == 0)
            return 0;

        wasmtime_val_raw_t values[3];
        values[0].i32 = (int32_t) binding.mFirst;
        values[1].i64 = (int64_t) idOf(user);
        values[2].i32 = (int32_t) handle;
        const bool result = callBoolean(plugin, Export::ItemUse, values, 3);
        plugin.dropItem(handle);
        return result ? 1 : 0;
    }

    int runItemUseOnBlock(FalconPlayer *user, FalconItem *used, FalconBlockPos position, uint32_t face,
                          void *userData) {
        auto &binding = *static_cast<Binding *>(userData);
        WasmPlugin &plugin = *binding.mPlugin;
        const uint32_t handle = plugin.addItem(used, false, false);
        if (handle == 0)
            return 0;

        wasmtime_val_raw_t values[7];
        values[0].i32 = (int32_t) binding.mSecond;
        values[1].i64 = (int64_t) idOf(user);
        values[2].i32 = (int32_t) handle;
        values[3].i32 = position.x;
        values[4].i32 = position.y;
        values[5].i32 = position.z;
        values[6].i32 = (int32_t) face;
        const bool result = callBoolean(plugin, Export::ItemUseOnBlock, values, 7);
        plugin.dropItem(handle);
        return result ? 1 : 0;
    }

    int runBlockInteract(FalconPlayer *user, FalconBlockPos position, uint32_t face, void *userData) {
        auto &binding = *static_cast<Binding *>(userData);
        wasmtime_val_raw_t values[6];
        values[0].i32 = (int32_t) binding.mFirst;
        values[1].i64 = (int64_t) idOf(user);
        values[2].i32 = position.x;
        values[3].i32 = position.y;
        values[4].i32 = position.z;
        values[5].i32 = (int32_t) face;
        return callBoolean(*binding.mPlugin, Export::BlockInteract, values, 6) ? 1 : 0;
    }

    void runBlockBreak(FalconPlayer *user, FalconBlockPos position, void *userData) {
        auto &binding = *static_cast<Binding *>(userData);
        wasmtime_val_raw_t values[5];
        values[0].i32 = (int32_t) binding.mSecond;
        values[1].i64 = (int64_t) idOf(user);
        values[2].i32 = position.x;
        values[3].i32 = position.y;
        values[4].i32 = position.z;
        binding.mPlugin->call(Export::BlockBreak, values, 5);
    }

    void runEntityTick(FalconEntity *ticked, void *userData) {
        auto &binding = *static_cast<Binding *>(userData);
        wasmtime_val_raw_t values[2];
        values[0].i32 = (int32_t) binding.mFirst;
        values[1].i64 = (int64_t) idOf(ticked);
        binding.mPlugin->call(Export::EntityTick, values, 2);
    }

    int runEntityInteract(FalconEntity *target, FalconPlayer *user, void *userData) {
        auto &binding = *static_cast<Binding *>(userData);
        wasmtime_val_raw_t values[3];
        values[0].i32 = (int32_t) binding.mSecond;
        values[1].i64 = (int64_t) idOf(target);
        values[2].i64 = (int64_t) idOf(user);
        return callBoolean(*binding.mPlugin, Export::EntityInteract, values, 3) ? 1 : 0;
    }

    bool contentCallbacks(Call &call, uint32_t firstTag, uint32_t first, uint32_t secondTag, uint32_t second,
                          Binding *&out) {
        bool hasFirst = false;
        bool hasSecond = false;
        if (!call.option(firstTag, hasFirst) || !call.option(secondTag, hasSecond))
            return false;

        if (!call.plugin().hasBindingRoom()) {
            call.fail("the plugin has too many subscriptions, commands or services");
            return false;
        }
        Binding &binding = call.plugin().addBinding();
        binding.mHasFirst = hasFirst;
        binding.mFirst = first;
        binding.mHasSecond = hasSecond;
        binding.mSecond = second;
        out = &binding;
        return true;
    }

    void registerCustomItem(Call &call, const std::array<uint32_t, 15> &fields, const std::string *components) {
        std::string identifier;
        std::string displayName;
        std::string icon;
        std::string category;
        Binding *binding = nullptr;
        if (!call.readString(fields[0], fields[1], identifier) || !call.readString(fields[2], fields[3], displayName)
            || !call.readString(fields[4], fields[5], icon) || !call.readString(fields[6], fields[7], category)
            || !contentCallbacks(call, fields[11], fields[12], fields[13], fields[14], binding))
            return;

        const FalconCustomItemDescriptor descriptor{
                identifier.c_str(), displayName.c_str(), icon.c_str(), category.c_str(), fields[8], fields[9],
                fields[10] != 0 ? 1 : 0, binding->mHasFirst ? &runItemUse : nullptr,
                binding->mHasSecond ? &runItemUseOnBlock : nullptr, binding};
        if (components == nullptr) {
            call.resultS32(api().registerCustomItem(self(call), &descriptor) != 0);
            return;
        }

        const FalconCustomItemDescriptorV2 extended{
                descriptor, components->data(), (uint32_t) components->size()};
        call.resultS32(api().registerCustomItemWithComponents(self(call), &extended) != 0);
    }

    // the custom-block record: 76 bytes in the canonical ABI
    void registerCustomBlock(Call &call, const uint8_t *record, const std::string *components) {
        auto field = [&record](size_t offset) {
            uint32_t value = 0;
            std::memcpy(&value, record + offset, 4);
            return value;
        };
        auto real = [&record](size_t offset) {
            float value = 0.0f;
            std::memcpy(&value, record + offset, 4);
            return value;
        };

        std::string identifier;
        std::string displayName;
        std::string texture;
        std::string category;
        std::string drop;
        bool hasDrop = false;
        Binding *binding = nullptr;
        if (!call.readString(field(0), field(4), identifier) || !call.readString(field(8), field(12), displayName)
            || !call.readString(field(16), field(20), texture)
            || !call.readString(field(24), field(28), category) || !call.option(record[48], hasDrop)
            || (hasDrop && !call.readString(field(52), field(56), drop)) || !finite(call, real(32))
            || !finite(call, real(36)) || !finite(call, real(44))
            || !contentCallbacks(call, record[60], field(64), record[68], field(72), binding))
            return;

        const FalconCustomBlockDescriptor descriptor{
                identifier.c_str(), displayName.c_str(), texture.c_str(), category.c_str(), real(32),
                real(36), field(40), real(44), hasDrop ? drop.c_str() : nullptr,
                binding->mHasFirst ? &runBlockInteract : nullptr,
                binding->mHasSecond ? &runBlockBreak : nullptr, binding};
        if (components == nullptr) {
            call.resultS32(api().registerCustomBlock(self(call), &descriptor) != 0);
            return;
        }

        const FalconCustomBlockDescriptorV2 extended{
                descriptor, components->data(), (uint32_t) components->size()};
        call.resultS32(api().registerCustomBlockWithComponents(self(call), &extended) != 0);
    }

    // the custom-entity record, flat: its fields are the first ten arguments
    void registerCustomEntity(Call &call, const std::string *components) {
        std::string identifier;
        Binding *binding = nullptr;
        const float width = call.f32(2);
        const float height = call.f32(3);
        const float maxHealth = call.f32(4);
        const int32_t summonable = call.flag(5) ? 1 : 0;
        if (!call.string(0, identifier) || !finite(call, width) || !finite(call, height) || !finite(call, maxHealth)
            || !contentCallbacks(call, call.u32(6), call.u32(7), call.u32(8), call.u32(9), binding))
            return;

        const FalconCustomEntityDescriptor descriptor{
                identifier.c_str(), width, height, maxHealth, summonable, binding->mHasFirst ? &runEntityTick : nullptr,
                binding->mHasSecond ? &runEntityInteract : nullptr, binding};
        if (components == nullptr) {
            call.resultS32(api().registerCustomEntity(self(call), &descriptor) != 0);
            return;
        }

        const FalconCustomEntityDescriptorV2 extended{descriptor, components->data(), (uint32_t) components->size()};
        call.resultS32(api().registerCustomEntityWithComponents(self(call), &extended) != 0);
    }

    std::vector<WasmImports::Definition> build() {
        return {
                {"server", "server-block-network-id", "iiiii:i", [](Call &call) {
                    std::string name;
                    std::string states;
                    bool present = false;
                    if (call.string(0, name) && optionalString(call, 2, present, states))
                        call.resultS32((int32_t) api().serverBlockNetworkId(name.c_str(),
                                                                         present ? states.c_str() : nullptr));
                }},
                {"server", "server-item-info", "iii:", [](Call &call) {
                    std::string identifier;
                    if (!call.string(0, identifier))
                        return;
                    FalconItemInfo info{};
                    if (!api().serverItemInfo(identifier.c_str(), &info)) {
                        const uint8_t absent = 0;
                        call.write(call.u32(2), &absent, 1);
                        return;
                    }

                    const std::string name(info.name == nullptr ? "" : info.name);
                    GuestItemInfo out{1, 0, (uint32_t) name.size(), info.maxStackSize, info.maxDurability,
                                      info.toolType, info.toolTier, info.attackDamage, info.armorSlot,
                                      info.armorPoints, info.armorToughness, info.nutrition, info.saturation};
                    if (call.lower(name.data(), name.size(), 1, out.mName))
                        call.write(call.u32(2), &out, sizeof(out));
                }},
                {"server", "server-block-info", "iii:", [](Call &call) {
                    std::string identifier;
                    if (!call.string(0, identifier))
                        return;
                    FalconBlockInfo info{};
                    if (!api().serverBlockInfo(identifier.c_str(), &info)) {
                        const uint8_t absent = 0;
                        call.write(call.u32(2), &absent, 1);
                        return;
                    }

                    const std::string name(info.name == nullptr ? "" : info.name);
                    GuestBlockInfo out{1, 0, (uint32_t) name.size(), info.hardness, info.blastResistance, info.toolType,
                                       info.toolTier, info.lightEmission, (uint8_t) (info.transparent != 0),
                                       (uint8_t) (info.solid != 0), 0, info.flameEncouragement, info.flammability,
                                       info.maxStackSize};
                    if (call.lower(name.data(), name.size(), 1, out.mName))
                        call.write(call.u32(2), &out, sizeof(out));
                }},
                {"server", "server-version", "i:", [](Call &call) {
                    call.returnString(0, api().serverVersion());
                }},
                {"server", "log", "iii:", [](Call &call) {
                    uint32_t level = 0;
                    std::string message;
                    if (call.choice(0, 3, level) && call.string(1, message))
                        api().log(self(call), level, message.c_str());
                }},
                {"server", "plugin-name", "i:", [](Call &call) {
                    call.returnString(0, api().pluginName(self(call)));
                }},
                {"server", "plugin-data-folder", "i:", [](Call &call) {
                    call.returnString(0, api().pluginDataFolder(self(call)));
                }},
                {"server", "config-read", "iiii:", [](Call &call) {
                    std::string text;
                    if (call.string(1, text))
                        call.returnString(3, api().configRead(call.u32(0), text.c_str()));
                }},
                {"server", "config-write", "iiii:", [](Call &call) {
                    std::string json;
                    if (call.string(1, json))
                        call.returnString(3, api().configWrite(call.u32(0), json.c_str()));
                }},
                {"server", "online-player-count", ":i", [](Call &call) {
                    call.resultS32((int32_t) api().onlinePlayerCount());
                }},
                {"server", "online-player", "ii:", [](Call &call) {
                    returnPlayer(call, 1, api().onlinePlayer(call.u32(0)));
                }},
                {"server", "find-player", "iii:", [](Call &call) {
                    std::string name;
                    if (call.string(0, name))
                        returnPlayer(call, 2, api().findPlayer(name.c_str()));
                }},
                {"server", "server-entity", "Ii:", [](Call &call) {
                    returnEntity(call, 1, readEntity(call, call.u64(0)));
                }},
                {"server", "broadcast-message", "ii:", [](Call &call) {
                    std::string message;
                    if (call.string(0, message))
                        api().broadcastMessage(message.c_str());
                }},
                {"server", "server-difficulty", ":i", [](Call &call) {
                    call.resultS32((int32_t) api().serverDifficulty());
                }},
                {"server", "server-set-difficulty", "i:i", [](Call &call) {
                    call.resultS32(api().serverSetDifficulty(call.u32(0)) != 0);
                }},
                {"server", "server-ban", "iiiiii:i", [](Call &call) {
                    std::string target;
                    std::string reason;
                    std::string source;
                    const bool read = call.string(0, target) && call.string(2, reason) && call.string(4, source);
                    call.resultS32(read && api().serverBan(target.c_str(), reason.c_str(), source.c_str()) != 0);
                }},
                {"server", "server-pardon", "ii:i", [](Call &call) {
                    std::string text0;
                    const bool read = call.string(0, text0);
                    call.resultS32(read && api().serverPardon(text0.c_str()) != 0);
                }},
                {"server", "server-is-banned", "ii:i", [](Call &call) {
                    std::string text0;
                    const bool read = call.string(0, text0);
                    call.resultS32(read && api().serverIsBanned(text0.c_str()) != 0);
                }},
                {"server", "server-ban-count", ":i", [](Call &call) {
                    call.resultS32((int32_t) api().serverBanCount());
                }},
                {"server", "server-banned-name", "ii:", [](Call &call) {
                    call.returnOptionalString(1, api().serverBannedName(call.u32(0)));
                }},
                {"server", "server-mute", "iiiiiii:i", [](Call &call) {
                    std::string name, reason, source;
                    const bool read = call.string(0, name) && call.string(3, reason) && call.string(5, source);
                    call.resultS32(read && api().serverMute(name.c_str(), call.u32(2), reason.c_str(), source.c_str()));
                }},
                {"server", "server-unmute", "ii:i", [](Call &call) {
                    std::string name;
                    call.resultS32(call.string(0, name) && api().serverUnmute(name.c_str()));
                }},
                {"server", "server-is-muted", "ii:i", [](Call &call) {
                    std::string name;
                    call.resultS32(call.string(0, name) && api().serverIsMuted(name.c_str()));
                }},
                {"server", "server-mute-count", ":i", [](Call &call) {
                    call.resultS32((int32_t) api().serverMuteCount());
                }},
                {"server", "server-muted-name", "ii:", [](Call &call) {
                    call.returnOptionalString(1, api().serverMutedName(call.u32(0)));
                }},
                {"server", "server-ban-ip", "iiiiii:i", [](Call &call) {
                    std::string target;
                    std::string reason;
                    std::string source;
                    const bool read = call.string(0, target) && call.string(2, reason) && call.string(4, source);
                    call.resultS32(read && api().serverBanIp(target.c_str(), reason.c_str(), source.c_str()) != 0);
                }},
                {"server", "server-pardon-ip", "ii:i", [](Call &call) {
                    std::string text0;
                    const bool read = call.string(0, text0);
                    call.resultS32(read && api().serverPardonIp(text0.c_str()) != 0);
                }},
                {"server", "server-is-ip-banned", "ii:i", [](Call &call) {
                    std::string text0;
                    const bool read = call.string(0, text0);
                    call.resultS32(read && api().serverIsIpBanned(text0.c_str()) != 0);
                }},
                {"server", "server-ip-ban-count", ":i", [](Call &call) {
                    call.resultS32((int32_t) api().serverIpBanCount());
                }},
                {"server", "server-banned-ip", "ii:", [](Call &call) {
                    call.returnOptionalString(1, api().serverBannedIp(call.u32(0)));
                }},
                {"server", "server-allow-list-add", "ii:i", [](Call &call) {
                    std::string text0;
                    const bool read = call.string(0, text0);
                    call.resultS32(read && api().serverAllowListAdd(text0.c_str()) != 0);
                }},
                {"server", "server-allow-list-remove", "ii:i", [](Call &call) {
                    std::string text0;
                    const bool read = call.string(0, text0);
                    call.resultS32(read && api().serverAllowListRemove(text0.c_str()) != 0);
                }},
                {"server", "server-allow-list-count", ":i", [](Call &call) {
                    call.resultS32((int32_t) api().serverAllowListCount());
                }},
                {"server", "server-allow-list-name", "ii:", [](Call &call) {
                    call.returnOptionalString(1, api().serverAllowListName(call.u32(0)));
                }},
                {"server", "server-allow-list-enabled", ":i", [](Call &call) {
                    call.resultS32(api().serverAllowListEnabled() != 0);
                }},
                {"server", "server-set-allow-list-enabled", "i:", [](Call &call) {
                    api().serverSetAllowListEnabled(call.flag(0) ? 1 : 0);
                }},
                {"server", "server-motd", "i:", [](Call &call) {
                    call.returnString(0, api().serverMotd());
                }},
                {"server", "server-set-motd", "ii:", [](Call &call) {
                    std::string motd;
                    if (call.string(0, motd))
                        api().serverSetMotd(motd.c_str());
                }},
                {"server", "server-max-players", ":i", [](Call &call) {
                    call.resultS32((int32_t) api().serverMaxPlayers());
                }},
                {"server", "server-set-max-players", "i:i", [](Call &call) {
                    call.resultS32(api().serverSetMaxPlayers(call.u32(0)) != 0);
                }},
                {"server", "server-tps", ":F", [](Call &call) {
                    call.resultF64(api().serverTps());
                }},
                {"server", "server-milliseconds-per-tick", ":F", [](Call &call) {
                    call.resultF64(api().serverMillisecondsPerTick());
                }},
                {"server", "server-shutdown", ":", [](Call &) {
                    api().serverShutdown();
                }},
                {"server", "server-plugin-count", ":i", [](Call &call) {
                    call.resultS32((int32_t) api().serverPluginCount());
                }},
                {"server", "server-plugin-name", "ii:", [](Call &call) {
                    call.returnOptionalString(1, api().serverPluginName(call.u32(0)));
                }},
                {"server", "server-plugin-version", "iii:", [](Call &call) {
                    std::string name;
                    if (call.string(0, name))
                        call.returnOptionalString(2, api().serverPluginVersion(name.c_str()));
                }},
                {"server", "server-plugin-enabled", "ii:i", [](Call &call) {
                    std::string text0;
                    const bool read = call.string(0, text0);
                    call.resultS32(read && api().serverPluginEnabled(text0.c_str()) != 0);
                }},

                {"players", "player-open-window", "IiiiiIiii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    bool hasClose = false;
                    if (!call.option(call.u32(7), hasClose))
                        return;
                    WasmPlugin &plugin = call.plugin();
                    if (target == nullptr || (hasClose && !plugin.hasExport(Export::WindowClose))) {
                        call.resultS32(0);
                        return;
                    }

                    const auto close = hasClose ? plugin.addWindowClose(call.u32(8)) : nullptr;
                    const FalconWindowDescriptor descriptor{call.u32(1), blockPos(call, 2), call.s64(5),
                                                            call.u32(6), hasClose ? &runWindowClose : nullptr,
                                                            close.get()};
                    const uint32_t window = api().playerOpenWindow(self(call), target, &descriptor);
                    if (window == 0 && close)
                        plugin.takeWindowClose(close.get());
                    call.resultS32((int32_t) window);
                }},
                {"players", "player-window-item", "Iiii:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    returnItem(call, 3, target == nullptr ? nullptr : api().playerWindowItem(target, call.u32(1),
                                                                                             call.u32(2)), true);
                }},
                {"players", "player-set-window-item", "Iiiii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    FalconItem *stack = nullptr;
                    const bool valid = optionalItem(call, 3, stack);
                    call.resultS32(valid && target != nullptr
                                   && api().playerSetWindowItem(target, call.u32(1), call.u32(2), stack) != 0);
                }},
                {"players", "player-close-window", "Ii:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    if (target != nullptr)
                        api().playerCloseWindow(target, call.u32(1));
                }},
                {"players", "container-create", "i:i", [](Call &call) {
                    FalconContainer *container = api().containerCreate(self(call), call.u32(0));
                    const uint32_t id = container == nullptr ? 0 : call.plugin().addContainer(container);
                    if (container != nullptr && id == 0)
                        api().containerDestroy(self(call), container);
                    call.resultS32((int32_t) id);
                }},
                {"players", "container-destroy", "i:i", [](Call &call) {
                    WasmPlugin &plugin = call.plugin();
                    FalconContainer *container = plugin.findContainer(call.u32(0));
                    plugin.forgetContainer(call.u32(0));
                    call.resultS32(container != nullptr && api().containerDestroy(self(call), container) != 0);
                }},
                {"players", "container-size", "i:i", [](Call &call) {
                    FalconContainer *container = call.plugin().findContainer(call.u32(0));
                    call.resultS32(container == nullptr ? 0 : (int32_t) api().containerSize(container));
                }},
                {"players", "container-item", "iii:", [](Call &call) {
                    FalconContainer *container = call.plugin().findContainer(call.u32(0));
                    returnItem(call, 2, container == nullptr ? nullptr : api().containerItem(container, call.u32(1)),
                               true);
                }},
                {"players", "container-set-item", "iiii:i", [](Call &call) {
                    FalconContainer *container = call.plugin().findContainer(call.u32(0));
                    FalconItem *stack = nullptr;
                    const bool valid = optionalItem(call, 2, stack);
                    call.resultS32(valid && container != nullptr
                                   && api().containerSetItem(container, call.u32(1), stack) != 0);
                }},
                {"players", "player-supports-containers", "I:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultS32(target != nullptr && api().playerSupportsContainers(target) != 0);
                }},
                {"players", "player-open-container", "Iiiiiii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    bool hasTitle = false;
                    std::string title;
                    bool hasClose = false;
                    if (!optionalString(call, 2, hasTitle, title) || !call.option(call.u32(5), hasClose))
                        return;
                    WasmPlugin &plugin = call.plugin();
                    FalconContainer *container = plugin.findContainer(call.u32(1));
                    if (target == nullptr || container == nullptr
                        || (hasClose && !plugin.hasExport(Export::ContainerClose))) {
                        call.resultS32(FALCON_CONTAINER_INVALID);
                        return;
                    }

                    const auto close = hasClose ? plugin.addWindowClose(call.u32(6)) : nullptr;
                    const FalconContainerOpenResult result = api().playerOpenContainer(
                            self(call), target, container, hasTitle ? title.c_str() : nullptr,
                            hasClose ? &runContainerClose : nullptr, close.get());
                    if (result != FALCON_CONTAINER_OPENED && close)
                        plugin.takeWindowClose(close.get());
                    call.resultS32((int32_t) result);
                }},
                {"players", "player-open-container-window", "IiiiiiIiii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    bool hasClose = false;
                    if (!call.option(call.u32(8), hasClose))
                        return;
                    WasmPlugin &plugin = call.plugin();
                    FalconContainer *container = plugin.findContainer(call.u32(1));
                    if (target == nullptr || container == nullptr
                        || (hasClose && !plugin.hasExport(Export::WindowClose))) {
                        call.resultS32(0);
                        return;
                    }

                    const auto close = hasClose ? plugin.addWindowClose(call.u32(9)) : nullptr;
                    const FalconWindowDescriptor descriptor{call.u32(2), blockPos(call, 3), call.s64(6),
                                                            call.u32(7), hasClose ? &runWindowClose : nullptr,
                                                            close.get()};
                    const uint32_t window = api().playerOpenContainerWindow(self(call), target, container, &descriptor);
                    if (window == 0 && close)
                        plugin.takeWindowClose(close.get());
                    call.resultS32((int32_t) window);
                }},
                {"players", "player-close-container", "Ii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    FalconContainer *container = call.plugin().findContainer(call.u32(1));
                    call.resultS32(target != nullptr && container != nullptr
                                   && api().playerCloseContainer(target, container) != 0);
                }},
                {"players", "player-has-chunk", "Iii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultS32(target != nullptr && api().playerHasChunk(target, call.s32(1), call.s32(2)) != 0);
                }},
                {"players", "player-send-commands", "I:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultS32(target != nullptr && api().playerSendCommands(target) != 0);
                }},
                {"players", "player-close-forms", "I:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultS32(target != nullptr && api().playerCloseForms(target) != 0);
                }},
                {"players", "player-set-name-tag", "Iii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    std::string name;
                    if (call.string(1, name))
                        call.resultS32(target != nullptr && api().playerSetNameTag(target, name.c_str()) != 0);
                }},
                {"players", "player-permission-override", "Iii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    std::string node;
                    if (call.string(1, node))
                        call.resultS32(target == nullptr ? 0 : api().playerPermissionOverride(target, node.c_str()));
                }},
                {"players", "player-ping", "I:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultS32(target == nullptr ? -1 : api().playerPing(target));
                }},
                {"players", "player-name", "Ii:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.returnString(1, target == nullptr ? "" : api().playerName(target));
                }},
                {"players", "player-is-operator", "I:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultS32(target != nullptr && api().playerIsOperator(target) != 0);
                }},
                {"players", "player-send-message", "Iii:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    std::string message;
                    if (call.string(1, message) && target != nullptr)
                        api().playerSendMessage(target, message.c_str());
                }},
                {"players", "player-kick", "Iii:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    std::string reason;
                    if (call.string(1, reason) && target != nullptr)
                        api().playerKick(target, reason.c_str());
                }},
                {"players", "player-entity", "Ii:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    returnEntity(call, 1, target == nullptr ? nullptr : api().playerEntity(target));
                }},
                {"players", "entity-player", "Ii:", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    returnPlayer(call, 1, target == nullptr ? nullptr : api().entityPlayer(target));
                }},
                {"players", "player-game-mode", "I:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultS32(target == nullptr ? 0 : (int32_t) api().playerGameMode(target));
                }},
                {"players", "player-set-game-mode", "Ii:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    if (target != nullptr)
                        api().playerSetGameMode(target, call.u32(1));
                }},
                {"players", "server-spawn-simulated-player", "iiiFFFfii:", [](Call &call) {
                    std::string name;
                    FalconVec3 position;
                    if (!call.string(0, name) || !vec3(call, 3, position) || !finite(call, call.f32(6)))
                        return;
                    FalconLevel *destination = level(call, 2);
                    returnPlayer(call, 8, destination == nullptr ? nullptr
                                 : api().serverSpawnSimulatedPlayer(name.c_str(), destination, position, call.f32(6),
                                                                    call.u32(7)));
                    // an owned resource: the guest gave its handle away with the call
                    call.plugin().dropLevel(call.u32(2));
                }},
                {"players", "player-is-simulated", "I:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultS32(target != nullptr && api().playerIsSimulated(target) != 0);
                }},
                {"players", "player-remove-simulated", "I:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultS32(target != nullptr && api().playerRemoveSimulated(target) != 0);
                }},
                {"players", "player-xuid", "Ii:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.returnString(1, target == nullptr ? "" : api().playerXuid(target));
                }},
                {"players", "player-uuid", "Ii:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.returnString(1, target == nullptr ? "" : api().playerUuid(target));
                }},
                {"players", "player-address", "Ii:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.returnString(1, target == nullptr ? "" : api().playerAddress(target));
                }},
                {"players", "player-send-title", "Iiiii:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    std::string title;
                    std::string subtitle;
                    if (call.string(1, title) && call.string(3, subtitle) && target != nullptr)
                        api().playerSendTitle(target, title.c_str(), subtitle.c_str());
                }},
                {"players", "player-send-action-bar", "Iii:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    std::string message;
                    if (call.string(1, message) && target != nullptr)
                        api().playerSendActionBar(target, message.c_str());
                }},
                {"players", "player-send-scoreboard", "Iiiii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    if (target == nullptr || call.u32(2) > FALCON_SCOREBOARD_MAX_TEXT_BYTES
                        || call.u32(4) > FALCON_SCOREBOARD_MAX_LINES) {
                        call.resultS32(0);
                        return;
                    }
                    std::string title;
                    std::vector<std::string> lines;
                    if (!call.string(1, title) || title.find('\0') != std::string::npos
                        || !call.stringList(call.u32(3), call.u32(4), lines, FALCON_SCOREBOARD_MAX_TEXT_BYTES)) {
                        call.resultS32(0);
                        return;
                    }
                    std::vector<const char *> pointers;
                    pointers.reserve(lines.size());
                    for (const std::string &line: lines) {
                        if (line.find('\0') != std::string::npos) {
                            call.resultS32(0);
                            return;
                        }
                        pointers.push_back(line.c_str());
                    }
                    call.resultS32(api().playerSendScoreboard(target, title.c_str(), pointers.data(),
                                                              (uint32_t) pointers.size()) != 0);
                }},
                {"players", "player-remove-scoreboard", "I:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultS32(target != nullptr && api().playerRemoveScoreboard(target) != 0);
                }},
                {"players", "player-has-scoreboard", "I:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultS32(target != nullptr && api().playerHasScoreboard(target) != 0);
                }},
                {"players", "player-set-scoreboard-line", "Iiii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    std::string text;
                    call.resultS32(target != nullptr && call.u32(3) <= FALCON_SCOREBOARD_MAX_TEXT_BYTES
                                   && call.string(2, text) && text.find('\0') == std::string::npos
                                   && api().playerSetScoreboardLine(target, call.u32(1), text.c_str()) != 0);
                }},
                {"players", "player-food", "I:f", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultF32(target == nullptr ? 0.0f : api().playerFood(target));
                }},
                {"players", "player-view-distance", "I:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultS32(target == nullptr ? 0 : api().playerViewDistance(target));
                }},
                {"players", "player-saturation", "I:f", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultF32(target == nullptr ? 0.0f : api().playerSaturation(target));
                }},
                {"players", "player-exhaustion", "I:f", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultF32(target == nullptr ? 0.0f : api().playerExhaustion(target));
                }},
                {"players", "player-set-food", "If:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    if (finite(call, call.f32(1)) && target != nullptr)
                        api().playerSetFood(target, call.f32(1));
                }},
                {"players", "player-xp-level", "I:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultS32(target == nullptr ? 0 : api().playerXpLevel(target));
                }},
                {"players", "player-set-xp-level", "Ii:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    if (target != nullptr)
                        api().playerSetXpLevel(target, call.s32(1));
                }},
                {"players", "player-set-operator", "Ii:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    if (target != nullptr)
                        api().playerSetOperator(target, call.flag(1) ? 1 : 0);
                }},
                {"players", "player-send-form", "Iii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    std::string form;
                    const bool read = call.string(1, form);
                    call.resultS32(read && target != nullptr ? (int32_t) api().playerSendForm(target, form.c_str()) : 0);
                }},
                {"players", "player-transfer", "Iiii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    const uint32_t port = call.u32(3);
                    std::string address;
                    const bool read = call.string(1, address);
                    call.resultS32(read && target != nullptr && api().playerTransfer(target, address.c_str(), port) != 0);
                }},
                {"players", "player-add-boss-bar", "Iiifi:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    std::string title;
                    const bool read = call.string(1, title);
                    const bool usable = finite(call, call.f32(3)) && read && target != nullptr;
                    call.resultS32(usable ? (int32_t) api().playerAddBossBar(target, title.c_str(), call.f32(3),
                                                                             call.u32(4)) : 0);
                }},
                {"players", "player-update-boss-bar", "Iiiifi:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    std::string title;
                    const bool read = call.string(2, title);
                    const bool usable = finite(call, call.f32(4)) && read && target != nullptr;
                    call.resultS32(usable && api().playerUpdateBossBar(target, call.u32(1), title.c_str(), call.f32(4),
                                                                       call.u32(5)) != 0 ? 1 : 0);
                }},
                {"players", "player-remove-boss-bar", "Ii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultS32(target != nullptr && api().playerRemoveBossBar(target, call.u32(1)) != 0 ? 1 : 0);
                }},
                {"players", "player-protocol-version", "I:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultS32(target == nullptr ? 0 : api().playerProtocolVersion(target));
                }},
                {"players", "player-unique-id", "I:I", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultS64(target == nullptr ? 0 : api().playerUniqueId(target));
                }},
                {"players", "player-send-packet", "Iiii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    const uint32_t packetId = call.u32(1);
                    std::vector<uint8_t> data;
                    const bool read = bytes(call, call.u32(2), call.u32(3), data);
                    call.resultS32(read && target != nullptr
                                   && api().playerSendPacket(target, packetId, data.data(), (uint32_t) data.size()) != 0);
                }},
                {"players", "player-send-block", "Iiiiiiiiii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    std::string name;
                    std::string states;
                    bool hasStates = false;
                    const bool read = call.string(5, name) && optionalString(call, 7, hasStates, states);
                    call.resultS32(read && target != nullptr
                                   && api().playerSendBlock(target, blockPos(call, 1), call.u32(4), name.c_str(),
                                                            hasStates ? states.c_str() : nullptr) != 0);
                }},
                {"players", "player-reset-block", "Iiii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultS32(target != nullptr && api().playerResetBlock(target, blockPos(call, 1)) != 0);
                }},
                {"players", "player-play-sound", "IiiFFFff:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    std::string sound;
                    FalconVec3 position;
                    if (call.string(1, sound) && vec3(call, 3, position) && finite(call, call.f32(6))
                        && finite(call, call.f32(7)) && target != nullptr)
                        api().playerPlaySound(target, sound.c_str(), position, call.f32(6), call.f32(7));
                }},
                {"players", "player-stop-sound", "Iiii:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    bool hasSound = false;
                    std::string sound;
                    if (optionalString(call, 1, hasSound, sound) && target != nullptr)
                        api().playerStopSound(target, hasSound ? sound.c_str() : nullptr);
                }},
                {"players", "player-chat", "Iii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    std::string message;
                    const bool read = call.string(1, message);
                    call.resultS32(read && target != nullptr && api().playerChat(target, message.c_str()) != 0);
                }},
                {"players", "player-execute-command", "Iii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    std::string line;
                    const bool read = call.string(1, line);
                    call.resultS32(read && target != nullptr && api().playerExecuteCommand(target, line.c_str()) != 0);
                }},
                // option<spawn-point>: discriminant, the position from 4, the dimension at 16
                {"players", "player-spawn-point", "Ii:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    FalconBlockPos position{};
                    FalconDimension dimension = 0;
                    const bool found = target != nullptr && api().playerSpawnPoint(target, &position, &dimension) != 0;
                    uint8_t buffer[20] = {};
                    buffer[0] = found ? 1 : 0;
                    if (found) {
                        const uint32_t fields[4] = {(uint32_t) position.x, (uint32_t) position.y, (uint32_t) position.z,
                                                    dimension};
                        std::memcpy(buffer + 4, fields, sizeof(fields));
                    }
                    call.write(call.u32(1), buffer, sizeof(buffer));
                }},
                {"players", "player-set-spawn-point", "Iiiii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    FalconLevel *destination = level(call, 1);
                    call.resultS32(target != nullptr && destination != nullptr
                                   && api().playerSetSpawnPoint(target, destination, blockPos(call, 2)) != 0);
                }},
                {"players", "player-clear-spawn-point", "I:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    if (target != nullptr)
                        api().playerClearSpawnPoint(target);
                }},
                {"players", "player-language", "Ii:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.returnString(1, target == nullptr ? "" : api().playerLanguage(target));
                }},
                {"players", "player-device-os", "I:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultS32(target == nullptr ? 0 : api().playerDeviceOs(target));
                }},
                {"players", "player-skin-id", "Ii:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.returnString(1, target == nullptr ? "" : api().playerSkinId(target));
                }},
                // skin-image: width, height, then the rgba list as pointer and length
                {"players", "player-skin-image", "Ii:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    uint32_t width = 0;
                    uint32_t height = 0;
                    uint32_t length = 0;
                    const uint8_t *data = target == nullptr ? nullptr
                                                            : api().playerSkinImage(target, &width, &height, &length);
                    uint32_t address = 0;
                    if (!call.lower(data, data == nullptr ? 0 : length, 1, address))
                        return;
                    const uint32_t fields[4] = {width, height, address, data == nullptr ? 0 : length};
                    call.write(call.u32(1), fields, sizeof(fields));
                }},
                // skin-id as pointer and length, then skin-image: width, height, the rgba list as pointer and length
                {"players", "player-set-skin", "Iiiiiii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    std::string skinId;
                    std::vector<uint8_t> rgba;
                    const bool read = call.string(1, skinId) && bytes(call, call.u32(5), call.u32(6), rgba);
                    call.resultS32(read && target != nullptr
                                   && api().playerSetSkin(target, skinId.c_str(), rgba.data(), (uint32_t) rgba.size(),
                                                          call.u32(3), call.u32(4))
                                              != 0);
                }},
                {"players", "player-set-camera", "IiiiFFFiFFFfi:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    std::string preset;
                    bool hasPosition = false;
                    bool hasRotation = false;
                    FalconVec3 position{};
                    FalconVec3 rotation{};
                    if (!call.string(1, preset) || !call.option(call.u32(3), hasPosition)
                        || !call.option(call.u32(7), hasRotation) || (hasPosition && !vec3(call, 4, position))
                        || (hasRotation && !vec3(call, 8, rotation)) || !finite(call, call.f32(11)))
                        return;
                    call.resultS32(target != nullptr
                                   && api().playerSetCamera(target, preset.c_str(), hasPosition ? &position : nullptr,
                                                            hasRotation ? &rotation : nullptr, call.f32(11),
                                                            call.u32(12)) != 0);
                }},
                {"players", "player-fade-camera", "Ifffi:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    if (!finite(call, call.f32(1)) || !finite(call, call.f32(2)) || !finite(call, call.f32(3)))
                        return;
                    call.resultS32(target != nullptr
                                   && api().playerFadeCamera(target, call.f32(1), call.f32(2), call.f32(3), call.u32(4))
                                              != 0);
                }},
                {"players", "player-clear-camera", "I:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    if (target != nullptr)
                        api().playerClearCamera(target);
                }},
                {"players", "player-item-cooldown", "Ii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    FalconItem *stack = item(call, 1);
                    call.resultS32(target == nullptr || stack == nullptr ? 0 : api().playerItemCooldown(target, stack));
                }},
                {"players", "player-start-item-cooldown", "Iii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    FalconItem *stack = item(call, 1);
                    call.resultS32(target != nullptr && stack != nullptr
                                   && api().playerStartItemCooldown(target, stack, call.s32(2)) != 0);
                }},
                {"players", "player-spawn-particle", "IiiFFF:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    std::string particle;
                    FalconVec3 position;
                    if (call.string(1, particle) && vec3(call, 3, position) && target != nullptr)
                        api().playerSpawnParticle(target, particle.c_str(), position);
                }},

                {"entities", "entity-set-plugin-drawn", "Ii:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    call.resultS32(target != nullptr && api().entitySetPluginDrawn(target, call.u32(1) != 0) != 0);
                }},
                {"entities", "entity-is-plugin-drawn", "I:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    call.resultS32(target != nullptr && api().entityIsPluginDrawn(target) != 0);
                }},
                {"entities", "entity-set-size", "Iff:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    const float width = call.f32(1);
                    const float height = call.f32(2);
                    if (finite(call, width) && finite(call, height))
                        call.resultS32(target != nullptr && api().entitySetSize(target, width, height) != 0);
                }},
                {"entities", "entity-set-max-health", "If:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    const float maximum = call.f32(1);
                    if (finite(call, maximum))
                        call.resultS32(target != nullptr && api().entitySetMaxHealth(target, maximum) != 0);
                }},
                {"entities", "entity-type", "Ii:", [](Call &call) {
                    FalconEntity *target = readEntity(call, call.u64(0));
                    call.returnString(1, target == nullptr ? "" : api().entityType(target));
                }},
                {"entities", "entity-runtime-id", "I:I", [](Call &call) {
                    FalconEntity *target = readEntity(call, call.u64(0));
                    call.resultS64(target == nullptr ? 0 : (int64_t) idOf(target));
                }},
                {"entities", "entity-level", "Ii:", [](Call &call) {
                    FalconEntity *target = readEntity(call, call.u64(0));
                    returnLevel(call, 1, target == nullptr ? nullptr : api().entityLevel(target));
                }},
                {"entities", "entity-position", "Ii:", [](Call &call) {
                    FalconEntity *target = readEntity(call, call.u64(0));
                    call.returnVec3(1, target == nullptr ? FalconVec3{} : api().entityPosition(target));
                }},
                {"entities", "entity-distance-squared", "II:F", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    FalconEntity *other = entity(call.u64(1));
                    call.resultF64(target == nullptr || other == nullptr ? -1.0 : api().entityDistanceSquared(target, other));
                }},
                {"entities", "entity-width", "I:f", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    call.resultF32(target == nullptr ? 0.0f : api().entityWidth(target));
                }},
                {"entities", "entity-height", "I:f", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    call.resultF32(target == nullptr ? 0.0f : api().entityHeight(target));
                }},
                {"entities", "entity-rotation", "Ii:", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    call.returnVec3(1, target == nullptr ? FalconVec3{} : api().entityRotation(target));
                }},
                {"entities", "entity-teleport", "IiiFFF:", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    bool hasLevel = false;
                    FalconVec3 position;
                    if (!call.option(call.u32(1), hasLevel) || !vec3(call, 3, position))
                        return;

                    // no level: the entity's own, like a null level in the c api; an unloaded level drops the move
                    FalconLevel *destination = hasLevel ? level(call, 2) : nullptr;
                    if (target != nullptr && (!hasLevel || destination != nullptr))
                        api().entityTeleport(target, destination, position);
                }},
                {"entities", "entity-motion", "Ii:", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    call.returnVec3(1, target == nullptr ? FalconVec3{} : api().entityMotion(target));
                }},
                {"entities", "entity-set-motion", "IFFF:", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    FalconVec3 motion;
                    if (vec3(call, 1, motion) && target != nullptr)
                        api().entitySetMotion(target, motion);
                }},
                {"entities", "entity-health", "I:f", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    call.resultF32(target == nullptr ? 0.0f : api().entityHealth(target));
                }},
                {"entities", "entity-max-health", "I:f", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    call.resultF32(target == nullptr ? 0.0f : api().entityMaxHealth(target));
                }},
                {"entities", "entity-set-health", "If:", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    if (finite(call, call.f32(1)) && target != nullptr)
                        api().entitySetHealth(target, call.f32(1));
                }},
                {"entities", "entity-immunity-ticks", "I:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    call.resultS32(target == nullptr ? 0 : api().entityImmunityTicks(target));
                }},
                {"entities", "entity-set-immunity-ticks", "Ii:", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    if (target != nullptr)
                        api().entitySetImmunityTicks(target, call.s32(1));
                }},
                {"entities", "entity-is-alive", "I:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    call.resultS32(target != nullptr && api().entityIsAlive(target) != 0);
                }},
                {"entities", "entity-damage", "IfiiiiI:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    const float amount = call.f32(1);
                    bool hasCause = false;
                    bool hasAttacker = false;
                    std::string cause;
                    const bool read = finite(call, amount) && optionalString(call, 2, hasCause, cause)
                                      && call.option(call.u32(5), hasAttacker);
                    FalconEntity *attacker = read && hasAttacker ? entity(call.u64(6)) : nullptr;
                    const bool valid = read && target != nullptr && (!hasAttacker || attacker != nullptr);
                    call.resultS32(valid && api().entityDamage(target, amount, hasCause ? cause.c_str() : nullptr,
                                                               attacker) != 0);
                }},
                {"entities", "entity-kill", "I:", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    if (target != nullptr)
                        api().entityKill(target);
                }},
                {"entities", "entity-remove", "I:", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    if (target != nullptr)
                        api().entityRemove(target);
                }},
                {"entities", "entity-name-tag", "Ii:", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    call.returnString(1, target == nullptr ? "" : api().entityNameTag(target));
                }},
                {"entities", "entity-set-name-tag", "Iii:", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    std::string nameTag;
                    if (call.string(1, nameTag) && target != nullptr)
                        api().entitySetNameTag(target, nameTag.c_str());
                }},
                {"entities", "entity-is-on-fire", "I:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    call.resultS32(target != nullptr && api().entityIsOnFire(target) != 0);
                }},
                {"entities", "entity-set-on-fire", "Ii:", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    if (target != nullptr)
                        api().entitySetOnFire(target, call.u32(1));
                }},
                {"entities", "entity-is-invisible", "I:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    call.resultS32(target != nullptr && api().entityIsInvisible(target) != 0);
                }},
                {"entities", "entity-set-invisible", "Ii:", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    if (target != nullptr)
                        api().entitySetInvisible(target, call.flag(1) ? 1 : 0);
                }},
                {"entities", "level-entity-count", "i:i", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    call.resultS32(target == nullptr ? 0 : (int32_t) api().levelEntityCount(target));
                }},
                {"entities", "level-entity", "iii:", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    returnEntity(call, 2, target == nullptr ? nullptr : api().levelEntity(target, call.u32(1)));
                }},
                {"entities", "entity-add-effect", "Iiiii:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    call.resultS32(target != nullptr
                                   && api().entityAddEffect(target, call.u32(1), call.s32(2), call.s32(3),
                                                            call.flag(4) ? 1 : 0) != 0);
                }},
                {"entities", "entity-remove-effect", "Ii:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    call.resultS32(target != nullptr && api().entityRemoveEffect(target, call.u32(1)) != 0);
                }},
                {"entities", "entity-effect", "Iii:", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    FalconEffect value{};
                    const bool found = target != nullptr && api().entityEffect(target, call.u32(1), &value) != 0;
                    returnOptionalEffect(call, 2, found, value);
                }},
                {"entities", "entity-effect-count", "I:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    call.resultS32(target == nullptr ? 0 : (int32_t) api().entityEffectCount(target));
                }},
                {"entities", "entity-effect-at", "Iii:", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    FalconEffect value{};
                    const bool found = target != nullptr && api().entityEffectAt(target, call.u32(1), &value) != 0;
                    returnOptionalEffect(call, 2, found, value);
                }},
                {"entities", "entity-clear-effects", "I:", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    if (target != nullptr)
                        api().entityClearEffects(target);
                }},
                {"entities", "entity-attribute-count", "I:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    call.resultS32(target == nullptr ? 0 : (int32_t) api().entityAttributeCount(target));
                }},
                {"entities", "entity-attribute-name", "Iii:", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    call.returnOptionalString(2, target == nullptr ? nullptr
                                                                   : api().entityAttributeName(target, call.u32(1)));
                }},
                {"entities", "entity-attribute", "Iiii:", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    std::string name;
                    if (!call.string(1, name))
                        return;
                    FalconAttribute value{};
                    const bool found = target != nullptr && api().entityAttribute(target, name.c_str(), &value) != 0;
                    returnOptionalAttribute(call, 3, found, value);
                }},
                {"entities", "entity-data", "Iiii:", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    std::string key;
                    if (!call.string(1, key))
                        return;
                    const char *value = target == nullptr ? nullptr : api().entityData(self(call), target, key.c_str());
                    call.returnOptionalString(3, value);
                }},
                {"entities", "entity-set-data", "Iiiiii:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    std::string key;
                    std::string value;
                    bool hasValue = false;
                    const bool read = call.string(1, key) && optionalString(call, 3, hasValue, value);
                    call.resultS32(read && target != nullptr
                                   && api().entitySetData(self(call), target, key.c_str(),
                                                          hasValue ? value.c_str() : nullptr) != 0);
                }},
                {"entities", "entity-data-count", "I:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    call.resultS32(target == nullptr ? 0 : (int32_t) api().entityDataCount(self(call), target));
                }},
                {"entities", "entity-data-key", "Iii:", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    const uint32_t index = call.u32(1);
                    const char *key = target == nullptr ? nullptr : api().entityDataKey(self(call), target, index);
                    call.returnOptionalString(2, key);
                }},
                {"entities", "entity-nbt", "Ii:", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    uint32_t length = 0;
                    const uint8_t *data = target == nullptr ? nullptr : api().entityNbt(target, &length);
                    call.returnBytes(1, data, data == nullptr ? 0 : length);
                }},
                {"entities", "entity-set-nbt", "Iii:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    std::vector<uint8_t> data;
                    const bool read = bytes(call, call.u32(1), call.u32(2), data);
                    call.resultS32(read && target != nullptr
                                   && api().entitySetNbt(target, data.data(), (uint32_t) data.size()) != 0);
                }},
                {"entities", "entity-equipment", "Iii:", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    returnFilledItem(call, 2, target == nullptr ? nullptr : api().entityEquipment(target, call.u32(1)));
                }},
                {"entities", "entity-set-equipment", "Iiii:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    FalconItem *value = nullptr;
                    call.resultS32(optionalItem(call, 2, value) && target != nullptr
                                   && api().entitySetEquipment(target, call.u32(1), value) != 0);
                }},
                {"entities", "entity-vehicle", "Ii:", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    returnEntity(call, 1, target == nullptr ? nullptr : api().entityVehicle(target));
                }},
                {"entities", "entity-passenger-count", "I:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    call.resultS32(target == nullptr ? 0 : (int32_t) api().entityPassengerCount(target));
                }},
                {"entities", "entity-passenger", "Iii:", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    returnEntity(call, 2, target == nullptr ? nullptr : api().entityPassenger(target, call.u32(1)));
                }},
                {"entities", "entity-mount", "II:i", [](Call &call) {
                    FalconEntity *rider = entity(call.u64(0));
                    FalconEntity *vehicle = entity(call.u64(1));
                    call.resultS32(rider != nullptr && vehicle != nullptr && api().entityMount(rider, vehicle) != 0);
                }},
                {"entities", "entity-dismount", "I:", [](Call &call) {
                    FalconEntity *rider = entity(call.u64(0));
                    if (rider != nullptr)
                        api().entityDismount(rider);
                }},
                {"entities", "entity-eject-passengers", "I:", [](Call &call) {
                    FalconEntity *vehicle = entity(call.u64(0));
                    if (vehicle != nullptr)
                        api().entityEjectPassengers(vehicle);
                }},
                {"entities", "entity-tag-count", "I:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    call.resultS32(target == nullptr ? 0 : (int32_t) api().entityTagCount(target));
                }},
                {"entities", "entity-tag", "Iii:", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    call.returnOptionalString(2, target == nullptr ? nullptr : api().entityTag(target, call.u32(1)));
                }},
                {"entities", "entity-has-tag", "Iii:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    std::string tag;
                    const bool read = call.string(1, tag);
                    call.resultS32(read && target != nullptr && api().entityHasTag(target, tag.c_str()) != 0);
                }},
                {"entities", "entity-add-tag", "Iii:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    std::string tag;
                    const bool read = call.string(1, tag);
                    call.resultS32(read && target != nullptr && api().entityAddTag(target, tag.c_str()) != 0);
                }},
                {"entities", "entity-remove-tag", "Iii:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    std::string tag;
                    const bool read = call.string(1, tag);
                    call.resultS32(read && target != nullptr && api().entityRemoveTag(target, tag.c_str()) != 0);
                }},
                {"entities", "entity-attack-target", "Ii:", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    returnEntity(call, 1, target == nullptr ? nullptr : api().entityAttackTarget(target));
                }},
                {"entities", "entity-set-attack-target", "IiI:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    bool hasVictim = false;
                    if (!call.option(call.u32(1), hasVictim))
                        return;
                    FalconEntity *victim = hasVictim ? entity(call.u64(2)) : nullptr;
                    const bool valid = target != nullptr && (!hasVictim || victim != nullptr);
                    call.resultS32(valid && api().entitySetAttackTarget(target, victim) != 0);
                }},
                {"entities", "entity-set-attribute", "Iiif:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    std::string name;
                    const bool read = call.string(1, name) && finite(call, call.f32(3));
                    call.resultS32(read && target != nullptr
                                   && api().entitySetAttribute(target, name.c_str(), call.f32(3)) != 0);
                }},

                {"levels", "server-level", "ii:", [](Call &call) {
                    returnLevel(call, 1, api().serverLevel(call.u32(0)));
                }},
                {"levels", "level-dimension", "i:i", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    call.resultS32(target == nullptr ? 0 : (int32_t) api().levelDimension(target));
                }},
                {"levels", "level-name", "ii:", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    call.returnString(1, target == nullptr ? "" : api().levelName(target));
                }},
                {"levels", "level-get-block", "iiiii:", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    call.returnString(4, target == nullptr ? "" : api().levelGetBlock(target, blockPos(call, 1)));
                }},
                {"levels", "level-get-block-states", "iiiii:", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    call.returnString(4, target == nullptr ? "" : api().levelGetBlockStates(target, blockPos(call, 1)));
                }},
                {"levels", "level-set-block", "iiiiiiiii:i", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    const FalconBlockPos position = blockPos(call, 1);
                    std::string name;
                    std::string states;
                    bool hasStates = false;
                    const bool read = call.string(4, name) && optionalString(call, 6, hasStates, states);
                    call.resultS32(read && target != nullptr
                                   && api().levelSetBlock(target, position, name.c_str(),
                                                          hasStates ? states.c_str() : nullptr) != 0);
                }},
                {"levels", "level-break-block", "iiiii:i", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    const FalconBlockPos position = blockPos(call, 1);
                    const int drop = call.flag(4) ? 1 : 0;
                    call.resultS32(target != nullptr && api().levelBreakBlock(target, position, drop) != 0);
                }},
                {"levels", "level-is-chunk-loaded", "iii:i", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    const int32_t chunkX = call.s32(1);
                    const int32_t chunkZ = call.s32(2);
                    call.resultS32(target != nullptr && api().levelIsChunkLoaded(target, chunkX, chunkZ) != 0);
                }},
                {"levels", "level-highest-block-y", "iii:i", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    const int32_t x = call.s32(1);
                    const int32_t z = call.s32(2);
                    call.resultS32(target == nullptr ? 0 : api().levelHighestBlockY(target, x, z));
                }},
                {"levels", "level-min-height", "i:i", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    call.resultS32(target == nullptr ? 0 : api().levelMinHeight(target));
                }},
                {"levels", "level-max-height", "i:i", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    call.resultS32(target == nullptr ? 0 : api().levelMaxHeight(target));
                }},
                {"levels", "level-top-block-y", "iiiii:", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    int32_t y = 0;
                    const bool found = target != nullptr
                        && api().levelTopBlockY(target, call.s32(1), call.s32(2), call.flag(3) ? 1 : 0, &y) != 0;
                    returnOptionalS32(call, 4, found, y);
                }},
                {"levels", "level-time", "i:I", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    call.resultS64(target == nullptr ? 0 : api().levelTime(target));
                }},
                {"levels", "level-set-time", "iI:", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    if (target != nullptr)
                        api().levelSetTime(target, call.s64(1));
                }},
                {"levels", "level-is-raining", "i:i", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    call.resultS32(target != nullptr && api().levelIsRaining(target) != 0);
                }},
                {"levels", "level-set-raining", "ii:", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    if (target != nullptr)
                        api().levelSetRaining(target, call.flag(1) ? 1 : 0);
                }},
                {"levels", "level-is-thundering", "i:i", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    call.resultS32(target != nullptr && api().levelIsThundering(target) != 0);
                }},
                {"levels", "level-set-thundering", "ii:", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    if (target != nullptr)
                        api().levelSetThundering(target, call.flag(1) ? 1 : 0);
                }},
                {"levels", "level-spawn-position", "ii:", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    call.returnVec3(1, target == nullptr ? FalconVec3{} : api().levelSpawnPosition(target));
                }},
                {"levels", "level-spawn-entity", "iiiFFFi:", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    std::string identifier;
                    FalconVec3 position;
                    if (!call.string(1, identifier) || !vec3(call, 3, position))
                        return;
                    returnEntity(call, 6, target == nullptr ? nullptr
                                                            : api().levelSpawnEntity(target, identifier.c_str(),
                                                                                     position));
                }},
                {"levels", "level-drop-item", "iFFFi:", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    FalconItem *dropped = item(call, 4);
                    FalconVec3 position;
                    if (vec3(call, 1, position) && target != nullptr && dropped != nullptr)
                        api().levelDropItem(target, position, dropped);
                }},
                {"levels", "level-strike-lightning", "iFFF:", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    FalconVec3 position;
                    if (vec3(call, 1, position) && target != nullptr)
                        api().levelStrikeLightning(target, position);
                }},
                {"levels", "level-create-explosion", "iFFFfi:", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    FalconVec3 position;
                    if (vec3(call, 1, position) && finite(call, call.f32(4)) && target != nullptr)
                        api().levelCreateExplosion(target, position, call.f32(4), call.flag(5) ? 1 : 0);
                }},
                {"levels", "server-world-count", ":i", [](Call &call) {
                    call.resultS32((int32_t) api().serverWorldCount());
                }},
                {"levels", "server-world-name", "ii:", [](Call &call) {
                    call.returnOptionalString(1, api().serverWorldName(call.u32(0)));
                }},
                {"levels", "server-default-world-name", "i:", [](Call &call) {
                    call.returnString(0, api().serverDefaultWorldName());
                }},
                {"levels", "world-level", "iiii:", [](Call &call) {
                    std::string name;
                    if (call.string(0, name))
                        returnLevel(call, 3, api().worldLevel(name.c_str(), call.u32(2)));
                }},
                {"levels", "server-load-world", "iiiiii:i", [](Call &call) {
                    const int create = call.flag(2) ? 1 : 0;
                    std::string name;
                    std::string seed;
                    bool hasSeed = false;
                    const bool read = call.string(0, name) && optionalString(call, 3, hasSeed, seed);
                    call.resultS32(read && api().serverLoadWorld(name.c_str(), create,
                                                                 hasSeed ? seed.c_str() : nullptr) != 0);
                }},
                {"levels", "server-create-world", "iiiiiii:i", [](Call &call) {
                    std::string name;
                    std::string seed;
                    std::string generator;
                    bool hasSeed = false;
                    const bool read = call.string(0, name) && optionalString(call, 2, hasSeed, seed)
                                      && call.string(5, generator);
                    call.resultS32(read && api().serverCreateWorld(name.c_str(), hasSeed ? seed.c_str() : nullptr,
                                                                   generator.c_str()) != 0);
                }},
                {"levels", "server-unload-world", "ii:i", [](Call &call) {
                    std::string name;
                    const bool read = call.string(0, name);
                    call.resultS32(read && api().serverUnloadWorld(name.c_str()) != 0);
                }},
                {"levels", "level-play-sound", "iiiFFFff:", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    std::string sound;
                    FalconVec3 position;
                    if (call.string(1, sound) && vec3(call, 3, position) && finite(call, call.f32(6))
                        && finite(call, call.f32(7)) && target != nullptr)
                        api().levelPlaySound(target, sound.c_str(), position, call.f32(6), call.f32(7));
                }},
                {"levels", "level-container-size", "iiii:i", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    const FalconBlockPos position = blockPos(call, 1);
                    call.resultS32(target == nullptr ? 0 : (int32_t) api().levelContainerSize(target, position));
                }},
                {"levels", "level-container-item", "iiiiii:", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    returnFilledItem(call, 5, target == nullptr ? nullptr
                                                                : api().levelContainerItem(target, blockPos(call, 1),
                                                                                           call.u32(4)));
                }},
                {"levels", "level-set-container-item", "iiiiiii:i", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    FalconItem *value = nullptr;
                    call.resultS32(optionalItem(call, 5, value) && target != nullptr
                                   && api().levelSetContainerItem(target, blockPos(call, 1), call.u32(4), value) != 0);
                }},
                {"levels", "level-sign-text", "iiiiii:", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    call.returnOptionalString(5, target == nullptr ? nullptr
                                                                   : api().levelSignText(target, blockPos(call, 1),
                                                                                         call.u32(4)));
                }},
                {"levels", "level-set-sign-text", "iiiiiii:i", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    std::string text;
                    const bool read = call.string(5, text);
                    const FalconBlockPos position = blockPos(call, 1);
                    call.resultS32(read && target != nullptr
                                   && api().levelSetSignText(target, position, call.u32(4), text.c_str()) != 0);
                }},
                {"levels", "level-game-rule-count", "i:i", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    call.resultS32(target == nullptr ? 0 : (int32_t) api().levelGameRuleCount(target));
                }},
                {"levels", "level-game-rule-name", "iii:", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    const uint32_t index = call.u32(1);
                    call.returnOptionalString(2, target == nullptr ? nullptr : api().levelGameRuleName(target, index));
                }},
                {"levels", "level-game-rule", "iiii:", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    std::string name;
                    if (!call.string(1, name))
                        return;
                    const char *value = target == nullptr ? nullptr : api().levelGameRule(target, name.c_str());
                    call.returnOptionalString(3, value);
                }},
                {"levels", "level-set-game-rule", "iiiii:i", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    std::string name;
                    std::string value;
                    const bool read = call.string(1, name) && call.string(3, value);
                    call.resultS32(read && target != nullptr
                                   && api().levelSetGameRule(target, name.c_str(), value.c_str()) != 0);
                }},
                {"levels", "level-biome", "iiiii:", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    call.returnString(4, target == nullptr ? nullptr : api().levelBiome(target, blockPos(call, 1)));
                }},
                // option<block-hit>: discriminant, block and face from 8, position from 24, distance at 48
                {"levels", "level-raycast-block", "iFFFFFFFiii:", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    FalconVec3 origin;
                    FalconVec3 direction;
                    if (!vec3(call, 1, origin) || !vec3(call, 4, direction) || !finite(call, call.f64(7)))
                        return;
                    FalconBlockHit hit{};
                    const int liquids = call.flag(8) ? 1 : 0;
                    const int passable = call.flag(9) ? 1 : 0;
                    const bool found = target != nullptr
                                       && api().levelRaycastBlock(target, origin, direction, call.f64(7), liquids,
                                                                  passable, &hit) != 0;
                    uint8_t buffer[56] = {};
                    buffer[0] = found ? 1 : 0;
                    if (found) {
                        const int32_t block[4] = {hit.block.x, hit.block.y, hit.block.z, (int32_t) hit.face};
                        const double rest[4] = {hit.position.x, hit.position.y, hit.position.z, hit.distance};
                        std::memcpy(buffer + 8, block, sizeof(block));
                        std::memcpy(buffer + 24, rest, sizeof(rest));
                    }
                    call.write(call.u32(10), buffer, sizeof(buffer));
                }},
                // option<entity-hit>: discriminant, the entity at 8, the distance at 16
                {"levels", "level-raycast-entity", "iFFFFFFFiIi:", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    FalconVec3 origin;
                    FalconVec3 direction;
                    bool hasExcept = false;
                    if (!vec3(call, 1, origin) || !vec3(call, 4, direction) || !finite(call, call.f64(7))
                        || !call.option(call.u32(8), hasExcept))
                        return;
                    FalconEntity *except = hasExcept ? entity(call.u64(9)) : nullptr;
                    double distance = 0.0;
                    FalconEntity *hit = target == nullptr ? nullptr
                                                          : api().levelRaycastEntity(target, origin, direction,
                                                                                     call.f64(7), except, &distance);
                    uint8_t buffer[24] = {};
                    buffer[0] = hit != nullptr ? 1 : 0;
                    if (hit != nullptr) {
                        const uint64_t id = idOf(hit);
                        std::memcpy(buffer + 8, &id, 8);
                        std::memcpy(buffer + 16, &distance, 8);
                    }
                    call.write(call.u32(10), buffer, sizeof(buffer));
                }},
                {"levels", "level-collision-boxes", "iFFFFFFi:", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    FalconVec3 lower;
                    FalconVec3 upper;
                    if (!vec3(call, 1, lower) || !vec3(call, 4, upper))
                        return;
                    if (target == nullptr) {
                        returnList(call, 7, nullptr, 0, sizeof(FalconBox), alignof(FalconBox));
                        return;
                    }
                    if (!collisionBounds(lower, upper)) {
                        call.fail("collision query is too large");
                        return;
                    }

                    static_assert(sizeof(FalconBox) == 48 && alignof(FalconBox) == 8);
                    std::vector<FalconBox> boxes(64);
                    uint32_t count = api().levelCollisionBoxes(target, lower, upper, boxes.data(), (uint32_t) boxes.size());
                    if (count > boxes.size()) {
                        boxes.resize(count);
                        count = api().levelCollisionBoxes(target, lower, upper, boxes.data(), (uint32_t) boxes.size());
                    }
                    returnList(call, 7, boxes.data(), std::min(count, (uint32_t) boxes.size()), sizeof(FalconBox),
                               alignof(FalconBox));
                }},
                {"levels", "level-entities-in-box", "iFFFFFFi:", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    FalconVec3 low;
                    FalconVec3 high;
                    if (!vec3(call, 1, low) || !vec3(call, 4, high))
                        return;
                    std::vector<FalconEntity *> found;
                    if (target != nullptr) {
                        found.resize(api().levelEntitiesInBox(target, low, high, nullptr, 0));
                        const uint32_t capacity = (uint32_t) found.size();
                        const uint32_t count = api().levelEntitiesInBox(target, low, high, found.data(), capacity);
                        found.resize(std::min(count, capacity));
                    }
                    std::vector<uint64_t> ids;
                    for (FalconEntity *value: found)
                        ids.push_back(idOf(value));
                    uint32_t address = 0;
                    if (!call.lower(ids.data(), ids.size() * sizeof(uint64_t), 8, address))
                        return;
                    const uint32_t pair[2] = {address, (uint32_t) ids.size()};
                    call.write(call.u32(7), pair, sizeof(pair));
                }},
                {"levels", "level-place-structure", "iiiiiiiiif:i", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    std::string structure;
                    if (!call.string(1, structure) || !finite(call, call.f32(9)))
                        return;
                    const FalconBlockPos position = blockPos(call, 3);
                    call.resultS32(target != nullptr
                                   && api().levelPlaceStructure(target, structure.c_str(), position, call.u32(6),
                                                                call.u32(7), call.flag(8) ? 1 : 0, call.f32(9)) != 0);
                }},
                {"levels", "level-add-ticking-area", "iiiiiiiiii:i", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    std::string name;
                    if (!call.string(1, name))
                        return;
                    const FalconBlockPos low = blockPos(call, 3);
                    const FalconBlockPos high = blockPos(call, 6);
                    call.resultS32(target != nullptr
                                   && api().levelAddTickingArea(target, name.c_str(), low, high, call.flag(9) ? 1 : 0)
                                              != 0);
                }},
                {"levels", "level-remove-ticking-area", "iii:i", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    std::string name;
                    const bool read = call.string(1, name);
                    call.resultS32(read && target != nullptr
                                   && api().levelRemoveTickingArea(target, name.c_str()) != 0);
                }},
                {"levels", "level-ticking-area-count", "i:i", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    call.resultS32(target == nullptr ? 0 : (int32_t) api().levelTickingAreaCount(target));
                }},
                {"levels", "level-ticking-area-name", "iii:", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    call.returnOptionalString(2, target == nullptr ? nullptr
                                                                   : api().levelTickingAreaName(target, call.u32(1)));
                }},
                {"levels", "level-spawn-particle", "iiiFFF:", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    std::string particle;
                    FalconVec3 position;
                    if (call.string(1, particle) && vec3(call, 3, position) && target != nullptr)
                        api().levelSpawnParticle(target, particle.c_str(), position);
                }},

                {"scoreboard", "scoreboard-add-objective", "iiii:i", [](Call &call) {
                    std::string name;
                    std::string displayName;
                    const bool read = call.string(0, name) && call.string(2, displayName);
                    call.resultS32(read && api().scoreboardAddObjective(name.c_str(), displayName.c_str()) != 0);
                }},
                {"scoreboard", "scoreboard-remove-objective", "ii:i", [](Call &call) {
                    std::string name;
                    call.resultS32(call.string(0, name) && api().scoreboardRemoveObjective(name.c_str()) != 0);
                }},
                {"scoreboard", "scoreboard-objective-count", ":i", [](Call &call) {
                    call.resultS32((int32_t) api().scoreboardObjectiveCount());
                }},
                {"scoreboard", "scoreboard-objective-name", "ii:", [](Call &call) {
                    call.returnOptionalString(1, api().scoreboardObjectiveName(call.u32(0)));
                }},
                {"scoreboard", "scoreboard-objective-display-name", "iii:", [](Call &call) {
                    std::string objective;
                    if (call.string(0, objective))
                        call.returnOptionalString(2, api().scoreboardObjectiveDisplayName(objective.c_str()));
                }},
                {"scoreboard", "scoreboard-entity-score", "iiIi:", [](Call &call) {
                    std::string objective;
                    if (!call.string(0, objective))
                        return;
                    FalconEntity *target = entity(call.u64(2));
                    int32_t score = 0;
                    const bool found = target != nullptr
                                       && api().scoreboardEntityScore(objective.c_str(), target, &score) != 0;
                    returnOptionalS32(call, 3, found, score);
                }},
                {"scoreboard", "scoreboard-set-entity-score", "iiIi:i", [](Call &call) {
                    std::string objective;
                    FalconEntity *target = entity(call.u64(2));
                    const bool read = call.string(0, objective);
                    call.resultS32(read && target != nullptr
                                   && api().scoreboardSetEntityScore(objective.c_str(), target, call.s32(3)) != 0);
                }},
                {"scoreboard", "scoreboard-reset-entity-score", "iiI:i", [](Call &call) {
                    std::string objective;
                    FalconEntity *target = entity(call.u64(2));
                    const bool read = call.string(0, objective);
                    call.resultS32(read && target != nullptr
                                   && api().scoreboardResetEntityScore(objective.c_str(), target) != 0);
                }},
                {"scoreboard", "scoreboard-fake-player-score", "iiiii:", [](Call &call) {
                    std::string objective;
                    std::string name;
                    if (!call.string(0, objective) || !call.string(2, name))
                        return;
                    int32_t score = 0;
                    const bool found = api().scoreboardFakePlayerScore(objective.c_str(), name.c_str(), &score) != 0;
                    returnOptionalS32(call, 4, found, score);
                }},
                {"scoreboard", "scoreboard-set-fake-player-score", "iiiii:i", [](Call &call) {
                    std::string objective;
                    std::string name;
                    const bool read = call.string(0, objective) && call.string(2, name);
                    call.resultS32(read
                                   && api().scoreboardSetFakePlayerScore(objective.c_str(), name.c_str(),
                                                                         call.s32(4)) != 0);
                }},
                {"scoreboard", "scoreboard-reset-fake-player-score", "iiii:i", [](Call &call) {
                    std::string objective;
                    std::string name;
                    const bool read = call.string(0, objective) && call.string(2, name);
                    call.resultS32(read && api().scoreboardResetFakePlayerScore(objective.c_str(), name.c_str()) != 0);
                }},
                {"scoreboard", "scoreboard-score-count", "ii:i", [](Call &call) {
                    std::string objective;
                    call.resultS32(call.string(0, objective) ? (int32_t) api().scoreboardScoreCount(objective.c_str())
                                                             : 0);
                }},
                // option<score-entry>: discriminant, then name pointer and length, then the value
                {"scoreboard", "scoreboard-score-at", "iiii:", [](Call &call) {
                    std::string objective;
                    if (!call.string(0, objective))
                        return;
                    int32_t score = 0;
                    const char *found = api().scoreboardScoreAt(objective.c_str(), call.u32(2), &score);
                    const uint32_t result = call.u32(3);
                    const uint8_t present = found != nullptr ? 1 : 0;
                    if (found == nullptr) {
                        call.write(result, &present, 1);
                        return;
                    }
                    const std::string name(found);
                    uint32_t address = 0;
                    if (!call.lower(name.data(), name.size(), 1, address))
                        return;
                    const uint32_t fields[3] = {address, (uint32_t) name.size(), (uint32_t) score};
                    if (call.write(result, &present, 1))
                        call.write(result + 4, fields, sizeof(fields));
                }},
                {"scoreboard", "scoreboard-score-entity", "iiii:", [](Call &call) {
                    std::string objective;
                    if (call.string(0, objective))
                        returnEntity(call, 3, api().scoreboardScoreEntity(objective.c_str(), call.u32(2)));
                }},
                {"scoreboard", "scoreboard-set-display", "iiiii:i", [](Call &call) {
                    bool hasObjective = false;
                    std::string objective;
                    if (!optionalString(call, 1, hasObjective, objective))
                        return;
                    call.resultS32(api().scoreboardSetDisplay(call.u32(0), hasObjective ? objective.c_str() : nullptr,
                                                              call.flag(4) ? 1 : 0) != 0);
                }},
                {"scoreboard", "scoreboard-display-objective", "ii:", [](Call &call) {
                    call.returnOptionalString(1, api().scoreboardDisplayObjective(call.u32(0)));
                }},

                {"items", "item-create", "iiii:", [](Call &call) {
                    std::string identifier;
                    if (call.string(0, identifier))
                        returnItem(call, 3, api().itemCreate(identifier.c_str(), call.u32(2)), true);
                }},
                {"items", "item-copy", "ii:", [](Call &call) {
                    FalconItem *source = item(call, 0);
                    returnItem(call, 1, source == nullptr ? nullptr : api().itemCopy(source), true);
                }},
                {"items", "item-is-empty", "i:i", [](Call &call) {
                    call.resultS32(api().itemIsEmpty(item(call, 0)) != 0);
                }},
                {"items", "item-network-id", "ii:", [](Call &call) {
                    FalconItem *target = item(call, 0);
                    int32_t ids[2]{};
                    if (target != nullptr)
                        ids[0] = api().itemNetworkId(target, &ids[1]);
                    call.write(call.u32(1), ids, sizeof(ids));
                }},
                {"items", "item-identifier", "ii:", [](Call &call) {
                    call.returnString(1, api().itemIdentifier(item(call, 0)));
                }},
                {"items", "item-count", "i:i", [](Call &call) {
                    call.resultS32((int32_t) api().itemCount(item(call, 0)));
                }},
                {"items", "item-max-stack-size", "i:i", [](Call &call) {
                    call.resultS32((int32_t) api().itemMaxStackSize(item(call, 0)));
                }},
                {"items", "item-max-durability", "i:i", [](Call &call) {
                    call.resultS32((int32_t) api().itemMaxDurability(item(call, 0)));
                }},
                {"items", "item-set-count", "ii:", [](Call &call) {
                    api().itemSetCount(item(call, 0), call.u32(1));
                }},
                {"items", "item-damage", "i:i", [](Call &call) {
                    call.resultS32(api().itemDamage(item(call, 0)));
                }},
                {"items", "item-set-damage", "ii:", [](Call &call) {
                    api().itemSetDamage(item(call, 0), call.s32(1));
                }},
                {"items", "item-custom-name", "ii:", [](Call &call) {
                    call.returnOptionalString(1, api().itemCustomName(item(call, 0)));
                }},
                {"items", "item-set-custom-name", "iiii:", [](Call &call) {
                    bool present = false;
                    std::string name;
                    if (optionalString(call, 1, present, name))
                        api().itemSetCustomName(item(call, 0), present ? name.c_str() : nullptr);
                }},
                {"items", "item-lore-count", "i:i", [](Call &call) {
                    call.resultS32((int32_t) api().itemLoreCount(item(call, 0)));
                }},
                {"items", "item-lore", "iii:", [](Call &call) {
                    call.returnOptionalString(2, api().itemLore(item(call, 0), call.u32(1)));
                }},
                {"items", "item-set-lore", "iii:", [](Call &call) {
                    std::vector<std::string> lines;
                    if (!call.stringList(call.u32(1), call.u32(2), lines))
                        return;

                    std::vector<const char *> pointers;
                    pointers.reserve(lines.size());
                    for (const std::string &line: lines)
                        pointers.push_back(line.c_str());
                    api().itemSetLore(item(call, 0), pointers.data(), (uint32_t) pointers.size());
                }},
                {"items", "item-enchantment-level", "ii:i", [](Call &call) {
                    call.resultS32(api().itemEnchantmentLevel(item(call, 0), call.u32(1)));
                }},
                {"items", "item-set-enchantment-level", "iii:", [](Call &call) {
                    api().itemSetEnchantmentLevel(item(call, 0), call.u32(1), call.s32(2));
                }},
                {"items", "item-data", "iiii:", [](Call &call) {
                    FalconItem *target = item(call, 0);
                    std::string key;
                    if (!call.string(1, key))
                        return;
                    const char *value = target == nullptr ? nullptr : api().itemData(self(call), target, key.c_str());
                    call.returnOptionalString(3, value);
                }},
                {"items", "item-set-data", "iiiiii:i", [](Call &call) {
                    FalconItem *target = item(call, 0);
                    std::string key;
                    std::string value;
                    bool hasValue = false;
                    const bool read = call.string(1, key) && optionalString(call, 3, hasValue, value);
                    call.resultS32(read && target != nullptr
                                   && api().itemSetData(self(call), target, key.c_str(),
                                                        hasValue ? value.c_str() : nullptr) != 0);
                }},
                {"items", "item-data-count", "i:i", [](Call &call) {
                    FalconItem *target = item(call, 0);
                    call.resultS32(target == nullptr ? 0 : (int32_t) api().itemDataCount(self(call), target));
                }},
                {"items", "item-data-key", "iii:", [](Call &call) {
                    FalconItem *target = item(call, 0);
                    const char *key = target == nullptr ? nullptr : api().itemDataKey(self(call), target, call.u32(1));
                    call.returnOptionalString(2, key);
                }},
                {"items", "item-nbt", "ii:", [](Call &call) {
                    FalconItem *target = item(call, 0);
                    uint32_t length = 0;
                    const uint8_t *data = target == nullptr ? nullptr : api().itemNbt(target, &length);
                    call.returnBytes(1, data, data == nullptr ? 0 : length);
                }},
                {"items", "item-set-nbt", "iii:i", [](Call &call) {
                    FalconItem *target = item(call, 0);
                    std::vector<uint8_t> data;
                    const bool read = bytes(call, call.u32(1), call.u32(2), data);
                    call.resultS32(read && target != nullptr
                                   && api().itemSetNbt(target, data.data(), (uint32_t) data.size()) != 0);
                }},
                {"items", "player-inventory-size", "I:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultS32(target == nullptr ? 0 : (int32_t) api().playerInventorySize(target));
                }},
                {"items", "player-inventory-item", "Iii:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    returnItem(call, 2, target == nullptr ? nullptr : api().playerInventoryItem(target, call.u32(1)),
                               true);
                }},
                {"items", "player-set-inventory-item", "Iiii:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    FalconItem *value = nullptr;
                    if (optionalItem(call, 2, value) && target != nullptr)
                        api().playerSetInventoryItem(target, call.u32(1), value);
                }},
                {"items", "player-give-item", "Ii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    FalconItem *given = item(call, 1);
                    call.resultS32(target != nullptr && api().playerGiveItem(target, given) != 0);
                }},
                {"items", "player-selected-slot", "I:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultS32(target == nullptr ? 0 : (int32_t) api().playerSelectedSlot(target));
                }},
                {"items", "player-set-selected-slot", "Ii:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    if (target != nullptr)
                        api().playerSetSelectedSlot(target, call.u32(1));
                }},
                {"items", "player-armor-item", "Iii:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    uint32_t slot = 0;
                    if (call.choice(1, 4, slot))
                        returnItem(call, 2, target == nullptr ? nullptr : api().playerArmorItem(target, slot), true);
                }},
                {"items", "player-set-armor-item", "Iiii:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    uint32_t slot = 0;
                    FalconItem *value = nullptr;
                    if (call.choice(1, 4, slot) && optionalItem(call, 2, value) && target != nullptr)
                        api().playerSetArmorItem(target, slot, value);
                }},
                {"items", "player-offhand-item", "Ii:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    returnItem(call, 1, target == nullptr ? nullptr : api().playerOffhandItem(target), true);
                }},
                {"items", "player-set-offhand-item", "Iii:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    FalconItem *value = nullptr;
                    if (optionalItem(call, 1, value) && target != nullptr)
                        api().playerSetOffhandItem(target, value);
                }},
                {"items", "player-clear-inventory", "I:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    if (target != nullptr)
                        api().playerClearInventory(target);
                }},
                {"items", "player-ender-chest-size", "I:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultS32(target == nullptr ? 0 : (int32_t) api().playerEnderChestSize(target));
                }},
                {"items", "player-ender-chest-item", "Iii:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    FalconItem *found = target == nullptr ? nullptr : api().playerEnderChestItem(target, call.u32(1));
                    returnFilledItem(call, 2, found);
                }},
                {"items", "player-set-ender-chest-item", "Iiii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    FalconItem *value = nullptr;
                    call.resultS32(optionalItem(call, 2, value) && target != nullptr
                                   && api().playerSetEnderChestItem(target, call.u32(1), value) != 0);
                }},

                {"events", "subscribe", "iii:I", [](Call &call) {
                    const uint32_t type = call.u32(0);
                    const bool ignoreCancelled = call.flag(2);
                    uint32_t priority = 0;
                    if (call.choice(1, 6, priority))
                        call.resultS64((int64_t) call.plugin().subscribeEvent(type, priority, ignoreCancelled));
                }},
                {"events", "subscribe-custom-event", "iiii:I", [](Call &call) {
                    const bool ignoreCancelled = call.flag(3);
                    uint32_t priority = 0;
                    std::string name;
                    if (call.string(0, name) && call.choice(2, 6, priority))
                        call.resultS64((int64_t) call.plugin().subscribeEvent(FALCON_EVENT_CUSTOM, priority,
                                                                             ignoreCancelled, &name));
                }},
                {"events", "unsubscribe", "I:", [](Call &call) {
                    call.plugin().unsubscribeEvent(call.u64(0));
                }},
                {"events", "fire-custom-event", "iiiiii:", [](Call &call) {
                    const bool cancellable = call.flag(4);
                    const uint32_t result = call.u32(5);
                    std::string name;
                    std::string data;
                    if (!call.string(0, name) || !call.string(2, data))
                        return;

                    const auto returned = PluginServerApi::fireCustomEventText(self(call), name, data, cancellable);
                    const uint8_t cancelledByte = returned && returned->mCancelled ? 1 : 0;
                    call.returnOptionalString(5, returned ? std::optional<std::string_view>(returned->mData)
                                                          : std::nullopt);
                    if (!call.failed())
                        call.write(result + 12, &cancelledByte, 1);
                }},

                {"event", "event-type", ":i", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.resultS32(current == nullptr ? 0 : (int32_t) api().eventType(current));
                }},
                {"event", "event-is-cancellable", ":i", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.resultS32(current != nullptr && api().eventIsCancellable(current) != 0);
                }},
                {"event", "event-is-cancelled", ":i", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.resultS32(current != nullptr && api().eventIsCancelled(current) != 0);
                }},
                {"event", "event-set-cancelled", "i:", [](Call &call) {
                    FalconEvent *current = event(call);
                    if (current != nullptr)
                        api().eventSetCancelled(current, call.flag(0) ? 1 : 0);
                }},
                {"event", "event-player", "i:", [](Call &call) {
                    FalconEvent *current = event(call);
                    returnPlayer(call, 0, current == nullptr ? nullptr : api().eventPlayer(current));
                }},
                {"event", "event-message", "i:", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.returnOptionalString(0, current == nullptr ? nullptr : api().eventMessage(current));
                }},
                {"event", "event-chat-channel", "i:", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.returnOptionalString(0, current == nullptr ? nullptr : api().eventChatChannel(current));
                }},
                {"event", "event-set-message", "ii:", [](Call &call) {
                    FalconEvent *current = event(call);
                    std::string message;
                    if (call.string(0, message) && current != nullptr)
                        api().eventSetMessage(current, message.c_str());
                }},
                {"event", "event-message-is-default", ":i", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.resultS32(current != nullptr && api().eventMessageIsDefault(current) != 0);
                }},
                {"event", "event-entity", "i:", [](Call &call) {
                    FalconEvent *current = event(call);
                    returnEntity(call, 0, current == nullptr ? nullptr : api().eventEntity(current));
                }},
                {"event", "event-attacker", "i:", [](Call &call) {
                    FalconEvent *current = event(call);
                    returnEntity(call, 0, current == nullptr ? nullptr : api().eventAttacker(current));
                }},
                {"event", "event-block-position", "i:", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.returnBlockPos(0, current == nullptr ? FalconBlockPos{} : api().eventBlockPosition(current));
                }},
                {"event", "event-block-face", ":i", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.resultS32(current == nullptr ? 0 : (int32_t) api().eventBlockFace(current));
                }},
                {"event", "event-block-name", "i:", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.returnString(0, current == nullptr ? "" : api().eventBlockName(current));
                }},
                {"event", "event-amount", ":F", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.resultF64(current == nullptr ? 0.0 : api().eventAmount(current));
                }},
                {"event", "event-set-amount", "F:", [](Call &call) {
                    FalconEvent *current = event(call);
                    if (finite(call, call.f64(0)) && current != nullptr)
                        api().eventSetAmount(current, call.f64(0));
                }},
                {"event", "event-cause", "i:", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.returnString(0, current == nullptr ? "" : api().eventCause(current));
                }},
                {"event", "event-from", "i:", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.returnVec3(0, current == nullptr ? FalconVec3{} : api().eventFrom(current));
                }},
                {"event", "event-to", "i:", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.returnVec3(0, current == nullptr ? FalconVec3{} : api().eventTo(current));
                }},
                {"event", "event-set-to", "FFF:", [](Call &call) {
                    FalconEvent *current = event(call);
                    FalconVec3 position;
                    if (vec3(call, 0, position) && current != nullptr)
                        api().eventSetTo(current, position);
                }},
                {"event", "event-item", "i:", [](Call &call) {
                    FalconEvent *current = event(call);
                    returnItem(call, 0, current == nullptr ? nullptr : api().eventItem(current), false);
                }},
                {"event", "event-packet-id", ":i", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.resultS32(current == nullptr ? 0 : (int32_t) api().eventPacketId(current));
                }},
                {"event", "event-packet-data", "i:", [](Call &call) {
                    FalconEvent *current = event(call);
                    uint32_t length = 0;
                    const uint8_t *data = current == nullptr ? nullptr : api().eventPacketData(current, &length);
                    // copied first: lowering runs cabi_realloc, guest code may change the packet in between
                    const std::vector<uint8_t> copy(data, data == nullptr ? data : data + length);
                    call.returnBytes(0, copy.data(), (uint32_t) copy.size());
                }},
                {"event", "event-set-packet-data", "ii:", [](Call &call) {
                    FalconEvent *current = event(call);
                    std::vector<uint8_t> data;
                    if (bytes(call, call.u32(0), call.u32(1), data) && current != nullptr)
                        api().eventSetPacketData(current, data.data(), (uint32_t) data.size());
                }},
                {"event", "event-level", "i:", [](Call &call) {
                    FalconEvent *current = event(call);
                    returnLevel(call, 0, current == nullptr ? nullptr : api().eventLevel(current));
                }},
                {"event", "event-target", "i:", [](Call &call) {
                    FalconEvent *current = event(call);
                    returnEntity(call, 0, current == nullptr ? nullptr : api().eventTarget(current));
                }},
                {"event", "event-position", "i:", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.returnVec3(0, current == nullptr ? FalconVec3{} : api().eventPosition(current));
                }},
                {"event", "event-block-count", ":i", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.resultS32(current == nullptr ? 0 : (int32_t) api().eventBlockCount(current));
                }},
                {"event", "event-block-at", "ii:", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.returnBlockPos(1, current == nullptr ? FalconBlockPos{}
                                                              : api().eventBlockAt(current, call.u32(0)));
                }},
                {"event", "event-set-blocks", "ii:", [](Call &call) {
                    FalconEvent *current = event(call);
                    const uint32_t count = call.u32(1);
                    size_t memorySize = 0;
                    call.plugin().memoryData(memorySize);
                    if ((uint64_t) count * 12 > memorySize) {
                        call.fail("out of bounds list");
                        return;
                    }

                    std::vector<FalconBlockPos> positions(count);
                    if ((count == 0 || call.read(call.u32(0), positions.data(), count * 12)) && current != nullptr)
                        api().eventSetBlocks(current, positions.data(), count);
                }},
                {"event", "event-game-mode", ":i", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.resultS32(current == nullptr ? 0 : (int32_t) api().eventGameMode(current));
                }},
                {"event", "event-previous-game-mode", ":i", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.resultS32(current == nullptr ? 0 : (int32_t) api().eventPreviousGameMode(current));
                }},
                {"event", "event-dimension", ":i", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.resultS32(current == nullptr ? 0 : (int32_t) api().eventDimension(current));
                }},
                {"event", "event-previous-dimension", ":i", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.resultS32(current == nullptr ? 0 : (int32_t) api().eventPreviousDimension(current));
                }},
                {"event", "event-tick", ":I", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.resultS64(current == nullptr ? 0 : (int64_t) api().eventTick(current));
                }},
                {"event", "event-source-container", "i:", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.returnString(0, current == nullptr ? "" : api().eventSourceContainer(current));
                }},
                {"event", "event-source-slot", ":i", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.resultS32(current == nullptr ? 0 : api().eventSourceSlot(current));
                }},
                {"event", "event-destination-container", "i:", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.returnString(0, current == nullptr ? "" : api().eventDestinationContainer(current));
                }},
                {"event", "event-destination-slot", ":i", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.resultS32(current == nullptr ? 0 : api().eventDestinationSlot(current));
                }},
                {"event", "event-name", "i:", [](Call &call) {
                    const PluginEvent *current = currentEvent(call);
                    call.returnString(0, current == nullptr ? std::string_view{} : std::string_view(current->mCustomName));
                }},
                {"event", "event-data", "i:", [](Call &call) {
                    const PluginEvent *current = currentEvent(call);
                    call.returnString(0, current == nullptr ? std::string_view{} : std::string_view(current->mCustomData));
                }},
                {"event", "event-set-data", "ii:", [](Call &call) {
                    FalconEvent *current = event(call);
                    std::string data;
                    if (!call.string(0, data) || current == nullptr)
                        return;
                    if (api().eventType(current) == FALCON_EVENT_CUSTOM)
                        PluginServerApi::setEventDataText(current, data);
                    else
                        api().eventSetData(current, data.c_str());
                }},
                {"event", "event-state", ":i", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.resultS32(current != nullptr && api().eventState(current) != 0);
                }},
                {"event", "event-previous-amount", ":F", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.resultF64(current == nullptr ? 0.0 : api().eventPreviousAmount(current));
                }},
                {"event", "event-previous-block-name", "i:", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.returnString(0, current == nullptr ? "" : api().eventPreviousBlockName(current));
                }},
                {"event", "event-chunk-x", ":i", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.resultS32(current == nullptr ? 0 : api().eventChunkX(current));
                }},
                {"event", "event-chunk-z", ":i", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.resultS32(current == nullptr ? 0 : api().eventChunkZ(current));
                }},
                {"event", "event-result", "i:", [](Call &call) {
                    FalconEvent *current = event(call);
                    returnItem(call, 0, current == nullptr ? nullptr : api().eventResult(current), false);
                }},
                {"event", "event-set-result", "i:", [](Call &call) {
                    FalconEvent *current = event(call);
                    FalconItem *result = item(call, 0);
                    if (current != nullptr && result != nullptr)
                        api().eventSetResult(current, result);
                }},
                {"event", "event-world-name", "i:", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.returnString(0, current == nullptr ? "" : api().eventWorldName(current));
                }},
                {"event", "event-previous-world-name", "i:", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.returnString(0, current == nullptr ? "" : api().eventPreviousWorldName(current));
                }},
                {"event", "event-address", "i:", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.returnString(0, current == nullptr ? "" : api().eventAddress(current));
                }},
                {"event", "event-transport", "i:", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.returnString(0, current == nullptr ? "" : api().eventTransport(current));
                }},
                {"event", "event-client-guid", ":I", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.resultS64(current == nullptr ? 0 : (int64_t) api().eventClientGuid(current));
                }},
                {"event", "event-mtu-size", ":i", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.resultS32(current == nullptr ? 0 : (int32_t) api().eventMtuSize(current));
                }},
                {"event", "event-client-data", "i:", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.returnString(0, current == nullptr ? "" : api().eventClientData(current));
                }},
                {"event", "event-client-data-field", "iii:", [](Call &call) {
                    FalconEvent *current = event(call);
                    std::string key;
                    if (call.string(0, key))
                        call.returnString(2, current == nullptr ? "" : api().eventClientDataField(current, key.c_str()));
                }},
                {"event", "event-form-id", ":i", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.resultS32(current == nullptr ? 0 : (int32_t) api().eventFormId(current));
                }},
                {"event", "event-form-response", "i:", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.returnString(0, current == nullptr ? "" : api().eventFormResponse(current));
                }},

                {"event", "event-effect", "i:", [](Call &call) {
                    FalconEvent *current = event(call);
                    FalconEffect effect{};
                    const bool present = current != nullptr && api().eventEffect(current, &effect) != 0;
                    returnOptionalEffect(call, 0, present, effect);
                }},
                {"event", "event-drop-count", ":i", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.resultS32(current == nullptr ? 0 : (int32_t) api().eventDropCount(current));
                }},
                {"event", "event-drop-at", "ii:", [](Call &call) {
                    FalconEvent *current = event(call);
                    FalconItem *drop = current == nullptr ? nullptr : api().eventDropAt(current, call.u32(0));
                    returnItem(call, 1, drop == nullptr ? nullptr : api().itemCopy(drop), true);
                }},
                {"event", "event-set-drops", "ii:", [](Call &call) {
                    FalconEvent *current = event(call);
                    if (current == nullptr)
                        return;
                    const uint32_t count = call.u32(1);
                    if (count > 4096) {
                        call.fail("too many drops");
                        return;
                    }
                    const uint8_t *handles = guestList(call, call.u32(0), count, sizeof(uint32_t));
                    if (handles == nullptr)
                        return;

                    std::vector<FalconItem *> drops;
                    drops.reserve(count);
                    for (uint32_t index = 0; index < count; ++index) {
                        uint32_t handle;
                        std::memcpy(&handle, handles + index * sizeof(handle), sizeof(handle));
                        FalconItem *drop = call.plugin().getItem(handle);
                        if (drop == nullptr) {
                            call.fail("invalid drop item handle");
                            return;
                        }
                        drops.push_back(drop);
                    }
                    api().eventSetDrops(current, drops.data(), count);
                }},
                {"event", "event-experience", ":i", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.resultS32(current == nullptr ? 0 : api().eventExperience(current));
                }},
                {"event", "event-set-experience", "i:", [](Call &call) {
                    FalconEvent *current = event(call);
                    if (current != nullptr)
                        api().eventSetExperience(current, call.s32(0));
                }},
                {"event", "event-keep-inventory", ":i", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.resultS32(current != nullptr && api().eventKeepInventory(current) != 0);
                }},
                {"event", "event-set-keep-inventory", "i:", [](Call &call) {
                    FalconEvent *current = event(call);
                    if (current != nullptr)
                        api().eventSetKeepInventory(current, call.u32(0) != 0);
                }},
                {"event", "event-keep-experience", ":i", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.resultS32(current != nullptr && api().eventKeepExperience(current) != 0);
                }},
                {"event", "event-set-keep-experience", "i:", [](Call &call) {
                    FalconEvent *current = event(call);
                    if (current != nullptr)
                        api().eventSetKeepExperience(current, call.u32(0) != 0);
                }},
                {"event", "event-knockback", "i:", [](Call &call) {
                    FalconEvent *current = event(call);
                    struct {
                        uint32_t present = 0;
                        float horizontal = 0;
                        float vertical = 0;
                    } out;
                    out.present = current != nullptr && api().eventKnockback(current, &out.horizontal, &out.vertical) != 0;
                    call.write(call.u32(0), &out, sizeof(out));
                }},
                {"event", "event-set-knockback", "ff:", [](Call &call) {
                    FalconEvent *current = event(call);
                    const float horizontal = call.f32(0);
                    const float vertical = call.f32(1);
                    if (current != nullptr && finite(call, horizontal) && finite(call, vertical))
                        api().eventSetKnockback(current, horizontal, vertical);
                }},
                {"event", "event-immunity-ticks", ":i", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.resultS32(current == nullptr ? -1 : api().eventImmunityTicks(current));
                }},
                {"event", "event-set-immunity-ticks", "i:", [](Call &call) {
                    FalconEvent *current = event(call);
                    if (current != nullptr)
                        api().eventSetImmunityTicks(current, call.s32(0));
                }},
                {"commands", "register-command", "iiiiiiii:i", [](Call &call) {
                    const uint32_t handler = call.u32(7);
                    uint32_t permission = 0;
                    std::string name;
                    std::string description;
                    std::string usage;
                    if (!call.string(0, name) || !call.string(2, description) || !call.string(4, usage)
                        || !call.choice(6, 2, permission))
                        return;

                    if (!call.plugin().hasBindingRoom()) {
                        call.fail("the plugin has too many subscriptions, commands or services");
                        return;
                    }
                    Binding &binding = call.plugin().addBinding();
                    binding.mFirst = handler;
                    const FalconCommandDescriptor descriptor{name.c_str(), description.c_str(), usage.c_str(),
                                                             permission, &runCommand, &binding};
                    call.resultS32(api().registerCommand(self(call), &descriptor) != 0);
                }},
                // list<command-parameter>: 24 bytes each, name, kind at 8, optional at 12, values at 16
                {"commands", "command-add-overload", "iiii:i", [](Call &call) {
                    constexpr uint32_t ENTRY = 24;
                    constexpr uint32_t MAX_PARAMETERS = 64;
                    std::string command;
                    const uint32_t count = call.u32(3);
                    if (!call.string(0, command))
                        return;
                    if (count > MAX_PARAMETERS) {
                        call.resultS32(0);
                        return;
                    }

                    std::vector<uint8_t> records;
                    if (!bytes(call, call.u32(2), count * ENTRY, records))
                        return;

                    std::vector<std::string> names(count);
                    std::vector<std::vector<std::string>> values(count);
                    std::vector<std::vector<const char *>> pointers(count);
                    std::vector<FalconCommandParameter> parameters(count);
                    for (uint32_t index = 0; index < count; ++index) {
                        const uint8_t *record = records.data() + (size_t) index * ENTRY;
                        uint32_t fields[6] = {};
                        std::memcpy(fields, record, sizeof(fields));
                        if (!call.readString(fields[0], fields[1], names[index])
                            || !call.stringList(fields[4], fields[5], values[index]))
                            return;
                        for (const std::string &value: values[index])
                            pointers[index].push_back(value.c_str());
                        parameters[index] = FalconCommandParameter{names[index].c_str(), fields[2],
                                                                   record[12] != 0 ? 1 : 0, pointers[index].data(),
                                                                   (uint32_t) pointers[index].size()};
                    }
                    const int added = api().commandAddOverload(self(call), command.c_str(), parameters.data(), count);
                    call.resultS32(added != 0 ? 1 : 0);
                }},
                {"commands", "command-set-permission", "iiiii:i", [](Call &call) {
                    std::string command;
                    std::string node;
                    const bool read = call.string(0, command) && call.string(3, node);
                    call.resultS32(read && api().commandSetPermission(self(call), command.c_str(), call.s32(2),
                                                                      node.c_str()) != 0);
                }},
                {"commands", "command-set-aliases", "iiii:i", [](Call &call) {
                    std::string command;
                    std::vector<std::string> aliases;
                    if (!call.string(0, command) || !call.stringList(call.u32(2), call.u32(3), aliases))
                        return;
                    std::vector<const char *> names;
                    for (const std::string &alias: aliases)
                        names.push_back(alias.c_str());
                    call.resultS32(api().commandSetAliases(self(call), command.c_str(), names.data(),
                                                           (uint32_t) names.size()) != 0);
                }},
                {"commands", "execute-command", "ii:i", [](Call &call) {
                    std::string line;
                    call.resultS32(call.string(0, line) && api().serverExecuteCommand(line.c_str()) != 0);
                }},
                {"commands", "sender-name", "i:", [](Call &call) {
                    FalconCommandSender *sender = call.plugin().getSender();
                    call.returnString(0, sender == nullptr ? "" : api().senderName(sender));
                }},
                {"commands", "sender-player", "i:", [](Call &call) {
                    FalconCommandSender *sender = call.plugin().getSender();
                    returnPlayer(call, 0, sender == nullptr ? nullptr : api().senderPlayer(sender));
                }},
                {"commands", "sender-send-message", "ii:", [](Call &call) {
                    FalconCommandSender *sender = call.plugin().getSender();
                    std::string message;
                    if (call.string(0, message) && sender != nullptr)
                        api().senderSendMessage(sender, message.c_str());
                }},
                {"commands", "sender-send-translated", "ii:i", [](Call &call) {
                    FalconCommandSender *sender = call.plugin().getSender();
                    GuestMessage message;
                    const bool read = message.read(call, 0);
                    call.resultS32(read && sender != nullptr
                                   && api().senderSendTranslated(sender, message.mParts.data(), message.count()) != 0);
                }},
                {"commands", "sender-has-permission", "ii:i", [](Call &call) {
                    FalconCommandSender *sender = call.plugin().getSender();
                    std::string node;
                    const bool read = call.string(0, node);
                    call.resultS32(read && sender != nullptr && api().senderHasPermission(sender, node.c_str()) != 0);
                }},
                {"commands", "sender-argument-text", "ii:", [](Call &call) {
                    FalconCommandSender *sender = call.plugin().getSender();
                    call.returnOptionalString(1, sender == nullptr ? nullptr
                                                                   : api().senderArgumentText(sender, call.u32(0)));
                }},

                {"scheduler", "schedule-task", "III:I", [](Call &call) {
                    if (!call.plugin().hasTaskRoom()) {
                        call.fail("the plugin has too many scheduled tasks");
                        return;
                    }
                    auto task = std::make_unique<Binding>();
                    task->mPlugin = &call.plugin();
                    task->mToken = call.u64(0);
                    task->mPeriod = call.u64(2);
                    const uint64_t id = api().scheduleTask(self(call), &runTask, task.get(), call.u64(1),
                                                           task->mPeriod);
                    if (id != 0)
                        call.plugin().storeTask(id, std::move(task));
                    call.resultS64((int64_t) id);
                }},
                {"scheduler", "cancel-task", "I:", [](Call &call) {
                    const uint64_t id = call.u64(0);
                    if (call.plugin().cancelTask(id))
                        api().cancelTask(id);
                }},

                {"messages", "register-translations", "iiii:i", [](Call &call) {
                    std::string locale;
                    std::string content;
                    const bool read = call.string(0, locale) && call.string(2, content);
                    call.resultS32(read && api().registerTranslations(self(call), locale.c_str(), content.c_str()) != 0);
                }},
                {"messages", "translate", "iiiii:", [](Call &call) {
                    std::string locale;
                    GuestMessage message;
                    if (call.string(0, locale) && message.read(call, 2))
                        call.returnOptionalString(4, api().translate(locale.c_str(), message.mParts.data(),
                                                                     message.count()));
                }},
                {"messages", "player-send-translated", "Iii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    GuestMessage message;
                    const bool read = message.read(call, 1);
                    call.resultS32(read && target != nullptr
                                   && api().playerSendTranslated(target, message.mParts.data(), message.count()) != 0);
                }},
                {"messages", "broadcast-translated", "ii:i", [](Call &call) {
                    GuestMessage message;
                    const bool read = message.read(call, 0);
                    call.resultS32(read && api().broadcastTranslated(message.mParts.data(), message.count()) != 0);
                }},
                {"messages", "register-channel", "iiiiiiii:i", [](Call &call) {
                    std::string name;
                    std::string permission;
                    std::string prefix;
                    bool hasPermission = false;
                    bool hasPrefix = false;
                    const bool read = call.string(0, name) && optionalString(call, 2, hasPermission, permission)
                                      && optionalString(call, 5, hasPrefix, prefix);
                    call.resultS32(read && api().registerChannel(self(call), name.c_str(), permission.c_str(),
                                                                 prefix.c_str()) != 0);
                }},
                {"messages", "unregister-channel", "ii:i", [](Call &call) {
                    std::string name;
                    const bool read = call.string(0, name);
                    call.resultS32(read && api().unregisterChannel(self(call), name.c_str()) != 0);
                }},
                {"messages", "channel-count", ":i", [](Call &call) {
                    call.resultS32((int32_t) api().channelCount());
                }},
                {"messages", "channel-name", "ii:", [](Call &call) {
                    call.returnOptionalString(1, api().channelName(call.u32(0)));
                }},
                {"messages", "channel-add-player", "iiI:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(2));
                    std::string channel;
                    const bool read = call.string(0, channel);
                    call.resultS32(read && target != nullptr && api().channelAddPlayer(channel.c_str(), target) != 0);
                }},
                {"messages", "channel-remove-player", "iiI:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(2));
                    std::string channel;
                    const bool read = call.string(0, channel);
                    call.resultS32(read && target != nullptr
                                   && api().channelRemovePlayer(channel.c_str(), target) != 0);
                }},
                {"messages", "channel-has-player", "iiI:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(2));
                    std::string channel;
                    const bool read = call.string(0, channel);
                    call.resultS32(read && target != nullptr && api().channelHasPlayer(channel.c_str(), target) != 0);
                }},
                {"messages", "channel-send-message", "iiii:i", [](Call &call) {
                    std::string channel;
                    std::string message;
                    const bool read = call.string(0, channel) && call.string(2, message);
                    call.resultS32(read ? api().channelSendMessage(channel.c_str(), message.c_str()) : -1);
                }},
                {"messages", "channel-send-translated", "iiii:i", [](Call &call) {
                    std::string channel;
                    GuestMessage message;
                    const bool read = call.string(0, channel) && message.read(call, 2);
                    call.resultS32(read ? api().channelSendTranslated(channel.c_str(), message.mParts.data(),
                                                                      message.count())
                                        : -1);
                }},
                {"messages", "player-set-chat-channel", "Iiii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    std::string channel;
                    bool present = false;
                    const bool read = optionalString(call, 1, present, channel);
                    call.resultS32(read && target != nullptr
                                   && api().playerSetChatChannel(target, channel.c_str()) != 0);
                }},
                {"messages", "player-chat-channel", "Ii:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.returnOptionalString(1, target == nullptr ? nullptr : api().playerChatChannel(target));
                }},
                {"permissions", "register-permission", "iii:i", [](Call &call) {
                    uint32_t defaultValue = 0;
                    std::string node;
                    const bool read = call.string(0, node) && call.choice(2, 3, defaultValue);
                    call.resultS32(read && api().registerPermission(self(call), node.c_str(), defaultValue) != 0);
                }},
                {"permissions", "player-has-permission", "Iii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    std::string node;
                    const bool read = call.string(1, node);
                    call.resultS32(read && target != nullptr && api().playerHasPermission(target, node.c_str()) != 0);
                }},
                {"permissions", "player-set-permission", "Iiii:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    std::string node;
                    if (call.string(1, node) && target != nullptr)
                        api().playerSetPermission(self(call), target, node.c_str(), call.flag(3) ? 1 : 0);
                }},
                {"permissions", "player-unset-permission", "Iii:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    std::string node;
                    if (call.string(1, node) && target != nullptr)
                        api().playerUnsetPermission(self(call), target, node.c_str());
                }},

                {"content", "register-generator", "iiiiiii:i", &registerGenerator},

                {"middlewares", "register-middleware", "iiiiiiiii:I", [](Call &call) {
                    registerMiddleware(call, 0, false, nullptr);
                }},
                {"middlewares", "player-register-middleware", "Iiiiiiiiii:I", [](Call &call) {
                    registerMiddleware(call, 1, true, player(call.u64(0)));
                }},
                {"middlewares", "remove-middleware", "I:i", [](Call &call) {
                    call.resultS32(api().removeMiddleware(self(call), call.u64(0)) != 0);
                }},
                {"middlewares", "middleware-settle", "Iiiii:i", [](Call &call) {
                    bool hasReason = false;
                    std::string reason;
                    if (optionalString(call, 2, hasReason, reason))
                        call.resultS32(api().middlewareSettle(self(call), call.u64(0), call.u32(1),
                                                              hasReason ? reason.c_str() : nullptr) != 0);
                }},

                {"services", "register-service", "ii:i", [](Call &call) {
                    std::string name;
                    if (!call.string(0, name))
                        return;

                    if (!call.plugin().hasBindingRoom()) {
                        call.fail("the plugin has too many subscriptions, commands or services");
                        return;
                    }
                    Binding &binding = call.plugin().addBinding();
                    binding.mName = name;
                    call.resultS32(api().registerService(self(call), name.c_str(), &runService, &binding) != 0);
                }},
                {"services", "unregister-service", "ii:", [](Call &call) {
                    std::string name;
                    if (call.string(0, name))
                        api().unregisterService(self(call), name.c_str());
                }},
                {"services", "has-service", "ii:i", [](Call &call) {
                    std::string name;
                    const bool read = call.string(0, name);
                    call.resultS32(read && api().hasService(name.c_str()) != 0);
                }},
                {"services", "service-provider", "iii:", [](Call &call) {
                    std::string name;
                    if (call.string(0, name))
                        call.returnOptionalString(2, api().serviceProvider(name.c_str()));
                }},
                {"services", "call-service", "iiiii:", [](Call &call) {
                    std::string name;
                    std::string request;
                    if (!call.string(0, name) || !call.string(2, request))
                        return;

                    int found = 0;
                    const char *response = api().callService(name.c_str(), request.c_str(), &found);
                    const std::string copy = response == nullptr ? std::string() : std::string(response);
                    call.returnOptionalString(4, found != 0 ? copy.c_str() : nullptr);
                }},
                {"services", "register-service-values", "ii:i", &registerServiceValues},
                {"services", "call-service-values", "iiiii:", &callServiceValues},

                {"maps", "map-create-image", "iii:I", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    const uint8_t *rgba = guestList(call, call.u32(1), call.u32(2), 1);
                    if (rgba != nullptr)
                        call.resultS64(api().mapCreateImage(target, rgba, call.u32(2)));
                }},
                {"maps", "map-create-image-grid", "iiiiiiiii:", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    const uint8_t *rgba = guestList(call, call.u32(1), call.u32(2), 1);
                    if (rgba == nullptr)
                        return;

                    std::array<int64_t, ImageMap::MAX_GRID_SIDE * ImageMap::MAX_GRID_SIDE> ids;
                    uint32_t columns = 0;
                    uint32_t rows = 0;
                    const uint32_t count = api().mapCreateImageGrid(target, rgba, call.u32(2), call.u32(3), call.u32(4),
                                                                    call.u32(5), call.u32(6), call.u32(7),
                                                                    ids.data(), (uint32_t) ids.size(), &columns, &rows);
                    returnImageGrid(call, 8, ids.data(), count, columns, rows);
                }},
                {"maps", "map-create-image-grid-from-png", "iiiiiii:", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    const uint8_t *png = guestList(call, call.u32(1), call.u32(2), 1);
                    if (png == nullptr)
                        return;

                    std::array<int64_t, ImageMap::MAX_GRID_SIDE * ImageMap::MAX_GRID_SIDE> ids;
                    uint32_t columns = 0;
                    uint32_t rows = 0;
                    const uint32_t count = api().mapCreateImageGridFromPng(target, png, call.u32(2), call.u32(3),
                                                                           call.u32(4), call.u32(5), ids.data(),
                                                                           (uint32_t) ids.size(), &columns, &rows);
                    returnImageGrid(call, 6, ids.data(), count, columns, rows);
                }},
                {"maps", "map-place-image-grid", "iiiiiiiiii:i", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    const uint32_t count = call.u32(6);
                    std::array<int64_t, ImageMap::MAX_GRID_SIDE * ImageMap::MAX_GRID_SIDE> ids;
                    if (count > ids.size()) {
                        call.resultS32(0);
                        return;
                    }
                    const uint8_t *list = guestList(call, call.u32(5), count, sizeof(int64_t));
                    if (list == nullptr)
                        return;
                    std::memcpy(ids.data(), list, count * sizeof(int64_t));
                    call.resultS32(api().mapPlaceImageGrid(target, blockPos(call, 1), call.u32(4), ids.data(), count,
                                                         call.u32(7), call.u32(8), call.u32(9) != 0) != 0);
                }},
                {"maps", "map-update-image", "iIiiiiii:i", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    const uint8_t *rgba = guestList(call, call.u32(6), call.u32(7), 1);
                    if (rgba != nullptr)
                        call.resultS32(api().mapUpdateImage(target, call.s64(1), call.u32(2), call.u32(3), call.u32(4),
                                                           call.u32(5), rgba, call.u32(7)) != 0);
                }},
                {"maps", "map-is-image", "iI:i", [](Call &call) {
                    call.resultS32(api().mapIsImage(level(call, 0), call.s64(1)) != 0);
                }},
                {"maps", "player-give-map", "II:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultS32(target != nullptr && api().playerGiveMap(target, call.s64(1)) != 0);
                }},
                {"maps", "map-last-error", "i:", [](Call &call) {
                    call.returnString(0, api().mapLastError());
                }},
                {"maps", "map-delete-image", "iI:i", [](Call &call) {
                    call.resultS32(api().mapDeleteImage(level(call, 0), call.s64(1)) != 0);
                }},

                {"resource-packs", "resource-packs-replace", "iii:i", [](Call &call) {
                    constexpr uint32_t MAX_PACKS = 128;
                    constexpr uint32_t MAX_BYTES = 128 * 1024 * 1024;
                    constexpr uint32_t RECORD_SIZE = 20;
                    const uint32_t count = call.u32(1);
                    if (count > MAX_PACKS) {
                        call.resultS32(0);
                        return;
                    }
                    const uint8_t *list = guestList(call, call.u32(0), count, RECORD_SIZE);
                    if (list == nullptr)
                        return;

                    uint32_t total = 0;
                    std::vector<FalconResourcePackDescriptor> packs(count);
                    std::vector<std::string> keys(count);
                    for (uint32_t index = 0; index < count; ++index) {
                        const uint8_t *record = list + index * RECORD_SIZE;
                        uint32_t fields[5];
                        std::memcpy(fields, record, sizeof(fields));
                        const uint32_t size = fields[1];
                        bool encrypted = false;
                        if (size == 0 || size > MAX_BYTES - total) {
                            call.resultS32(0);
                            return;
                        }
                        const uint8_t *archive = guestList(call, fields[0], size, 1);
                        if (archive == nullptr || !call.option(record[8], encrypted))
                            return;
                        total += size;
                        if (encrypted) {
                            const uint32_t keySize = fields[4];
                            if (keySize > MAX_BYTES - total) {
                                call.resultS32(0);
                                return;
                            }
                            if (!call.readString(fields[3], keySize, keys[index]))
                                return;
                            total += keySize;
                        }
                        packs[index] = {reinterpret_cast<const char *>(archive), size,
                                        encrypted ? keys[index].c_str() : nullptr};
                    }
                    call.resultS32(api().resourcePacksReplace(self(call), packs.data(), count, call.u32(2) != 0) != 0);
                }},
                {"content", "register-custom-item", "iiiiiiiiiiiiiii:i", [](Call &call) {
                    std::array<uint32_t, 15> fields;
                    for (size_t index = 0; index < fields.size(); ++index)
                        fields[index] = call.u32(index);
                    registerCustomItem(call, fields, nullptr);
                }},
                {"content", "register-custom-item-with-components", "i:i", [](Call &call) {
                    // the extra string takes the canonical ABI record past its flat argument limit
                    uint8_t record[68];
                    if (!call.read(call.u32(0), record, sizeof(record)))
                        return;
                    const auto field = [&record](size_t offset) {
                        uint32_t value;
                        std::memcpy(&value, record + offset, sizeof(value));
                        return value;
                    };
                    const uint32_t size = field(64);
                    if (size > FALCON_CUSTOM_ITEM_COMPONENTS_MAX_BYTES) {
                        call.resultS32(0);
                        return;
                    }
                    if (record[40] > 1) {
                        call.fail("invalid custom item hand-equipped flag");
                        return;
                    }
                    std::string components;
                    if (!call.readString(field(60), size, components))
                        return;
                    const std::array<uint32_t, 15> fields{
                            field(0), field(4), field(8), field(12), field(16), field(20), field(24), field(28),
                            field(32), field(36), record[40], record[44], field(48), record[52], field(56)};
                    registerCustomItem(call, fields, &components);
                }},
                {"content", "register-custom-block", "i:i", [](Call &call) {
                    uint8_t record[76];
                    if (!call.read(call.u32(0), record, sizeof(record)))
                        return;
                    registerCustomBlock(call, record, nullptr);
                }},
                {"content", "register-custom-block-with-components", "i:i", [](Call &call) {
                    // the block record, then the components string at 76
                    uint8_t record[84];
                    if (!call.read(call.u32(0), record, sizeof(record)))
                        return;
                    uint32_t address = 0;
                    uint32_t size = 0;
                    std::memcpy(&address, record + 76, sizeof(address));
                    std::memcpy(&size, record + 80, sizeof(size));
                    if (size > FALCON_CUSTOM_BLOCK_COMPONENTS_MAX_BYTES) {
                        call.resultS32(0);
                        return;
                    }
                    std::string components;
                    if (!call.readString(address, size, components))
                        return;
                    registerCustomBlock(call, record, &components);
                }},
                {"recipes", "register-recipe", "iiiiiiiiii:i", [](Call &call) {
                    std::string identifier;
                    std::string output;
                    std::vector<std::string> ingredients;
                    if (!call.string(0, identifier) || !call.stringList(call.u32(5), call.u32(6), ingredients)
                        || !call.string(7, output))
                        return;

                    std::vector<const char *> items;
                    for (const std::string &ingredient: ingredients)
                        items.push_back(ingredient.c_str());
                    const FalconRecipeDescriptor descriptor{identifier.c_str(), call.flag(2) ? 1 : 0, call.u32(3),
                                                            call.u32(4), items.data(), (uint32_t) items.size(),
                                                            output.c_str(), call.u32(9)};
                    call.resultS32(api().registerRecipe(self(call), &descriptor) != 0);
                }},
                {"recipes", "remove-recipe", "ii:i", [](Call &call) {
                    std::string identifier;
                    call.resultS32(call.string(0, identifier) && api().removeRecipe(identifier.c_str()) != 0);
                }},
                {"content", "register-custom-entity", "iifffiiiii:i", [](Call &call) {
                    registerCustomEntity(call, nullptr);
                }},
                {"content", "register-custom-entity-with-components", "iifffiiiiiii:i", [](Call &call) {
                    if (call.u32(11) > FALCON_CUSTOM_ENTITY_COMPONENTS_MAX_BYTES) {
                        call.resultS32(0);
                        return;
                    }
                    std::string components;
                    if (call.string(10, components))
                        registerCustomEntity(call, &components);
                }},

                {"players", "player-allow-flight", "I:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultS32(target != nullptr && api().playerAllowFlight(target) != 0);
                }},
                {"players", "player-set-allow-flight", "Ii:", [](Call &call) {
                    if (FalconPlayer *target = player(call.u64(0)))
                        api().playerSetAllowFlight(target, call.flag(1) ? 1 : 0);
                }},
                {"players", "player-is-flying", "I:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultS32(target != nullptr && api().playerIsFlying(target) != 0);
                }},
                {"players", "player-set-flying", "Ii:", [](Call &call) {
                    if (FalconPlayer *target = player(call.u64(0)))
                        api().playerSetFlying(target, call.flag(1) ? 1 : 0);
                }},
                {"players", "player-fly-speed", "I:f", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultF32(target == nullptr ? 0.0f : api().playerFlySpeed(target));
                }},
                {"players", "player-set-fly-speed", "If:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    if (!finite(call, call.f32(1)))
                        return;
                    call.resultS32(target != nullptr && api().playerSetFlySpeed(target, call.f32(1)) != 0);
                }},
                {"players", "player-set-visible-to", "IIi:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    FalconPlayer *viewer = player(call.u64(1));
                    if (target != nullptr && viewer != nullptr)
                        api().playerSetVisibleTo(target, viewer, call.flag(2) ? 1 : 0);
                }},
                {"players", "player-spawn-to", "II:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    FalconPlayer *viewer = player(call.u64(1));
                    if (target != nullptr && viewer != nullptr)
                        api().playerSpawnTo(target, viewer);
                }},
                {"players", "player-despawn-from", "IIi:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    FalconPlayer *viewer = player(call.u64(1));
                    if (target != nullptr && viewer != nullptr)
                        api().playerDespawnFrom(target, viewer, call.flag(2) ? 1 : 0);
                }},
                {"players", "player-is-spawned-to", "II:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    FalconPlayer *viewer = player(call.u64(1));
                    call.resultS32(target != nullptr && viewer != nullptr
                                   && api().playerIsSpawnedTo(target, viewer) != 0);
                }},
                {"players", "player-scale", "I:f", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultF32(target == nullptr ? 0.0f : api().playerScale(target));
                }},
                {"players", "player-set-scale", "If:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultS32(finite(call, call.f32(1)) && target != nullptr
                                   && api().playerSetScale(target, call.f32(1)) != 0);
                }},

                {"entities", "entity-teleport-with-rotation", "IiiFFFiFFF:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    bool hasLevel = false;
                    bool hasRotation = false;
                    FalconVec3 position;
                    FalconVec3 rotation{};
                    if (!call.option(call.u32(1), hasLevel) || !vec3(call, 3, position)
                        || !call.option(call.u32(6), hasRotation) || (hasRotation && !vec3(call, 7, rotation)))
                        return;
                    FalconLevel *destination = hasLevel ? level(call, 2) : nullptr;
                    call.resultS32(target != nullptr && (!hasLevel || destination != nullptr)
                                   && api().entityTeleportWithRotation(target, destination, position,
                                                                       hasRotation ? &rotation : nullptr) != 0);
                }},
                {"entities", "item-entity-item", "Ii:", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    returnItem(call, 1, target == nullptr ? nullptr : api().itemEntityItem(target), true);
                }},
                {"entities", "item-entity-pickup-delay", "I:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    call.resultS32(target == nullptr ? 0 : api().itemEntityPickupDelay(target));
                }},
                {"entities", "item-entity-set-pickup-delay", "Ii:", [](Call &call) {
                    if (FalconEntity *target = entity(call.u64(0)))
                        api().itemEntitySetPickupDelay(target, call.s32(1));
                }},

                {"levels", "level-set-spawn-position", "iiii:i", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    call.resultS32(target != nullptr && api().levelSetSpawnPosition(target, blockPos(call, 1)) != 0);
                }},
                // option<block-layer-state>: discriminant byte, then name and states-json from offset 4
                {"levels", "level-get-block-layer", "iiiiii:", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    const char *states = nullptr;
                    const char *name = target == nullptr ? nullptr
                                                         : api().levelGetBlockLayer(target, blockPos(call, 1),
                                                                                    call.u32(4), &states);
                    if (name == nullptr) {
                        const uint8_t absent = 0;
                        call.write(call.u32(5), &absent, 1);
                        return;
                    }
                    // c api strings rotate in a ring the guest's allocator may reach: copy before lowering
                    const std::string nameCopy(name);
                    const std::string statesCopy(states == nullptr ? "" : states);
                    uint32_t fields[5] = {1, 0, (uint32_t) nameCopy.size(), 0, (uint32_t) statesCopy.size()};
                    if (call.lower(nameCopy.data(), nameCopy.size(), 1, fields[1])
                        && call.lower(statesCopy.data(), statesCopy.size(), 1, fields[3]))
                        call.write(call.u32(5), fields, sizeof(fields));
                }},
                {"levels", "level-set-block-layer", "iiiiiiiiii:i", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    std::string name;
                    std::string states;
                    bool hasStates = false;
                    const bool read = call.string(5, name) && optionalString(call, 7, hasStates, states);
                    call.resultS32(read && target != nullptr
                                   && api().levelSetBlockLayer(target, blockPos(call, 1), call.u32(4), name.c_str(),
                                                               hasStates ? states.c_str() : nullptr) != 0);
                }},
                {"levels", "level-spawn-item", "iFFFiiFFFii:", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    FalconItem *dropped = item(call, 4);
                    FalconVec3 position;
                    FalconVec3 motion{};
                    bool hasMotion = false;
                    if (!vec3(call, 1, position) || !call.option(call.u32(5), hasMotion)
                        || (hasMotion && !vec3(call, 6, motion)))
                        return;
                    returnEntity(call, 10, target == nullptr || dropped == nullptr
                                                   ? nullptr
                                                   : api().levelSpawnItem(target, position, dropped,
                                                                          hasMotion ? &motion : nullptr,
                                                                          call.s32(9)));
                }},
                {"levels", "level-load-chunk", "iii:i", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    call.resultS32(target != nullptr && api().levelLoadChunk(target, call.s32(1), call.s32(2)) != 0);
                }},

                {"event", "event-set-teleport-level", "i:i", [](Call &call) {
                    FalconEvent *current = event(call);
                    FalconLevel *destination = level(call, 0);
                    call.resultS32(current != nullptr && destination != nullptr
                                   && api().eventSetTeleportLevel(current, destination) != 0);
                }},
                {"event", "event-resource-pack-count", ":i", [](Call &call) {
                    FalconEvent *current = event(call);
                    call.resultS32(current == nullptr ? 0 : (int32_t) api().eventResourcePackCount(current));
                }},
                // option<offered-resource-pack>: discriminant byte, the record from offset 8 (it holds a u64):
                // five strings, the size at 40, the data list at 48
                {"event", "event-resource-pack-at", "ii:", [](Call &call) {
                    FalconEvent *current = event(call);
                    FalconOfferedResourcePack pack{};
                    if (current == nullptr || api().eventResourcePackAt(current, call.u32(0), &pack) == 0) {
                        const uint8_t absent = 0;
                        call.write(call.u32(1), &absent, 1);
                        return;
                    }
                    if (pack.dataSize > 0x7fffffffu) {
                        call.fail("resource pack too large for guest memory");
                        return;
                    }
                    // the offer holds these until the event ends; the guest allocator cannot reach them
                    const char *texts[5] = {pack.id, pack.name, pack.version, pack.contentKey, pack.sha256};
                    uint8_t buffer[64] = {};
                    buffer[0] = 1;
                    for (size_t index = 0; index < 5; ++index) {
                        const char *text = texts[index] == nullptr ? "" : texts[index];
                        const uint32_t length = (uint32_t) std::strlen(text);
                        uint32_t address = 0;
                        if (!call.lower(text, length, 1, address))
                            return;
                        std::memcpy(buffer + 8 + index * 8, &address, 4);
                        std::memcpy(buffer + 12 + index * 8, &length, 4);
                    }
                    std::memcpy(buffer + 48, &pack.size, 8);
                    const auto dataLength = (uint32_t) pack.dataSize;
                    uint32_t dataAddress = 0;
                    if (!call.lower(pack.data, pack.data == nullptr ? 0 : dataLength, 1, dataAddress))
                        return;
                    std::memcpy(buffer + 56, &dataAddress, 4);
                    std::memcpy(buffer + 60, &dataLength, 4);
                    call.write(call.u32(1), buffer, sizeof(buffer));
                }},
                // list<resource-pack-offer-entry>: 36 bytes each, option<string> id at 0, option<archive> at 12
                // (data list at 16, option<string> key at 24)
                {"event", "event-replace-resource-pack-offer", "iii:i", [](Call &call) {
                    constexpr uint32_t MAX_PACKS = 128;
                    constexpr uint32_t MAX_BYTES = 128 * 1024 * 1024;
                    constexpr uint32_t RECORD_SIZE = 36;
                    FalconEvent *current = event(call);
                    const uint32_t count = call.u32(1);
                    if (current == nullptr || count > MAX_PACKS) {
                        call.resultS32(0);
                        return;
                    }
                    const uint8_t *list = guestList(call, call.u32(0), count, RECORD_SIZE);
                    if (list == nullptr)
                        return;

                    uint32_t total = 0;
                    std::vector<FalconResourcePackOfferEntry> entries(count);
                    std::vector<std::string> ids(count);
                    std::vector<std::string> keys(count);
                    for (uint32_t index = 0; index < count; ++index) {
                        const uint8_t *record = list + index * RECORD_SIZE;
                        uint32_t fields[9];
                        std::memcpy(fields, record, sizeof(fields));
                        bool hasId = false;
                        bool hasArchive = false;
                        if (!call.option(record[0], hasId) || !call.option(record[12], hasArchive)
                            || (hasId && !call.readString(fields[1], fields[2], ids[index])))
                            return;
                        FalconResourcePackOfferEntry &entry = entries[index];
                        entry.id = hasId ? ids[index].c_str() : nullptr;
                        if (!hasArchive)
                            continue;

                        const uint32_t size = fields[5];
                        bool hasKey = false;
                        if (size > MAX_BYTES - total) {
                            call.resultS32(0);
                            return;
                        }
                        const uint8_t *archive = guestList(call, fields[4], size, 1);
                        if (archive == nullptr || !call.option(record[24], hasKey)
                            || (hasKey && !call.readString(fields[7], fields[8], keys[index])))
                            return;
                        total += size;
                        entry.archive = {reinterpret_cast<const char *>(archive), size,
                                         hasKey ? keys[index].c_str() : nullptr};
                    }
                    call.resultS32(api().eventReplaceResourcePackOffer(current, entries.data(), count,
                                                                       call.u32(2) != 0 ? 1 : 0) != 0);
                }},
                {"entities", "entity-state", "Ii:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    call.resultS32(target == nullptr ? -1 : api().entityState(target, call.u32(1)));
                }},
                {"entities", "entity-trigger-event", "Iii:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    std::string event;
                    if (!call.string(1, event))
                        return;
                    call.resultS32(target != nullptr && api().entityTriggerEvent(target, event.c_str()) != 0);
                }},
                {"entities", "entity-set-component", "Iiiiii:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    std::string name;
                    std::string json;
                    bool present = false;
                    const bool read = call.string(1, name) && optionalString(call, 3, present, json);
                    call.resultS32(read && target != nullptr
                                   && api().entitySetComponent(target, name.c_str(),
                                                               present ? json.c_str() : nullptr) != 0);
                }},
                {"entities", "entity-remove-component", "Iii:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    std::string name;
                    const bool read = call.string(1, name);
                    call.resultS32(read && target != nullptr && api().entityRemoveComponent(target, name.c_str()) != 0);
                }},
                {"entities", "entity-has-component", "Iii:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    std::string name;
                    const bool read = call.string(1, name);
                    call.resultS32(read && target != nullptr && api().entityHasComponent(target, name.c_str()) != 0);
                }},
                {"entities", "entity-own-component", "Iiii:", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    std::string name;
                    if (!call.string(1, name))
                        return;
                    call.returnOptionalString(3, target == nullptr ? nullptr
                                                                   : api().entityOwnComponent(target, name.c_str()));
                }},
                {"entities", "entity-own-component-count", "I:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    call.resultS32(target == nullptr ? 0 : (int32_t) api().entityOwnComponentCount(target));
                }},
                {"entities", "entity-own-component-name", "Iii:", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    call.returnOptionalString(2, target == nullptr ? nullptr
                                                                   : api().entityOwnComponentName(target, call.u32(1)));
                }},
                {"entities", "entity-property", "Iiii:", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    std::string name;
                    if (!call.string(1, name))
                        return;
                    call.returnOptionalString(3, target == nullptr ? nullptr
                                                                   : api().entityProperty(target, name.c_str()));
                }},
                {"entities", "entity-set-property", "Iiiii:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    std::string name;
                    std::string value;
                    if (!call.string(1, name) || !call.string(3, value))
                        return;
                    call.resultS32(target != nullptr
                                   && api().entitySetProperty(target, name.c_str(), value.c_str()) != 0);
                }},
                {"entities", "entity-reset-property", "Iii:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    std::string name;
                    if (!call.string(1, name))
                        return;
                    call.resultS32(target != nullptr && api().entityResetProperty(target, name.c_str()) != 0);
                }},
                {"entities", "entity-apply-impulse", "IFFF:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    FalconVec3 impulse;
                    if (!vec3(call, 1, impulse))
                        return;
                    call.resultS32(target != nullptr && api().entityApplyImpulse(target, impulse) != 0);
                }},
                {"entities", "entity-apply-knockback", "IFFF:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    FalconVec3 push;
                    if (!vec3(call, 1, push))
                        return;
                    call.resultS32(target != nullptr
                                   && api().entityApplyKnockback(target, push.x, push.y, push.z) != 0);
                }},
                {"entities", "entity-look-at", "IFFF:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    FalconVec3 point;
                    if (!vec3(call, 1, point))
                        return;
                    call.resultS32(target != nullptr && api().entityLookAt(target, point) != 0);
                }},
                {"entities", "entity-set-rotation", "Iff:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    if (!finite(call, call.f32(1)) || !finite(call, call.f32(2)))
                        return;
                    call.resultS32(target != nullptr && api().entitySetRotation(target, call.f32(1), call.f32(2)) != 0);
                }},
                {"entities", "entity-play-animation", "Iii:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    std::string animation;
                    if (!call.string(1, animation))
                        return;
                    call.resultS32(target != nullptr && api().entityPlayAnimation(target, animation.c_str()) != 0);
                }},
                {"entities", "entity-execute-command", "Iii:i", [](Call &call) {
                    FalconEntity *target = entity(call.u64(0));
                    std::string line;
                    if (!call.string(1, line))
                        return;
                    call.resultS32(target == nullptr ? -1 : api().entityExecuteCommand(target, line.c_str()));
                }},
                {"items", "item-flag", "ii:i", [](Call &call) {
                    call.resultS32(api().itemFlag(item(call, 0), call.u32(1)) != 0);
                }},
                {"items", "item-set-flag", "iii:i", [](Call &call) {
                    call.resultS32(api().itemSetFlag(item(call, 0), call.u32(1), call.flag(2) ? 1 : 0) != 0);
                }},
                {"items", "item-lock-mode", "i:i", [](Call &call) {
                    call.resultS32((int32_t) api().itemLockMode(item(call, 0)));
                }},
                {"items", "item-set-lock-mode", "ii:i", [](Call &call) {
                    call.resultS32(api().itemSetLockMode(item(call, 0), call.u32(1)) != 0);
                }},
                {"items", "item-block-list-count", "ii:i", [](Call &call) {
                    call.resultS32((int32_t) api().itemBlockListCount(item(call, 0), call.u32(1)));
                }},
                {"items", "item-block-list-at", "iiii:", [](Call &call) {
                    call.returnOptionalString(3, api().itemBlockListAt(item(call, 0), call.u32(1), call.u32(2)));
                }},
                {"items", "item-set-block-list", "iiii:i", [](Call &call) {
                    std::vector<std::string> blocks;
                    if (!call.stringList(call.u32(2), call.u32(3), blocks))
                        return;
                    std::vector<const char *> names;
                    for (const std::string &block: blocks)
                        names.push_back(block.c_str());
                    call.resultS32(api().itemSetBlockList(item(call, 0), call.u32(1), names.data(),
                                                          (uint32_t) names.size())
                                   != 0);
                }},
                {"items", "item-dye-color", "i:I", [](Call &call) {
                    call.resultS64(api().itemDyeColor(item(call, 0)));
                }},
                {"items", "item-set-dye-color", "iI:i", [](Call &call) {
                    call.resultS32(api().itemSetDyeColor(item(call, 0), call.s64(1)) != 0);
                }},
                {"items", "item-can-enchant", "iii:i", [](Call &call) {
                    call.resultS32(api().itemCanEnchant(item(call, 0), call.u32(1), call.s32(2)) != 0);
                }},
                {"levels", "level-query-entities", "iiiiiiiiiFFFFiiii:", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    std::string type;
                    std::string family;
                    std::string tag;
                    std::string name;
                    FalconVec3 location;
                    if (!call.string(1, type) || !call.string(3, family) || !call.string(5, tag)
                        || !call.string(7, name) || !vec3(call, 9, location) || !finite(call, call.f64(12)))
                        return;
                    const FalconEntityQuery query{(uint32_t) sizeof(FalconEntityQuery), type.c_str(), family.c_str(),
                                                  tag.c_str(), name.c_str(), location, call.f64(12), call.u32(13),
                                                  call.u32(14), call.flag(15) ? 1 : 0};
                    std::vector<FalconEntity *> found;
                    if (target != nullptr) {
                        found.resize(api().levelQueryEntities(target, &query, nullptr, 0));
                        const uint32_t capacity = (uint32_t) found.size();
                        found.resize(std::min(api().levelQueryEntities(target, &query, found.data(), capacity),
                                              capacity));
                    }
                    std::vector<uint64_t> ids;
                    for (FalconEntity *value: found)
                        ids.push_back(idOf(value));
                    returnList(call, 16, ids.data(), (uint32_t) ids.size(), sizeof(uint64_t), alignof(uint64_t));
                }},
                {"levels", "level-fill-blocks", "iiiiiiiiiiiiiiii:I", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    std::string name;
                    std::string states;
                    GuestBlockFilter filter;
                    if (!call.string(7, name) || !call.string(9, states) || !filter.read(call, 11))
                        return;
                    call.resultS64(target == nullptr ? -1
                                                     : api().levelFillBlocks(target, blockPos(call, 1),
                                                                             blockPos(call, 4), name.c_str(),
                                                                             states.empty() ? nullptr : states.c_str(),
                                                                             &filter.mFilter));
                }},
                {"levels", "level-clone-blocks", "iiiiiiiiiiiiiiii:i", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    GuestBlockFilter filter;
                    if (!filter.read(call, 11))
                        return;
                    call.resultS32(target != nullptr
                                   && api().levelCloneBlocks(target, blockPos(call, 1), blockPos(call, 4),
                                                             blockPos(call, 7), call.u32(10), &filter.mFilter)
                                              != 0);
                }},
                {"levels", "level-get-blocks", "iiiiiiiiiiiii:", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    GuestBlockFilter filter;
                    if (!filter.read(call, 7))
                        return;
                    static_assert(sizeof(FalconBlockPos) == 12 && alignof(FalconBlockPos) == 4);
                    std::vector<FalconBlockPos> positions;
                    if (target != nullptr) {
                        const FalconBlockPos low = blockPos(call, 1);
                        const FalconBlockPos high = blockPos(call, 4);
                        positions.resize(api().levelGetBlocks(target, low, high, &filter.mFilter, nullptr, 0));
                        const uint32_t capacity = (uint32_t) positions.size();
                        positions.resize(std::min(
                                api().levelGetBlocks(target, low, high, &filter.mFilter, positions.data(), capacity),
                                capacity));
                    }
                    returnList(call, 12, positions.data(), (uint32_t) positions.size(), sizeof(FalconBlockPos),
                               alignof(FalconBlockPos));
                }},
                {"levels", "level-light-level", "iiiii:i", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    call.resultS32(target == nullptr ? -1
                                                     : api().levelLightLevel(target, blockPos(call, 1),
                                                                             call.flag(4) ? 1 : 0));
                }},
                {"levels", "level-import-structure", "iiiiii:i", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    std::string identifier;
                    std::vector<uint8_t> data;
                    if (target == nullptr || call.u32(4) > 64u * 1024 * 1024) {
                        call.resultS32(0);
                        return;
                    }
                    if (!call.string(1, identifier) || !bytes(call, call.u32(3), call.u32(4), data))
                        return;
                    call.resultS32(api().levelImportStructure(target, identifier.c_str(), data.data(), call.u32(4),
                                                             call.flag(5) ? 1 : 0));
                }},
                {"levels", "level-delete-structure", "iii:i", [](Call &call) {
                    std::string identifier;
                    if (call.string(1, identifier))
                        call.resultS32(api().levelDeleteStructure(level(call, 0), identifier.c_str()));
                }},
                {"levels", "structure-save", "iiiiiiiiiii:i", [](Call &call) {
                    std::string identifier;
                    if (!call.string(0, identifier))
                        return;
                    FalconLevel *target = level(call, 2);
                    call.resultS32(target != nullptr
                                   && api().structureSave(identifier.c_str(), target, blockPos(call, 3),
                                                          blockPos(call, 6), call.flag(9) ? 1 : 0,
                                                          call.flag(10) ? 1 : 0)
                                              != 0);
                }},
                {"levels", "structure-delete", "ii:i", [](Call &call) {
                    std::string identifier;
                    call.resultS32(call.string(0, identifier) && api().structureDelete(identifier.c_str()) != 0);
                }},
                {"levels", "structure-count", ":i", [](Call &call) {
                    call.resultS32((int32_t) api().structureCount());
                }},
                {"levels", "structure-id", "ii:", [](Call &call) {
                    call.returnOptionalString(1, api().structureId(call.u32(0)));
                }},
                {"levels", "loot-from-table", "iiiii:", [](Call &call) {
                    std::string table;
                    FalconItem *tool = nullptr;
                    if (!call.string(0, table) || !optionalItem(call, 2, tool))
                        return;
                    std::vector<FalconItem *> items(MAX_LOOT);
                    const uint32_t count = api().lootFromTable(table.c_str(), tool, items.data(), MAX_LOOT);
                    returnItems(call, 4, items.data(), std::min(count, MAX_LOOT));
                }},
                {"levels", "loot-from-block", "iiiiiii:", [](Call &call) {
                    FalconLevel *target = level(call, 0);
                    FalconItem *tool = nullptr;
                    if (!optionalItem(call, 4, tool))
                        return;
                    std::vector<FalconItem *> items(MAX_LOOT);
                    const uint32_t count = target == nullptr ? 0
                                                             : api().lootFromBlock(target, blockPos(call, 1), tool,
                                                                                   items.data(), MAX_LOOT);
                    returnItems(call, 6, items.data(), std::min(count, MAX_LOOT));
                }},
                {"levels", "loot-from-entity-type", "iiiii:", [](Call &call) {
                    std::string type;
                    FalconItem *tool = nullptr;
                    if (!call.string(0, type) || !optionalItem(call, 2, tool))
                        return;
                    std::vector<FalconItem *> items(MAX_LOOT);
                    const uint32_t count = api().lootFromEntityType(type.c_str(), tool, items.data(), MAX_LOOT);
                    returnItems(call, 4, items.data(), std::min(count, MAX_LOOT));
                }},
                {"players", "player-send-title-timed", "Iiiiiiiii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    std::string title;
                    std::string subtitle;
                    bool hasSubtitle = false;
                    if (!call.string(1, title) || !optionalString(call, 3, hasSubtitle, subtitle))
                        return;
                    call.resultS32(target != nullptr
                                   && api().playerSendTitleTimed(target, title.c_str(),
                                                                 hasSubtitle ? subtitle.c_str() : nullptr,
                                                                 call.s32(6), call.s32(7), call.s32(8))
                                              != 0);
                }},
                {"players", "player-send-text", "Iiii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    std::string message;
                    if (!call.string(2, message))
                        return;
                    call.resultS32(target != nullptr
                                   && api().playerSendText(target, call.u32(1), message.c_str()) != 0);
                }},
                {"players", "player-send-toast", "Iiiii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    std::string title;
                    std::string message;
                    if (!call.string(1, title) || !call.string(3, message))
                        return;
                    call.resultS32(target != nullptr
                                   && api().playerSendToast(target, title.c_str(), message.c_str()) != 0);
                }},
                {"players", "player-set-hud-visible", "Iiiii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    bool hasElements = false;
                    if (!call.option(call.u32(2), hasElements))
                        return;
                    std::vector<uint32_t> elements;
                    if (hasElements) {
                        const uint8_t *list = guestList(call, call.u32(3), call.u32(4), sizeof(uint32_t));
                        if (list == nullptr)
                            return;
                        elements.resize(call.u32(4));
                        if (!elements.empty())
                            std::memcpy(elements.data(), list, elements.size() * sizeof(uint32_t));
                    }
                    call.resultS32(target != nullptr
                                   && api().playerSetHudVisible(target, call.flag(1) ? 1 : 0,
                                                                hasElements ? elements.data() : nullptr,
                                                                (uint32_t) elements.size())
                                              != 0);
                }},
                {"players", "player-is-hud-element-hidden", "Ii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultS32(target != nullptr && api().playerIsHudElementHidden(target, call.u32(1)) != 0);
                }},
                {"players", "player-push-fog", "Iiiiii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    std::string fog;
                    std::string tag;
                    bool hasTag = false;
                    if (!call.string(1, fog) || !optionalString(call, 3, hasTag, tag))
                        return;
                    call.resultS32(target == nullptr ? -1
                                                     : api().playerPushFog(target, fog.c_str(),
                                                                           hasTag ? tag.c_str() : nullptr));
                }},
                {"players", "player-pop-fog", "Iiiii:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    std::string tag;
                    bool hasTag = false;
                    if (!optionalString(call, 1, hasTag, tag))
                        return;
                    const char *popped = target == nullptr ? nullptr
                                                           : api().playerPopFog(target, hasTag ? tag.c_str() : nullptr);
                    call.returnOptionalString(4, popped);
                }},
                {"players", "player-remove-fog", "Iiii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    std::string tag;
                    bool hasTag = false;
                    if (!optionalString(call, 1, hasTag, tag))
                        return;
                    call.resultS32(target != nullptr
                                   && api().playerRemoveFog(target, hasTag ? tag.c_str() : nullptr) != 0);
                }},
                {"players", "player-set-camera-facing", "IiiiFFFiFFFiIfi:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    std::string preset;
                    bool hasLocation = false;
                    bool hasFacing = false;
                    bool hasEntity = false;
                    FalconVec3 location{};
                    FalconVec3 facing{};
                    if (!call.string(1, preset) || !call.option(call.u32(3), hasLocation)
                        || !call.option(call.u32(7), hasFacing) || !call.option(call.u32(11), hasEntity)
                        || (hasLocation && !vec3(call, 4, location)) || (hasFacing && !vec3(call, 8, facing))
                        || !finite(call, call.f32(13)))
                        return;
                    FalconEntity *facingEntity = hasEntity ? entity(call.u64(12)) : nullptr;
                    if (hasEntity && facingEntity == nullptr) {
                        call.resultS32(0);
                        return;
                    }
                    call.resultS32(target != nullptr
                                   && api().playerSetCameraFacing(target, preset.c_str(),
                                                                  hasLocation ? &location : nullptr,
                                                                  hasFacing ? &facing : nullptr, facingEntity,
                                                                  call.f32(13), call.u32(14))
                                              != 0);
                }},
                {"players", "player-set-camera-fov", "Iffi:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    if (!finite(call, call.f32(1)) || !finite(call, call.f32(2)))
                        return;
                    call.resultS32(target != nullptr
                                   && api().playerSetCameraFov(target, call.f32(1), call.f32(2), call.u32(3)) != 0);
                }},
                {"players", "player-shake-camera", "Iffi:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    if (!finite(call, call.f32(1)) || !finite(call, call.f32(2)))
                        return;
                    call.resultS32(target != nullptr
                                   && api().playerShakeCamera(target, call.f32(1), call.f32(2), call.u32(3)) != 0);
                }},
                {"players", "player-stop-camera-shake", "I:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultS32(target != nullptr && api().playerStopCameraShake(target) != 0);
                }},
                {"players", "player-attach-camera", "IiI:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    bool hasEntity = false;
                    if (!call.option(call.u32(1), hasEntity))
                        return;
                    FalconEntity *attached = hasEntity ? entity(call.u64(2)) : nullptr;
                    call.resultS32(target != nullptr && (!hasEntity || attached != nullptr)
                                   && api().playerAttachCamera(target, attached) != 0);
                }},
                {"players", "player-set-input-permission", "Iii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultS32(target != nullptr
                                   && api().playerSetInputPermission(target, call.u32(1), call.flag(2) ? 1 : 0) != 0);
                }},
                {"players", "player-input-permission", "Ii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultS32(target == nullptr ? -1 : api().playerInputPermission(target, call.u32(1)));
                }},
                {"players", "player-play-music", "Iiiffii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    std::string track;
                    if (!call.string(1, track) || !finite(call, call.f32(3)) || !finite(call, call.f32(4)))
                        return;
                    call.resultS32(target != nullptr
                                   && api().playerPlayMusic(target, track.c_str(), call.f32(3), call.f32(4),
                                                            call.flag(5) ? 1 : 0, call.flag(6) ? 1 : 0)
                                              != 0);
                }},
                {"players", "player-stop-music", "If:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    if (!finite(call, call.f32(1)))
                        return;
                    call.resultS32(target != nullptr && api().playerStopMusic(target, call.f32(1)) != 0);
                }},
                {"players", "player-input-mode", "I:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultS32(target == nullptr ? 0 : (int32_t) api().playerInputMode(target));
                }},
                {"players", "player-button-pressed", "Ii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultS32(target != nullptr && api().playerButtonPressed(target, call.u32(1)) != 0);
                }},
                {"players", "player-movement-vector", "Ii:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    float axes[2] = {0.0f, 0.0f};
                    const bool found = target != nullptr && api().playerMovementVector(target, &axes[0], &axes[1]) != 0;
                    // option<tuple<f32, f32>>: the discriminant byte, the tuple from offset 4
                    uint8_t buffer[12] = {};
                    buffer[0] = found ? 1 : 0;
                    if (found)
                        std::memcpy(buffer + 4, axes, sizeof(axes));
                    call.write(call.u32(1), buffer, sizeof(buffer));
                }},
                {"players", "player-experience", "Ii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultS32(target == nullptr ? 0 : api().playerExperience(target, call.u32(1)));
                }},
                {"players", "player-add-experience", "Ii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultS32(target == nullptr ? 0 : api().playerAddExperience(target, call.s32(1)));
                }},
                {"players", "player-add-levels", "Ii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.resultS32(target == nullptr ? 0 : api().playerAddLevels(target, call.s32(1)));
                }},
                {"players", "player-chat-style", "Iii:", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    call.returnOptionalString(2, target == nullptr ? nullptr
                                                                   : api().playerChatStyle(target, call.u32(1)));
                }},
                {"players", "player-set-chat-style", "Iiii:i", [](Call &call) {
                    FalconPlayer *target = player(call.u64(0));
                    std::string value;
                    if (!call.string(2, value))
                        return;
                    call.resultS32(target != nullptr
                                   && api().playerSetChatStyle(target, call.u32(1), value.c_str()) != 0);
                }},
        };
    }
}

const std::vector<WasmImports::Definition> &WasmImports::all() {
    static const std::vector<Definition> definitions = build();
    return definitions;
}
