#pragma once

#include <vector>

namespace json {
    struct Value;
}

// present while minecraft:inside_block_notifier is active; its blocks and events stay in the entity definition
struct InsideBlockNotifierComponent {
    const json::Value *mSource = nullptr;
    // per entry of block_list, whether the mob touched such a block on the previous tick
    std::vector<bool> mInside;
};
