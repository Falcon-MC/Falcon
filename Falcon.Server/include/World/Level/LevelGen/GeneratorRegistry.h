#pragma once

#include "World/Level/Dimension/Dimension.h"
#include "World/Level/LevelGen/DimensionFactory.h"

#include <functional>
#include <memory>
#include <string>

class ChunkGenerator;

// world generators by name; the built-ins register at startup, a plugin can register the same name to
// replace one (the last registration wins) or add its own for its own worlds
class GeneratorRegistry {
public:
    using Factory = std::function<std::unique_ptr<ChunkGenerator>(DimensionType dimension, int64_t seed,
                                                                  DimensionFactory::GeneratorType type,
                                                                  const std::string &flatWorldLayers)>;

    struct Registration {
        Registration(const std::string &name, Factory factory);
    };

    // null when no active registration holds the name
    static std::unique_ptr<ChunkGenerator> create(const std::string &name, DimensionType dimension, int64_t seed,
                                                  DimensionFactory::GeneratorType type,
                                                  const std::string &flatWorldLayers);

    // for worlds that name it, active at once; false when the name is taken: it never replaces another
    static bool add(const std::string &name, Factory factory, const void *owner);

    static bool contains(const std::string &name);

    // whether an overworld can name it: the generators of the other dimensions cannot
    static bool isOverworldGenerator(const std::string &name);

    // what add() gave the owner is gone for good
    static void forget(const void *owner);

    // built-ins are active again when the owner never registered
    static void activate(const void *owner);

    static void remove(const void *owner);
};
