#pragma once

#include "World/Actor/Component/ExhaustionComponent.h"
#include "World/Actor/Definition/DefinitionState.h"

#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

class Actor;
class ActorAttributes;
class ServerNetworkHandler;
class Tag;

// a player's entity definition, vanilla's or a behavior pack's player.json, with the component groups its events added
class PlayerDefinition {
public:
    const json::Value *getJson() const;

    // the component of the last added group that has it, else the base one
    const json::Value *getComponent(const std::string &name) const;

    const EntityDefinitions::Component *findComponent(EntityDefinitions::ComponentId id) const;

    template <class Fields>
    const Fields *getFields(EntityDefinitions::ComponentId id) const {
        const auto *component = findComponent(id);
        return component == nullptr ? nullptr : std::get_if<Fields>(&component->mFields);
    }

    const std::vector<std::string> &getTypeFamilies() const;

    float getUnarmedDamage() const;

    ExhaustionComponent getExhaustionCosts() const;

    // minecraft:insomnia: the days awake before phantoms come; empty when a pack took the component away
    std::optional<float> getDaysUntilInsomnia() const;

    bool hasComponentGroup(const std::string &group) const {
        return mState.hasGroup(group);
    }

    // the group's components; nullptr when nothing changed or the definition has no such group
    const json::Value *addComponentGroup(const std::string &group);

    const json::Value *removeComponentGroup(const std::string &group);

    // a component for this player alone, as MobActor::giveComponent
    bool giveComponent(const std::string &name, const std::string &text);

    // what was given, as a group holds it; nullptr when nothing was
    const json::Value *takeComponentBack(const std::string &name);

    const std::vector<const EntityDefinitions::OwnComponent *> &getOwnComponents() const {
        return mState.mOwnComponents;
    }

    // every attribute the active components set
    void applyAttributes(ActorAttributes &attributes) const;

    // those of the groups added since the last call; the game does not take back what a removed group set
    void applyAddedAttributes(ActorAttributes &attributes);

    // whether a group was added or removed since the last call
    bool takeGroupsChanged() {
        return std::exchange(mGroupsChanged, false);
    }

    // minecraft:scale
    float getScale() const;

    void tickSpellEffects(ServerNetworkHandler &owner, Actor &player);

    void saveNbt(Tag &data) const;

    void loadNbt(const Tag &data);

private:
    const DefinitionState &_activeState() const;

    mutable DefinitionState mState;
    std::vector<const json::Value *> mAddedGroups;
    bool mGroupsChanged = false;
};
