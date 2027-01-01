#include "World/Level/Block/Systems/RandomTickSystem.h"

#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Block/Systems/CopperSystem.h"
#include "Network/ServerNetworkHandler.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "Scripting/ScriptEngine.h"
#include "World/Level/Level.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Chunk/SubChunk.h"
#include "World/Level/Block/BlockNames.h"

#include <array>
#include <bit>
#include <cstdlib>
#include <random>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace {
    // most sampled blocks (stone, dirt, ores) react to nothing: dropped before the candidate copy;
    // copper weathering runs through CopperSystem, not the block class
    bool ticksRandomly(const Block &block) {
        static std::unordered_map<const Block *, bool> cache;
        const auto found = cache.find(&block);
        if (found != cache.end())
            return found->second;

        const bool ticks = block.hasRandomTick() || !CopperSystem::oxidizedOf(block.getIdentifier()).empty();
        cache.emplace(&block, ticks);
        return ticks;
    }

    // a pack block has no class: it ticks for the scripts' onRandomTick
    bool isScriptedBlock(const BlockState &state) {
        const CustomBlockDefinition *custom = CustomContentRegistry::getInstance().findBlock(state.mName);
        return custom != nullptr && (!custom->mCustomComponents.empty() || !custom->mPermutations.empty());
    }

    struct TickBlock {
        const Block *mBlock = nullptr;
        bool mEligible = false;
    };

    TickBlock classify(const BlockState &state) {
        if (state.mName == BlockNames::AIR)
            return {};

        const Block *block = VanillaBlocks::fromState(state);
        return {block, block != nullptr ? ticksRandomly(*block) : isScriptedBlock(state)};
    }

    bool stateTicksRandomly(const BlockState &state) {
        return classify(state).mEligible;
    }

    // Collection runs before callbacks. Interned states recur across chunks and their classification
    // is stable throughout this pass, including when several packs provide custom blocks.
    struct TickClassification {
        const BlockState *mState = nullptr;
        TickBlock mResult;
    };

    struct Candidate {
        Vector3i mPosition;
        const Block *mBlock;
        // set for a pack block, mBlock is null then
        std::string_view mCustom;
    };

    std::mt19937 &generator() {
        static std::mt19937 random(std::random_device{}());
        return random;
    }

    constexpr uint32_t UPDATE_INCREMENT = 0x3c6ef35f;

    uint32_t &updateState() {
        static uint32_t state = UPDATE_INCREMENT;
        return state;
    }

    // the state after as many draws, without making them: most chunks have nothing that ticks
    uint32_t skipDraws(uint32_t state, uint32_t draws) {
        uint32_t multiplier = 3, increment = UPDATE_INCREMENT;
        for (; draws != 0; draws >>= 1) {
            if ((draws & 1) != 0)
                state = state * multiplier + increment;
            increment += increment * multiplier;
            multiplier *= multiplier;
        }
        return state;
    }

    // what the game draws for each section up to the highest that is not empty
    constexpr float DRAWS_PER_SECTION = 2.5f;
}

int RandomTickSystem::nextInt(int bound) {
    if (bound <= 1)
        return 0;

    std::uniform_int_distribution<int> distribution(0, bound - 1);
    return distribution(generator());
}

float RandomTickSystem::nextFloat() {
    std::uniform_real_distribution<float> distribution(0.0f, 1.0f);
    return distribution(generator());
}

int RandomTickSystem::getFullLight(Level &level, const Vector3i &position) {
    if (position.y < level.getMinY() || position.y > level.getMaxY())
        return 0;

    LevelChunk *chunk = level.peekChunkPtr(position.x >> 4, position.z >> 4);
    if (chunk == nullptr)
        return 0;

    const int localX = position.x & 15;
    const int localZ = position.z & 15;

    const int blockLight = chunk->hasBlockLight() ? chunk->getBlockLight(localX, position.y, localZ) : 0;
    if (!level.hasSkyLight())
        return blockLight;

    const int skyLight = level.getSkyLightAt(position.x, position.y, position.z) - level.getSkyLightSubtracted();
    return skyLight > blockLight ? skyLight : blockLight;
}

int RandomTickSystem::getBlockLight(Level &level, const Vector3i &position) {
    if (position.y < level.getMinY() || position.y > level.getMaxY())
        return 0;

    LevelChunk *chunk = level.peekChunkPtr(position.x >> 4, position.z >> 4);
    if (chunk == nullptr || !chunk->hasBlockLight())
        return 0;

    return chunk->getBlockLight(position.x & 15, position.y, position.z & 15);
}

void RandomTickSystem::tick(ServerNetworkHandler &owner, Level &level) {
    const int32_t speed = level.getGameRules().getInt("randomtickspeed");
    if (speed <= 0)
        return;

    // thousands of picks per tick: reused buffer, block pointer instead of a state copy
    static std::vector<Candidate> candidates;
    candidates.clear();

    std::array<TickClassification, 1024> classifications{};
    uint32_t lcgState = updateState();
    const int32_t lowestSection = (level.getMinY() - LevelChunk::MIN_Y) >> 4;
    const auto &chunks = level.getActiveChunkOrder();
    constexpr size_t PREFETCH_DISTANCE = 16;
    for (size_t i = 0; i < chunks.size(); ++i) {
        if (i + PREFETCH_DISTANCE < chunks.size() && chunks[i + PREFETCH_DISTANCE] != nullptr)
            chunks[i + PREFETCH_DISTANCE]->prefetchRandomTickSections();
        const LevelChunk *chunk = chunks[i];
        if (chunk == nullptr)
            continue;

        const auto sections = chunk->getRandomTickSections(stateTicksRandomly);
        const int32_t height = std::bit_width(sections.mNonEmpty) - lowestSection;
        if (height <= 0)
            continue;
        // spread over the whole column: a section full of stone takes its share of the draws
        const int32_t draws = (int32_t) ((float) height * DRAWS_PER_SECTION) * speed;
        if (sections.mEligible == 0) {
            lcgState = skipDraws(lcgState, (uint32_t) draws);
            continue;
        }

        for (int32_t draw = 0; draw < draws; ++draw) {
            lcgState = lcgState * 3 + UPDATE_INCREMENT;
            const uint32_t value = (uint32_t) std::abs((int32_t) lcgState >> 2);
            const int32_t y = (int32_t) ((value >> 16) % (uint32_t) (height * 16));
            const int32_t index = lowestSection + (y >> 4);
            if ((sections.mEligible >> index & 1u) == 0)
                continue;

            const int localX = (int) (value & 0x0f);
            const int localZ = (int) ((value >> 8) & 0x0f);
            const BlockState *state = chunk->getSubChunk(index).getPotentialRandomTickState(localX, y & 15, localZ);
            if (state == nullptr)
                continue;
            const uintptr_t address = reinterpret_cast<uintptr_t>(state);
            auto &lookup = classifications[((address >> 4) ^ (address >> 14)) & (classifications.size() - 1)];
            if (lookup.mState != state)
                lookup = {state, classify(*state)};
            if (!lookup.mResult.mEligible)
                continue;

            Candidate candidate;
            candidate.mPosition = Vector3i((chunk->getX() << 4) + localX, LevelChunk::MIN_Y + index * 16 + (y & 15),
                                           (chunk->getZ() << 4) + localZ);
            candidate.mBlock = lookup.mResult.mBlock;
            if (candidate.mBlock == nullptr)
                candidate.mCustom = state->mName;
            candidates.push_back(candidate);
        }
    }
    updateState() = lcgState;

    // collect then tick: reactions never modify chunks mid-iteration; re-read, an earlier tick may have
    // replaced it
    for (const Candidate &candidate: candidates) {
        const Vector3i &position = candidate.mPosition;
        if (level.isSpawnProtected(position))
            continue;
        const BlockState *before = level.peekBlockPtr(position.x, position.y, position.z);
        if (before == nullptr || VanillaBlocks::fromState(*before) != candidate.mBlock)
            continue;

        if (candidate.mBlock == nullptr) {
            if (before->mName == candidate.mCustom)
                owner.getScriptEngine().onCustomBlockRandomTick(level, before->mName, position);
            continue;
        }

        // palettes point to interned states that outlive block changes
        candidate.mBlock->onRandomTick(owner, level, position, *before);

        if (const BlockState *after = level.peekBlockPtr(position.x, position.y, position.z))
            CopperSystem::onRandomTick(owner, level, position, *after);
    }
}
