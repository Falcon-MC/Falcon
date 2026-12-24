#pragma once

#include "World/Actor/Definition/EntityDefinitions.h"

#include <cstdint>
#include <string>
#include <vector>

class Tag;

// an actor's entity definition with the component groups its events added: a component is the one of the last added
// group that has it, else the base one
struct DefinitionState {
    const json::Value *mDefinition = nullptr;
    bool mDefinitionResolved = false;
    bool mComponentsDirty = true;
    std::vector<std::string> mComponentGroups;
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

    // visit is called with every component of the definition's active parts, one a group hides before the group's
    template <typename Visitor>
    void rebuild(const std::string &identifier, Visitor visit) {
        mComponentsDirty = false;
        mActiveComponents.clear();
        const auto *definition = EntityDefinitions::findCompiled(resolve(identifier));
        if (definition == nullptr)
            return;

        mActiveComponents.resize(definition->mComponentSlots, nullptr);
        const auto apply = [&](const EntityDefinitions::ComponentGroup &group) {
            for (const auto &component: group) {
                mActiveComponents[component.mId] = &component;
                visit(component);
            }
        };
        apply(definition->mBase);
        for (const auto &name: mComponentGroups) {
            if (const auto group = definition->mGroups.find(name); group != definition->mGroups.end())
                apply(group->second);
        }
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
};
