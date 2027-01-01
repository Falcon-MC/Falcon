#include "Scripting/Binding/ScriptBlockActions.h"

#include "Network/Handler/BlockActionHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/BlockStateHasher.h"
#include "Protocol/Packets/UpdateBlockPacket.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "Scripting/ScriptEngine.h"
#include "World/Level/Block/Actor/BlockActor.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/BaseRailBlock.h"
#include "World/Level/Block/BlockLightProperties.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/BlockPaletteRegistry.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Level.h"

#include <algorithm>
#include <memory>
#include <vector>

namespace {
    bool inHeight(const Level &level, int32_t y) {
        return y >= level.getMinY() && y <= level.getMaxY();
    }

    bool loaded(Level &level, const Vector3i &position) {
        return level.peekChunkPtr(position.x >> 4, position.z >> 4) != nullptr;
    }
}

bool ScriptBlockActions::isBlockType(const std::string &identifier) {
    const std::vector<std::string> &names = BlockPaletteRegistry::getInstance().getBlockNames();
    return std::find(names.begin(), names.end(), identifier) != names.end()
           || CustomContentRegistry::getInstance().findBlock(identifier) != nullptr;
}

static bool writeBlock(ServerNetworkHandler &host, Level &level, int32_t x, int32_t y, int32_t z,
                       const BlockState &state, bool restoringActor) {
    const BlockState previous = level.getBlockState(x, y, z);
    const Vector3i position(x, y, z);
    BlockState turned = state;
    if (previous.mName != state.mName) {
        level.cancelUpdate(position);
        // a rail joins the ones around it at once
        if (const auto *rail = restoringActor ? nullptr : VanillaBlocks::getAs<BaseRailBlock>(state.mName))
            rail->onPlacing(host, level, position, turned);
    }
    level.setBlockState(x, y, z, turned);

    const BlockState placed = level.getBlockState(x, y, z);
    UpdateBlockPacket update;
    update.mBlockPosition = position;
    update.mRuntimeId = (uint32_t) BlockStateHasher::hash(placed.mName, placed.mStates);
    update.mFlags = UpdateBlockPacket::Flag::All;
    update.mDataLayer = 0;
    BlockActionHandler::broadcastToViewers(host, level, Vector3f((float) x + 0.5f, (float) y + 0.5f, (float) z + 0.5f),
                                           update);
    // a clone writes the blocks as it copied them
    if (!restoringActor) {
        BlockActionHandler::keepReplacedWater(host, level, position, previous);
        if (previous.mName != placed.mName)
            BlockActionHandler::fillWaterPlant(host, level, position);
    }

    ScriptEngine &engine = host.getScriptEngine();
    if (previous.mName != placed.mName) {
        // a clone installs its saved container below, without pairing an empty one first
        if (!restoringActor)
            level.onBlockPlaced(position, placed, true);
        engine.onCustomBlockPlaced(level, position, placed, previous);
    } else if (!(previous.mStates == placed.mStates)) {
        engine.onCustomBlockStateChange(level, position, placed, previous);
    }
    return true;
}

bool ScriptBlockActions::setBlock(ServerNetworkHandler &host, Level &level, int32_t x, int32_t y, int32_t z,
                                  const BlockState &state) {
    return writeBlock(host, level, x, y, z, state, false);
}

int32_t ScriptBlockActions::lightLevel(Level &level, const Vector3i &at, bool sky) {
    if (!inHeight(level, at.y) || !loaded(level, at))
        return -1;
    const int skyLight = level.getSkyLightAt(at.x, at.y, at.z);
    if (sky)
        return skyLight;
    // an opaque block is dark inside
    const BlockState *state = level.peekBlockPtr(at.x, at.y, at.z);
    if (state != nullptr && BlockLightProperties::lightFilter(BlockLightProperties::packed(*state)) >= 15)
        return 0;
    return std::max(level.getBlockLightAt(at.x, at.y, at.z), std::max(skyLight - level.getSkyLightSubtracted(), 0));
}

ScriptBlockActions::CloneResult ScriptBlockActions::clone(ServerNetworkHandler &host, Level &level,
                                                          const Vector3i &begin, const Vector3i &end,
                                                          const Vector3i &destination, CloneMode mode,
                                                          const std::function<bool(const BlockState &)> &copied) {
    const Vector3i low(std::min(begin.x, end.x), std::min(begin.y, end.y), std::min(begin.z, end.z));
    const Vector3i high(std::max(begin.x, end.x), std::max(begin.y, end.y), std::max(begin.z, end.z));
    const Vector3i span(high.x - low.x + 1, high.y - low.y + 1, high.z - low.z + 1);
    const bool overlaps = destination.x <= high.x && destination.x + span.x - 1 >= low.x && destination.y <= high.y
                          && destination.y + span.y - 1 >= low.y && destination.z <= high.z
                          && destination.z + span.z - 1 >= low.z;
    // Copy refuses an overlap, ForceCopy and Move take it
    if (mode == CloneMode::Copy && overlaps)
        return CloneResult::Overlap;

    struct Copied {
        Vector3i mOffset;
        BlockState mState;
        bool mHasActor = false;
        Tag mActor;
    };
    std::vector<Copied> blocks;
    for (int32_t x = low.x; x <= high.x; ++x) {
        for (int32_t y = low.y; y <= high.y; ++y) {
            for (int32_t z = low.z; z <= high.z; ++z) {
                if (!inHeight(level, y) || !loaded(level, Vector3i(x, y, z)))
                    return CloneResult::Unloaded;
                const BlockState state = level.getBlockState(x, y, z);
                if (copied && !copied(state))
                    continue;
                Copied entry;
                entry.mOffset = Vector3i(x - low.x, y - low.y, z - low.z);
                entry.mState = state;
                if (BlockActor *actor = level.getBlockActors().find(Vector3i(x, y, z))) {
                    entry.mHasActor = true;
                    entry.mActor = actor->saveNbt();
                    entry.mActor.putString("id", actor->getBlockActorId());
                }
                blocks.push_back(entry);
            }
        }
    }
    if (mode == CloneMode::Move) {
        for (const Copied &entry: blocks) {
            const Vector3i source(low.x + entry.mOffset.x, low.y + entry.mOffset.y, low.z + entry.mOffset.z);
            level.getBlockActors().remove(source);
            setBlock(host, level, source.x, source.y, source.z, BlockState(BlockNames::AIR));
        }
    }
    for (const Copied &entry: blocks) {
        const Vector3i target(destination.x + entry.mOffset.x, destination.y + entry.mOffset.y,
                              destination.z + entry.mOffset.z);
        if (!inHeight(level, target.y) || !loaded(level, target))
            continue;
        level.getBlockActors().remove(target);
        writeBlock(host, level, target.x, target.y, target.z, entry.mState, entry.mHasActor);
        std::unique_ptr<BlockActor> actor = entry.mHasActor ? BlockActorStore::create(entry.mActor.getString("id"))
                                                            : nullptr;
        if (actor == nullptr)
            continue;
        actor->loadNbt(entry.mActor, host.getCodecContext());
        actor->setPosition(target);
        BlockActor &placed = *actor;
        level.getBlockActors().insert(std::move(actor));
        BlockActionHandler::broadcastBlockActorData(host, level, placed);
    }
    return CloneResult::Done;
}
