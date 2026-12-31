#pragma once

#include "Core/NBT/Tag.h"

#include <string>

class ItemDefinition {
public:
    ItemDefinition(std::string identifier, int runtimeId, bool componentBased, Tag componentData);

    const std::string &getIdentifier() const {
        return mIdentifier;
    }

    // air is a registered item of the game, but a stack of it is an empty one
    bool isAir() const {
        return mAir;
    }

    int getRuntimeId() const {
        return mRuntimeId;
    }

    bool isComponentBased() const {
        return mComponentBased;
    }

    const Tag &getComponentData() const {
        return mComponentData;
    }

    // its data value is its own (a glow stick's color): the durability stays in the tag's Damage, never mixed in
    bool keepsDurabilityInTag() const {
        return mDurabilityInTag;
    }

    void setDurabilityInTag(bool inTag) {
        mDurabilityInTag = inTag;
    }

private:
    std::string mIdentifier;
    int mRuntimeId;
    bool mComponentBased;
    Tag mComponentData;
    bool mDurabilityInTag = false;
    bool mAir;
};
