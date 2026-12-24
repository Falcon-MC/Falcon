#pragma once

#include "World/Level/Dimension/Dimension.h"
#include "World/Level/LevelGen/DimensionFactory.h"

#include <memory>
#include <string>

class ChunkGenerator;

// world generators by name; the built-ins register at startup, a plugin can register the same name to
// replace one (the last registration wins) or add its own for its own worlds
class GeneratorRegistry {
public:
    using Factory = std::unique_ptr<ChunkGenerator> (*)(DimensionType dimension, int64_t seed,
                                                        DimensionFactory::GeneratorType type,
                                                        const std::string &flatWorldLayers);

    struct Registration {
        Registration(const std::string &name, Factory factory);
    };

    // null when no active registration holds the name
    static std::unique_ptr<ChunkGenerator> create(const std::string &name, DimensionType dimension, int64_t seed,
                                                  DimensionFactory::GeneratorType type,
                                                  const std::string &flatWorldLayers);

    // built-ins are active again when the owner never registered
    static void activate(const void *owner);

    static void remove(const void *owner);
};
