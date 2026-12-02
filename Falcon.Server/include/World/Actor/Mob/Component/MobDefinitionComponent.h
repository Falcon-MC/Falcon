#pragma once

#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Mob/Component/MobAmbientSounds.h"

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

struct MobDefinitionState {
    const json::Value *mDefinition = nullptr;
    bool mDefinitionResolved = false;
    bool mComponentsDirty = true;
    std::vector<std::string> mComponentGroups;
    std::unordered_map<std::string, const json::Value *> mComponents;
    std::vector<const EntityDefinitions::Component *> mActiveComponents;
    MobAmbientSounds mAmbientSounds;
};

struct MobDefinitionComponent {
    std::shared_ptr<MobDefinitionState> mState;
};
