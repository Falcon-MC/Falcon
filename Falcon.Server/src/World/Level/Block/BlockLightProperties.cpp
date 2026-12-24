#include "World/Level/Block/BlockLightProperties.h"

#include "Scripting/Content/CustomContentRegistry.h"
#include "World/Level/Block/BlockData.h"
#include "World/Level/Block/BlockIdentifier.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/VanillaBlocks.h"

namespace {
    const int32_t FILTER_SHIFT = 8;
    const int32_t DIFFUSES_BIT = 1 << 16;
    const int32_t TRANSPARENT_BIT = 1 << 17;
    const int32_t FULL_FILTER = 15;

    bool isLightIce(const std::string &identifier) {
        return BlockIdentifier::equalsAny(identifier,
                                          {"minecraft:ice", "minecraft:frosted_ice", BlockNames::BRITTLE_ICE});
    }

    // ice takes 1 like leaves and still tops the heightmap
    bool diffusesSkyLight(const std::string &identifier) {
        return identifier == "minecraft:web" || BlockIdentifier::endsWith(identifier, "_leaves")
               || identifier == "minecraft:azalea_leaves_flowered" || isLightIce(identifier);
    }

    int lightFilterOverride(const BlockState &state) {
        const std::string &identifier = state.mName;
        if (BlockIdentifier::equalsAny(identifier, {"minecraft:water", "minecraft:flowing_water", "minecraft:lava",
                                                    "minecraft:flowing_lava"}))
            return 2;

        if (isLightIce(identifier))
            return 1;

        if (identifier == "minecraft:packed_ice")
            return FULL_FILTER;

        if (BlockIdentifier::equalsAny(identifier, {"minecraft:slime", "minecraft:honey_block", "minecraft:barrier"}))
            return 1;

        // lava stops more light than the other contents
        if (identifier == "minecraft:cauldron")
            return state.mStates.getString("cauldron_liquid", "water") == "lava"
                                   && state.mStates.getInt("fill_level", 0) > 0
                           ? 14
                           : 3;

        if (identifier == "minecraft:daylight_detector" || identifier == "minecraft:daylight_detector_inverted")
            return 0;

        return -1;
    }

    // a block of a pack, a script or a plugin: what its components say, opaque without them
    int32_t customLight(const CustomBlockTraits &traits) {
        const int32_t packed = traits.mLightEmission | (traits.mLightDampening << FILTER_SHIFT);
        return traits.mLightDampening < FULL_FILTER ? packed | TRANSPARENT_BIT : packed;
    }

    int32_t compute(const BlockState &state) {
        const BlockData *data = BlockDataTable::find(state.mName.c_str());
        if (data == nullptr) {
            const CustomBlockDefinition *custom = CustomContentRegistry::getInstance().findBlock(state.mName);
            return custom == nullptr ? TRANSPARENT_BIT : customLight(custom->traitsOf(state.getHash()));
        }

        int filter = lightFilterOverride(state);
        if (filter < 0)
            filter = data->mSolid && !data->mTransparent ? FULL_FILTER : 1;

        int emission = data->mLightEmission;
        if (const Block *block = VanillaBlocks::fromIdentifier(state.mName))
            emission = block->getLightEmission(state, emission);

        int32_t packed = (int32_t) (emission & 0xFF) | ((filter & 0xFF) << FILTER_SHIFT);
        if (diffusesSkyLight(state.mName))
            packed |= DIFFUSES_BIT;

        if (data->mTransparent)
            packed |= TRANSPARENT_BIT;

        return packed;
    }
}

int32_t BlockLightProperties::packed(const BlockState &state) {
    int32_t cached = state.getCachedLightProperties();
    if (cached < 0) {
        cached = compute(state);
        state.cacheLightProperties(cached);
    }

    return cached;
}
