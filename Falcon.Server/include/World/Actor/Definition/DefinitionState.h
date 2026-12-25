#pragma once

#include "World/Actor/Definition/EntityDefinitions.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

class Tag;

// an actor's entity definition with the component groups its events added and the components given to it alone: a
// component is the last given one, else the one of the last added group that has it, else the base one
struct DefinitionState {
    const json::Value *mDefinition = nullptr;
    bool mDefinitionResolved = false;
    bool mComponentsDirty = true;
    std::vector<std::string> mComponentGroups;
    std::vector<const EntityDefinitions::OwnComponent *> mOwnComponents;
    // by component id
    std::vector<const EntityDefinitions::Component *> mActiveComponents;
    // the minecraft:spell_effects already applied
    const json::Value *mSpellEffects = nullptr;

    const json::Value *resolve(const std::string &identifier) {
        if (!mDefinitionResolved) {
            mDefinition = EntityDefinitions::find(identifier);
            mDefinitionResolved = true;
        }
        return mDefinition;
    }

    // visit is called with every component of the active parts, one that another replaces before that one, and with a
    // component without json for one hidden from this actor
    template <typename Visitor>
    void rebuild(const std::string &identifier, Visitor visit) {
        mComponentsDirty = false;
        mActiveComponents.clear();
        const auto *definition = EntityDefinitions::findCompiled(resolve(identifier));
        size_t slots = definition == nullptr ? 0 : definition->mComponentSlots;
        for (const auto *own: mOwnComponents) {
            for (const auto &component: own->mCompiled)
                slots = std::max(slots, (size_t) component.mId + 1);
        }

        mActiveComponents.resize(slots, nullptr);
        const auto apply = [&](const EntityDefinitions::ComponentGroup &group) {
            for (const auto &component: group) {
                mActiveComponents[component.mId] = component.mJson == nullptr ? nullptr : &component;
                visit(component);
            }
        };
        if (definition != nullptr) {
            apply(definition->mBase);
            for (const auto &name: mComponentGroups) {
                if (const auto group = definition->mGroups.find(name); group != definition->mGroups.end())
                    apply(group->second);
            }
        }
        for (const auto *own: mOwnComponents)
            apply(own->mCompiled);
    }

    const EntityDefinitions::Component *find(uint32_t id) const {
        return id < mActiveComponents.size() ? mActiveComponents[id] : nullptr;
    }

    bool hasGroup(const std::string &group) const;

    // false when nothing changed: the group was already there
    bool addGroup(const std::string &group);

    // false when nothing changed: the group was not there
    bool removeGroup(const std::string &group);

    // the components the definition puts in a group, had or not; nullptr without that group
    const json::Value *findGroup(const std::string &group) const;

    // the game's list: the identifier, then the groups in the order they were added
    void saveGroups(Tag &data, const std::string &identifier) const;

    // false when the save has no such list; the groups are then left as they are
    bool loadGroups(const Tag &data, const std::string &identifier);

    // in place of the one of the same name; false when the actor has this very one
    bool give(const EntityDefinitions::OwnComponent &component);

    // what was given under that name, nullptr for nothing
    const EntityDefinitions::OwnComponent *takeBack(const std::string &name);

    const EntityDefinitions::OwnComponent *findOwn(const std::string &name) const;

    // Falcon's own list, only written when something was given
    void saveOwn(Tag &data) const;

    void loadOwn(const Tag &data);
};
