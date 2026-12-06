#pragma once

#include "Core/NBT/Tag.h"

#include <string>

class ItemDefinition {
public:
    ItemDefinition(std::string identifier, int runtimeId, bool componentBased, Tag componentData);

    const std::string &getIdentifier() const {
        return mIdentifier;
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
};
