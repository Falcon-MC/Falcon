#include "World/Actor/ActorClassRegistry.h"

#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/ServerActor.h"
#include "Falcon/Plugin/PluginRegistrationScope.h"
#include "Scripting/Content/CustomContentRegistry.h"

#include <algorithm>
#include <unordered_map>
#include <vector>

namespace {
    class PackMobActor final : public MobActor {
    public:
        using MobActor::MobActor;

        ActorCategory getCategory() const override {
            return ActorCategory::Other;
        }

        ActorSize getSize() const override {
            return definitionSize({DEFAULT_WIDTH, DEFAULT_HEIGHT});
        }

        float getDefaultMaxHealth() const override {
            return 20.0f;
        }

        bool followsDefinitionHealth() const override {
            return true;
        }
    };

    struct Entry {
        ActorClassRegistry::Factory mFactory;
        const void *mOwner;
        bool mActive;
    };

    std::unordered_map<std::string, std::vector<Entry>> &entries() {
        static std::unordered_map<std::string, std::vector<Entry>> registered;
        return registered;
    }

    std::unordered_map<std::string, std::unique_ptr<ServerActor>> &prototypes() {
        static std::unordered_map<std::string, std::unique_ptr<ServerActor>> cached;
        return cached;
    }

    std::vector<std::unique_ptr<ServerActor>> &retiredPrototypes() {
        static auto *retired = new std::vector<std::unique_ptr<ServerActor>>();
        return *retired;
    }

    ActorClassRegistry::Factory findFactory(const std::string &identifier) {
        const auto it = entries().find(identifier);
        if (it == entries().end())
            return nullptr;

        for (auto entry = it->second.rbegin(); entry != it->second.rend(); ++entry) {
            if (entry->mActive)
                return entry->mFactory;
        }

        return nullptr;
    }
}

ActorClassRegistry::Registration::Registration(const char *identifier, Factory factory) {
    entries()[identifier].push_back(
            Entry{factory, PluginRegistrationScope::getOwner(), PluginRegistrationScope::isActive()});
}

const ServerActor *ActorClassRegistry::getPrototype(const std::string &identifier) {
    std::unordered_map<std::string, std::unique_ptr<ServerActor>> &cached = prototypes();

    const auto known = cached.find(identifier);
    if (known != cached.end())
        return known->second.get();

    const Factory factory = findFactory(identifier);
    if (factory == nullptr)
        return nullptr;

    std::unique_ptr<ServerActor> prototype = factory(0, identifier);
    const ServerActor *result = prototype.get();
    cached[identifier] = std::move(prototype);

    return result;
}

const MobActor *ActorClassRegistry::getMobPrototype(const std::string &identifier) {
    return dynamic_cast<const MobActor *>(getPrototype(identifier));
}

ActorSize ActorClassRegistry::getSize(const std::string &identifier) {
    const ServerActor *prototype = getPrototype(identifier);
    if (prototype == nullptr)
        return ActorSize{ServerActor::DEFAULT_WIDTH, ServerActor::DEFAULT_HEIGHT};

    return prototype->getSize();
}

std::unique_ptr<ServerActor> ActorClassRegistry::create(uint64_t runtimeId, const std::string &identifier) {
    const Factory factory = findFactory(identifier);
    if (factory != nullptr)
        return factory(runtimeId, identifier);

    const auto *definition = CustomContentRegistry::getInstance().getActorDefinition(identifier);
    if (definition != nullptr && !definition->mIsProjectile)
        return std::make_unique<PackMobActor>(runtimeId, identifier);

    return std::make_unique<ServerActor>(runtimeId, identifier);
}

void ActorClassRegistry::activate(const void *owner) {
    for (auto &identifier: entries()) {
        for (Entry &entry: identifier.second) {
            if (entry.mOwner == owner)
                entry.mActive = true;
        }
    }
}

void ActorClassRegistry::remove(const void *owner) {
    if (owner == nullptr)
        return;

    for (auto &identifier: entries()) {
        std::vector<Entry> &registered = identifier.second;
        registered.erase(std::remove_if(registered.begin(), registered.end(),
                                        [owner](const Entry &entry) { return entry.mOwner == owner; }),
                         registered.end());
    }
}

void ActorClassRegistry::resetPrototypes() {
    std::unordered_map<std::string, std::unique_ptr<ServerActor>> &cached = prototypes();
    for (auto &entry: cached)
        retiredPrototypes().push_back(std::move(entry.second));

    cached.clear();
}
