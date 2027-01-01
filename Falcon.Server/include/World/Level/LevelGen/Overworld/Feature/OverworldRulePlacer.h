#pragma once

#include "World/Level/Block/Block.h"

#include <cstdint>
#include <random>
#include <string>
#include <vector>

struct BehaviorPack;
class BiomeFeatureEntry;
class BlockManager;
class LevelChunk;
class OverworldClimate;

// the feature rules whose feature is ported, scattered and shaped like the game's feature rules
class OverworldRulePlacer {
public:
    struct SnapOptions {
        int32_t mVerticalSearchRange = 0;
        int32_t mSurface = 1;
        bool mAllowAirPlacement = true;
        bool mAllowNonAirPlacement = false;
        bool mAllowUnderwaterPlacement = false;
        bool mEmbedInSurface = false;
        std::vector<std::string> mAllowedSurfaceBlocks;
    };

    static bool snapPosition(BlockManager &blocks, const SnapOptions &snap, int32_t x, int32_t y, int32_t z,
                             std::mt19937 &random, int32_t (&position)[3]);

    static void loadPacks(const std::vector<BehaviorPack> &packs);

    // true when apply places this rule: the feature builder skips it
    static bool handles(const BiomeFeatureEntry &entry);

    // jigsaw feature pieces; false when unported: nothing drawn
    static bool placeFeature(BlockManager &blocks, const std::string &feature, int32_t x, int32_t y, int32_t z,
                             std::mt19937 &random);

    // pass by pass, biomes in the order the game visits them; with more than one, each rule only places in its own
    // biome
    static void apply(BlockManager &blocks, const LevelChunk &chunk, const OverworldClimate &climate,
                      uint32_t levelSeed, const std::vector<int32_t> &biomes);

    // for the climate-less single-biome generators; math.random draws from their decoration random, their own
    // decoration continues from it
    static void applyBiome(BlockManager &blocks, const LevelChunk &chunk, uint32_t levelSeed, int32_t biome,
                           std::mt19937 &decoration);

    static void applyPackBiomeRules(BlockManager &blocks, const LevelChunk &chunk, int32_t biome,
                                    uint32_t decorationSeed);

    // draws without placing: each rule reseeds `shared`, then draws its chance, iterations and coordinates;
    // the generator's decoration continues from the last rule's state
    static void drawBiomeRules(BlockManager &blocks, const LevelChunk &chunk, int32_t biome, uint32_t decorationSeed,
                               std::mt19937 &shared);

    // one vein of OreFeature, for generators placing their own ores
    static bool placeOreVein(BlockManager &blocks, int32_t count, Block (*places)(),
                             const std::vector<std::string> &mayReplace, int32_t x, int32_t y, int32_t z,
                             std::mt19937 &random);

    // one of the game's data-driven features, placed at the position with the rule's random
    struct TreeDefinition;
    struct GeodeDefinition;
    struct MultifaceDefinition;
    struct VegetationPatchDefinition;
    struct GrowingPlantDefinition;

    static bool placeTree(BlockManager &blocks, const TreeDefinition &tree, int32_t x, int32_t y, int32_t z,
                          std::mt19937 &random);

    static bool placeGeode(BlockManager &blocks, const GeodeDefinition &geode, int32_t x, int32_t y, int32_t z,
                           std::mt19937 &random);

    static bool placeMultiface(BlockManager &blocks, const MultifaceDefinition &multiface, int32_t x, int32_t y,
                               int32_t z, std::mt19937 &random);

    // placements, depth: what is left of the pack feature that placed the patch, for its own vegetation feature
    static bool placeVegetationPatch(BlockManager &blocks, const VegetationPatchDefinition &patch, int32_t x,
                                     int32_t y, int32_t z, std::mt19937 &random, int32_t &placements, int32_t depth);

    static bool placeGrowingPlant(BlockManager &blocks, const GrowingPlantDefinition &plant, int32_t x, int32_t y,
                                  int32_t z, std::mt19937 &random);

private:
    struct DiskDefinition;
    struct SeagrassDefinition;
    struct ScatterDefinition;
    struct SingleBlockDefinition;
    struct WeightedDefinition;
    struct AggregateDefinition;
    struct LegacyTreeDefinition;
    struct ThresholdDefinition;
    struct SnapDefinition;
    struct BlobDefinition;
    struct LegacyFlowerDefinition;
    struct DripstoneDefinition;
    struct SequenceDefinition;

    struct FossilDefinition;

    // one of the game's features a rule or another feature places
    struct Placed {
        const SeagrassDefinition *mSeagrass = nullptr;
        const ScatterDefinition *mScatter = nullptr;
        const SingleBlockDefinition *mSingleBlock = nullptr;
        const WeightedDefinition *mWeighted = nullptr;
        const AggregateDefinition *mAggregate = nullptr;
        const TreeDefinition *mTree = nullptr;
        // the game's own leaf litter feature
        bool mLeafLitter = false;
        // the game's own brown and red mushroom features
        Block (*mMushroom)() = nullptr;
        // beehive_search_feature
        bool mBeehiveSearch = false;
        // the game's own huge mushroom features, the cap null for a random type
        bool mHugeMushroom = false;
        Block (*mHugeMushroomCap)() = nullptr;
        const ThresholdDefinition *mThreshold = nullptr;
        const SnapDefinition *mSnap = nullptr;
        const BlobDefinition *mBlob = nullptr;
        const MultifaceDefinition *mMultiface = nullptr;
        // the game's own dripstone and sulfur spike features, and large_dripstone_feature
        const DripstoneDefinition *mDripstoneCluster = nullptr;
        const DripstoneDefinition *mPointedDripstone = nullptr;
        const DripstoneDefinition *mLargeDripstone = nullptr;
        const LegacyFlowerDefinition *mLegacyFlower = nullptr;
        const VegetationPatchDefinition *mVegetationPatch = nullptr;
        const GrowingPlantDefinition *mGrowingPlant = nullptr;
        const SequenceDefinition *mSequence = nullptr;
        // a feature ported on its own, placed at the position with the rule's random
        bool (*mFunction)(BlockManager &, int32_t, int32_t, int32_t, std::mt19937 &) = nullptr;

        bool isSet() const {
            return mSeagrass != nullptr || mScatter != nullptr || mSingleBlock != nullptr || mWeighted != nullptr
                   || mAggregate != nullptr || mTree != nullptr || mLeafLitter || mMushroom != nullptr || mBeehiveSearch
                   || mHugeMushroom || mThreshold != nullptr || mSnap != nullptr || mBlob != nullptr
                   || mMultiface != nullptr || mDripstoneCluster != nullptr || mPointedDripstone != nullptr
                   || mLargeDripstone != nullptr || mLegacyFlower != nullptr || mVegetationPatch != nullptr
                   || mGrowingPlant != nullptr || mSequence != nullptr || mFunction != nullptr;
        }
    };

    struct Feature;

    static Feature _find(const BiomeFeatureEntry &entry);

    static void _apply(BlockManager &blocks, const LevelChunk &chunk, const OverworldClimate *climate,
                       uint32_t levelSeed, const std::vector<int32_t> &biomes, std::mt19937 *decoration);

    static void _drawUnported(BlockManager &blocks, const LevelChunk &chunk, const BiomeFeatureEntry &entry,
                              uint32_t decorationSeed);

    static void _placeRule(BlockManager &blocks, const LevelChunk &chunk, const BiomeFeatureEntry &entry,
                           const Feature &feature, uint32_t decorationSeed, int32_t biomeFilter);

    static bool _placeDisk(BlockManager &blocks, const DiskDefinition &disk, int32_t x, int32_t y, int32_t z,
                           std::mt19937 &random);

    static bool _placeGeode(BlockManager &blocks, const GeodeDefinition &geode, int32_t x, int32_t y, int32_t z,
                            std::mt19937 &random);

    static void _placeLegacyTrees(BlockManager &blocks, const LegacyTreeDefinition &trees, int32_t x, int32_t y,
                                  int32_t z, std::mt19937 &random);

    static void _placeSprings(BlockManager &blocks, int32_t x, int32_t z, std::mt19937 &random);

    static void _placeSpring(BlockManager &blocks, int32_t x, int32_t y, int32_t z, const BlockState &liquid);

    static void _placeLegacyIce(BlockManager &blocks, int32_t x, int32_t z, std::mt19937 &random);

    static bool _placeFossil(BlockManager &blocks, const FossilDefinition &fossil, int32_t x, int32_t y, int32_t z,
                             std::mt19937 &random, uint32_t integritySeed);

    static void _placeIceberg(BlockManager &blocks, int32_t x, int32_t z, std::mt19937 &random);

    static bool _placeBlueIce(BlockManager &blocks, int32_t x, int32_t y, int32_t z, std::mt19937 &random);

    static void _placeForestFoliage(BlockManager &blocks, int32_t x, int32_t z, std::mt19937 &random);

    static void _placeForestRocks(BlockManager &blocks, int32_t x, int32_t z, std::mt19937 &random);

    static void _placeForestRock(BlockManager &blocks, int32_t x, int32_t y, int32_t z, std::mt19937 &random);

    static void _placeLegacyDoublePlant(BlockManager &blocks, Block (*plant)(), int32_t x, int32_t y, int32_t z,
                                        std::mt19937 &random);

    static bool _placeAggregate(BlockManager &blocks, const AggregateDefinition &aggregate, int32_t x, int32_t y,
                                int32_t z, std::mt19937 &random);

    static bool _placeTree(BlockManager &blocks, const TreeDefinition &tree, int32_t x, int32_t y, int32_t z,
                           std::mt19937 &random, int32_t *placedAt = nullptr);

    static bool _placeSequence(BlockManager &blocks, const SequenceDefinition &sequence, int32_t x, int32_t y,
                               int32_t z, std::mt19937 &random);

    static bool _placeLeafLitter(BlockManager &blocks, int32_t x, int32_t y, int32_t z, std::mt19937 &random);

    static bool _placeMushroom(BlockManager &blocks, Block (*mushroom)(), int32_t x, int32_t y, int32_t z,
                               std::mt19937 &random);

    static bool _placeBeehiveSearch(BlockManager &blocks, int32_t x, int32_t y, int32_t z, std::mt19937 &random);

    static bool _placeHugeMushroom(BlockManager &blocks, Block (*cap)(), int32_t x, int32_t y, int32_t z,
                                   std::mt19937 &random);

    static bool _place(BlockManager &blocks, const Placed &placed, int32_t x, int32_t y, int32_t z,
                       std::mt19937 &random);

    static bool _placeScatter(BlockManager &blocks, const ScatterDefinition &scatter, int32_t x, int32_t y, int32_t z,
                              std::mt19937 &random);

    static bool _placeSeagrass(BlockManager &blocks, const SeagrassDefinition &seagrass, int32_t x, int32_t y,
                               int32_t z, std::mt19937 &random);

    static bool _placeSingleBlock(BlockManager &blocks, const SingleBlockDefinition &single, int32_t x, int32_t y,
                                  int32_t z, std::mt19937 &random);

    static bool _placeAttached(BlockManager &blocks, const SingleBlockDefinition &single, int32_t x, int32_t y,
                               int32_t z);

    static bool _placeWeighted(BlockManager &blocks, const WeightedDefinition &weighted, int32_t x, int32_t y,
                               int32_t z, std::mt19937 &random);

    static bool _placeThreshold(BlockManager &blocks, const ThresholdDefinition &threshold, int32_t x, int32_t y,
                                int32_t z, std::mt19937 &random);

    static bool _placeSnap(BlockManager &blocks, const SnapDefinition &snap, int32_t x, int32_t y, int32_t z,
                           std::mt19937 &random);

    static bool _snapAlong(BlockManager &blocks, const SnapOptions &snap, int32_t x, int32_t y, int32_t z,
                           int32_t face, int32_t snapped[3]);

    static bool _placeBlob(BlockManager &blocks, const BlobDefinition &blob, int32_t x, int32_t y, int32_t z,
                           std::mt19937 &random);

    static bool _placeMultiface(BlockManager &blocks, const MultifaceDefinition &multiface, int32_t x, int32_t y,
                                int32_t z, std::mt19937 &random);

    static bool _growMultiface(BlockManager &blocks, const MultifaceDefinition &multiface, int32_t x, int32_t y,
                               int32_t z, const std::vector<int32_t> &faces, std::mt19937 &random);

    static bool _placeDripstoneCluster(BlockManager &blocks, const DripstoneDefinition &cluster, int32_t x, int32_t y,
                                       int32_t z, std::mt19937 &random);

    static bool _placePointedDripstone(BlockManager &blocks, const DripstoneDefinition &pointed, int32_t x, int32_t y,
                                       int32_t z, std::mt19937 &random);

    static bool _placeLargeDripstone(BlockManager &blocks, const DripstoneDefinition &large, int32_t x, int32_t y,
                                     int32_t z, std::mt19937 &random);

    static bool _placeLegacyFlower(BlockManager &blocks, const LegacyFlowerDefinition &flower, int32_t x, int32_t y,
                                   int32_t z, std::mt19937 &random);

    static bool _placeKelp(BlockManager &blocks, int32_t x, int32_t y, int32_t z, std::mt19937 &random);

    static bool _placeVegetationPatch(BlockManager &blocks, const VegetationPatchDefinition &patch, int32_t x,
                                      int32_t y, int32_t z, std::mt19937 &random, int32_t &placements, int32_t depth);

    static bool _placeGrowingPlant(BlockManager &blocks, const GrowingPlantDefinition &plant, int32_t x, int32_t y,
                                   int32_t z, std::mt19937 &random);

    static bool _placeDripleaf(BlockManager &blocks, int32_t x, int32_t y, int32_t z, std::mt19937 &random);

    static bool _placeAzaleaRoots(BlockManager &blocks, int32_t x, int32_t y, int32_t z, std::mt19937 &random);

    static bool _placeSulfurPool(BlockManager &blocks, int32_t x, int32_t y, int32_t z, std::mt19937 &random);

    static bool _placePotentSulfurSearch(BlockManager &blocks, int32_t x, int32_t y, int32_t z, std::mt19937 &random);
};
