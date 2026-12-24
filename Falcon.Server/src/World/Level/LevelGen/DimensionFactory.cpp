#include "World/Level/LevelGen/DimensionFactory.h"

#include "World/Level/LevelGen/End/TheEndGenerator.h"
#include "World/Level/LevelGen/Flat/FlatWorldGenerator.h"
#include "World/Level/LevelGen/GeneratorRegistry.h"
#include "World/Level/LevelGen/Nether/NetherGenerator.h"
#include "World/Level/LevelGen/Overworld/OverworldGenerator.h"
#include "World/Level/LevelGen/Void/VoidGenerator.h"

namespace {
    // constructor signatures differ (the flat generator takes its layers, the void one the dimension): each
    // built-in adapts the common factory signature
    std::unique_ptr<ChunkGenerator> createOverworld(DimensionType, int64_t seed, DimensionFactory::GeneratorType,
                                                    const std::string &) {
        return std::unique_ptr<ChunkGenerator>(new OverworldGenerator(seed));
    }

    std::unique_ptr<ChunkGenerator> createFlat(DimensionType, int64_t seed, DimensionFactory::GeneratorType,
                                               const std::string &flatWorldLayers) {
        return std::unique_ptr<ChunkGenerator>(new FlatWorldGenerator(seed, flatWorldLayers));
    }

    std::unique_ptr<ChunkGenerator> createNether(DimensionType, int64_t seed, DimensionFactory::GeneratorType,
                                                 const std::string &) {
        return std::unique_ptr<ChunkGenerator>(new NetherGenerator(seed));
    }

    std::unique_ptr<ChunkGenerator> createTheEnd(DimensionType, int64_t seed, DimensionFactory::GeneratorType,
                                                 const std::string &) {
        return std::unique_ptr<ChunkGenerator>(new TheEndGenerator(seed));
    }

    std::unique_ptr<ChunkGenerator> createVoid(DimensionType dimension, int64_t seed, DimensionFactory::GeneratorType,
                                               const std::string &) {
        return std::unique_ptr<ChunkGenerator>(new VoidGenerator(dimension, seed));
    }

    const GeneratorRegistry::Registration gOverworldRegistration("overworld", &createOverworld);
    const GeneratorRegistry::Registration gFlatRegistration("flat", &createFlat);
    const GeneratorRegistry::Registration gNetherRegistration("nether", &createNether);
    const GeneratorRegistry::Registration gTheEndRegistration("the_end", &createTheEnd);
    const GeneratorRegistry::Registration gVoidRegistration("void", &createVoid);
}

std::unique_ptr<ChunkGenerator> DimensionFactory::createGenerator(DimensionType dimension, int64_t seed,
                                                                  GeneratorType type,
                                                                  const std::string &flatWorldLayers) {
    // DimensionRegistry: "the dimension will be created using the void generator"
    if (Dimension::isCustom(dimension))
        return GeneratorRegistry::create("void", dimension, seed, type, flatWorldLayers);

    switch (dimension) {
        case DimensionType::Nether:
            return GeneratorRegistry::create("nether", dimension, seed, type, flatWorldLayers);
        case DimensionType::TheEnd:
            return GeneratorRegistry::create("the_end", dimension, seed, type, flatWorldLayers);
        default:
            if (type == GeneratorType::Flat)
                return GeneratorRegistry::create("flat", dimension, seed, type, flatWorldLayers);
            return GeneratorRegistry::create("overworld", dimension, seed, type, flatWorldLayers);
    }
}
