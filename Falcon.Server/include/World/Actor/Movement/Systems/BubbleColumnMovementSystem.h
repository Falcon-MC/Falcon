#pragma once

#include "World/Level/Block/BlockView.h"

struct PlayerMovementContext;

class BubbleColumnMovementSystem {
public:
    static void tick(PlayerMovementContext &context);

    // once per bubble column cell the box touches, harder at the column's top
    static void push(const BlockView &blocks, const AxisAlignedBB &box, Vector3f &velocity);
};
