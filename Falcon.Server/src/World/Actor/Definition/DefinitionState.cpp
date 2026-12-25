#include "World/Actor/Definition/DefinitionState.h"

#include "Core/NBT/Tag.h"

#include <algorithm>
#include <utility>

namespace {
    const char *const TAG_DEFINITIONS = "definitions";
    const char ADDED_PREFIX = '+';
    const char *const SPELL_EFFECTS_COMPONENT = "minecraft:spell_effects";
    const char *const TAG_OWN_COMPONENTS = "FalconComponents";
    const char *const TAG_NAME = "Name";
    const char *const TAG_DATA = "Data";
}

bool DefinitionState::hasGroup(const std::string &group) const {
    return std::find(mComponentGroups.begin(), mComponentGroups.end(), group) != mComponentGroups.end();
}

bool DefinitionState::addGroup(const std::string &group) {
    if (hasGroup(group))
        return false;

    mComponentGroups.push_back(group);
    mComponentsDirty = true;
    return true;
}

bool DefinitionState::removeGroup(const std::string &group) {
    const auto found = std::find(mComponentGroups.begin(), mComponentGroups.end(), group);
    if (found == mComponentGroups.end())
        return false;

    mComponentGroups.erase(found);
    mComponentsDirty = true;
    // the same event can add the group back: its effects then come again
    if (const json::Value *removed = findGroup(group);
        removed != nullptr && removed->get(SPELL_EFFECTS_COMPONENT) == mSpellEffects)
        mSpellEffects = nullptr;
    return true;
}

const json::Value *DefinitionState::findGroup(const std::string &group) const {
    const json::Value *groups = mDefinition == nullptr ? nullptr : mDefinition->get("component_groups");
    return groups == nullptr ? nullptr : groups->get(group);
}

void DefinitionState::saveGroups(Tag &data, const std::string &identifier) const {
    std::vector<Tag> definitions;
    definitions.reserve(mComponentGroups.size() + 1);
    definitions.push_back(Tag::ofString(ADDED_PREFIX + identifier));
    for (const std::string &group: mComponentGroups)
        definitions.push_back(Tag::ofString(ADDED_PREFIX + group));
    data.put(TAG_DEFINITIONS, Tag::ofList(Tag::Type::String, std::move(definitions)));
}

bool DefinitionState::loadGroups(const Tag &data, const std::string &identifier) {
    const Tag *definitions = data.get(TAG_DEFINITIONS);
    if (definitions == nullptr || definitions->getType() != Tag::Type::List)
        return false;

    mComponentGroups.clear();
    mComponentsDirty = true;
    for (const Tag &entry: definitions->getList()) {
        const std::string definition = entry.asString();
        if (definition.size() < 2 || definition[0] != ADDED_PREFIX)
            continue;

        std::string group = definition.substr(1);
        if (group != identifier)
            mComponentGroups.push_back(std::move(group));
    }
    return true;
}

bool DefinitionState::give(const EntityDefinitions::OwnComponent &component) {
    if (findOwn(component.mName) == &component)
        return false;

    takeBack(component.mName);
    mOwnComponents.push_back(&component);
    mComponentsDirty = true;
    return true;
}

const EntityDefinitions::OwnComponent *DefinitionState::takeBack(const std::string &name) {
    const EntityDefinitions::OwnComponent *component = findOwn(name);
    if (component == nullptr)
        return nullptr;

    std::erase(mOwnComponents, component);
    mComponentsDirty = true;
    // given again, its effects come again
    if (component->mGroup->get(SPELL_EFFECTS_COMPONENT) == mSpellEffects)
        mSpellEffects = nullptr;
    return component;
}

const EntityDefinitions::OwnComponent *DefinitionState::findOwn(const std::string &name) const {
    const auto found = std::find_if(mOwnComponents.begin(), mOwnComponents.end(),
                                    [&name](const auto *component) { return component->mName == name; });
    return found == mOwnComponents.end() ? nullptr : *found;
}

void DefinitionState::saveOwn(Tag &data) const {
    if (mOwnComponents.empty())
        return;

    std::vector<Tag> components;
    components.reserve(mOwnComponents.size());
    for (const auto *own: mOwnComponents) {
        Tag component = Tag::ofCompound();
        component.putString(TAG_NAME, own->mName);
        component.putString(TAG_DATA, own->mText);
        components.push_back(std::move(component));
    }
    data.put(TAG_OWN_COMPONENTS, Tag::ofList(Tag::Type::Compound, std::move(components)));
}

void DefinitionState::loadOwn(const Tag &data) {
    mOwnComponents.clear();
    mComponentsDirty = true;
    const Tag *components = data.get(TAG_OWN_COMPONENTS);
    if (components == nullptr || !components->isList())
        return;

    for (const Tag &entry: components->getList()) {
        if (!entry.isCompound())
            continue;
        const auto *own = EntityDefinitions::internOwn(entry.getString(TAG_NAME, std::string()),
                                                       entry.getString(TAG_DATA, std::string()), true);
        if (own != nullptr)
            give(*own);
    }
}
