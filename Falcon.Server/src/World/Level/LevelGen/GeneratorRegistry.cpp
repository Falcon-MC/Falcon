#include "World/Level/LevelGen/GeneratorRegistry.h"

#include "Falcon/Plugin/PluginRegistrationScope.h"

#include <vector>

namespace {
    struct Entry {
        std::string mName;
        GeneratorRegistry::Factory mFactory;
        const void *mOwner;
        bool mActive;
    };

    std::vector<Entry> &entries() {
        static std::vector<Entry> registered;
        return registered;
    }

    // the last active registration wins: a plugin replaces a built-in by registering the same name
    const Entry *findEntry(const std::string &name) {
        const Entry *found = nullptr;
        for (const Entry &entry: entries()) {
            if (entry.mActive && entry.mName == name)
                found = &entry;
        }

        return found;
    }
}

GeneratorRegistry::Registration::Registration(const std::string &name, Factory factory) {
    entries().push_back({name, factory, PluginRegistrationScope::getOwner(), PluginRegistrationScope::isActive()});
}

std::unique_ptr<ChunkGenerator> GeneratorRegistry::create(const std::string &name, DimensionType dimension,
                                                          int64_t seed, DimensionFactory::GeneratorType type,
                                                          const std::string &flatWorldLayers) {
    const Entry *entry = findEntry(name);
    if (entry == nullptr)
        return nullptr;

    return entry->mFactory(dimension, seed, type, flatWorldLayers);
}

void GeneratorRegistry::activate(const void *owner) {
    for (Entry &entry: entries()) {
        if (entry.mOwner == owner)
            entry.mActive = true;
    }
}

void GeneratorRegistry::remove(const void *owner) {
    for (Entry &entry: entries()) {
        if (entry.mOwner == owner)
            entry.mActive = false;
    }
}
