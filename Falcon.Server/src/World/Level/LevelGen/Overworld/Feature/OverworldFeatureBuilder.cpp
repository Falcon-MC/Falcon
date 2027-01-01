#include "World/Level/LevelGen/Overworld/Feature/OverworldFeatureBuilder.h"

#include "World/Level/LevelGen/Biome/BiomeChunkGenDataRegistry.h"
#include "World/Level/LevelGen/Feature/ChunkGenerateContext.h"
#include "World/Level/LevelGen/Feature/GenerateFeatureRegistry.h"
#include "World/Level/LevelGen/Feature/GeneratorRoot.h"
#include "World/Level/LevelGen/Overworld/Feature/EdgeWaterTicks.h"
#include "World/Level/LevelGen/Overworld/Feature/OverworldFreezer.h"
#include "World/Level/LevelGen/Overworld/Feature/OverworldRulePlacer.h"
#include "World/Level/Level.h"
#include "World/Level/Chunk/LevelChunk.h"

#include <algorithm>
#include <memory_resource>
#include <set>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace {
    const int32_t MAX_TRACKED_BIOME_ID = 1024;

    std::set<int32_t> collectBiomesInChunk(const LevelChunk &chunk) {
        std::vector<bool> seen((size_t) MAX_TRACKED_BIOME_ID, false);
        std::set<int32_t> biomes;

        for (int32_t x = 0; x < 16; x++) {
            for (int32_t z = 0; z < 16; z++) {
                const int32_t top = chunk.getHeight(x, z);
                if (top < LevelChunk::MIN_Y)
                    continue;

                for (int32_t y = std::min(top, LevelChunk::MAX_Y); y > LevelChunk::MIN_Y; y--) {
                    const int32_t biomeId = (int32_t) chunk.getBiomeAt(x, y, z);
                    if (biomeId < 0 || biomeId >= MAX_TRACKED_BIOME_ID) {
                        biomes.insert(biomeId);
                        continue;
                    }

                    if (seen[(size_t) biomeId])
                        continue;

                    seen[(size_t) biomeId] = true;
                    biomes.insert(biomeId);
                }
            }
        }

        return biomes;
    }

    // the chunk's biomes as the game lists them: bottom section first, each biome where the section's blocks first
    // show it (x, then z, then y)
    std::vector<int32_t> biomesInSectionOrder(const LevelChunk &chunk) {
        std::vector<int32_t> biomes;
        int32_t last = -1;
        const auto add = [&](int32_t biome) {
            if (biome == last)
                return;

            last = biome;
            if (std::find(biomes.begin(), biomes.end(), biome) == biomes.end())
                biomes.push_back(biome);
        };

        for (int32_t section = 0; section < LevelChunk::SUB_CHUNK_COUNT; section++) {
            const int32_t sectionY = LevelChunk::MIN_Y + section * 16;
            if (chunk.getSubChunk(section).hasOneBiome()) {
                add((int32_t) chunk.getBiomeAt(0, sectionY, 0));
                continue;
            }

            for (int32_t x = 0; x < 16; x++) {
                for (int32_t z = 0; z < 16; z++) {
                    for (int32_t y = sectionY; y < sectionY + 16; y++)
                        add((int32_t) chunk.getBiomeAt(x, y, z));
                }
            }
        }
        return biomes;
    }

    // the passes the game places before underground_pass
    bool beforeUnderground(const BiomeFeatureEntry &feature) {
        return feature.mPass == "pregeneration_pass" || feature.mPass == "first_pass"
               || feature.mPass == "before_underground_pass";
    }
}

void OverworldFeatureBuilder::apply(Level &level, LevelChunk &chunk, const OverworldClimate &climate,
                                    std::vector<GeneratedBlockChange> *overflow) {
    if (!BiomeChunkGenDataRegistry::isLoaded())
        return;

    GenerateFeatureRegistry::initialize();

    const std::set<int32_t> biomes = collectBiomesInChunk(chunk);

    // the biome registry owns these entries throughout decoration
    std::unordered_set<std::string_view> seenIdentifiers;
    std::vector<const BiomeFeatureEntry *> sortedFeatures;

    for (int32_t biomeId: biomes) {
        const std::vector<BiomeFeatureEntry> *features = BiomeChunkGenDataRegistry::getConsolidatedFeatures(biomeId);
        if (features == nullptr)
            continue;

        for (const BiomeFeatureEntry &feature: *features) {
            if (OverworldRulePlacer::handles(feature))
                continue;

            if (!seenIdentifiers.insert(feature.mIdentifier).second)
                continue;

            sortedFeatures.push_back(&feature);
        }
    }

    std::stable_sort(sortedFeatures.begin(), sortedFeatures.end(),
                     [](const BiomeFeatureEntry *left, const BiomeFeatureEntry *right) {
                         return left->mEvalOrder < right->mEvalOrder;
                     });

    GeneratorRoot root(level);
    root.setOverflowSink(chunk.getX(), chunk.getZ(), overflow);

    ChunkGenerateContext context(level, chunk);

    const auto place = [&](bool early) {
        for (const BiomeFeatureEntry *entry: sortedFeatures) {
            const BiomeFeatureEntry &data = *entry;
            if (beforeUnderground(data) != early)
                continue;

            IFeaturePtr feature = GenerateFeatureRegistry::get(data.mIdentifier);
            if (feature == nullptr)
                feature = GenerateFeatureRegistry::get(data.mFeature);

            if (feature == nullptr)
                continue;

            feature->setRoot(&root);
            feature->apply(context);
        }
    };

    place(true);
    // the ores read the chunk itself: the first features must be in it before they run
    root.applySubChunkUpdate();

    // applied at once: the features placed after them see the rules' blocks
    // all writes of this pass are discarded together after the chunk takes them
    std::pmr::monotonic_buffer_resource storage;
    BlockManager::RuleReads reads;
    BlockManager rules(level, storage, reads, chunk.getX(), chunk.getZ());
    rules.setOverflowSink(chunk.getX(), chunk.getZ(), overflow);
    OverworldRulePlacer::apply(rules, chunk, climate, (uint32_t) level.getSeed(), biomesInSectionOrder(chunk));
    rules.applySubChunkUpdate();

    place(false);

    root.applySubChunkUpdate();
    OverworldFreezer::apply(chunk);
    EdgeWaterTicks::apply(chunk);
}
