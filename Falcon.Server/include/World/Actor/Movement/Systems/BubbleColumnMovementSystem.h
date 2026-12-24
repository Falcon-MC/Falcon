#pragma once

struct AxisAlignedBB;
class Level;
struct PlayerMovementContext;
struct Vector3f;

class BubbleColumnMovementSystem {
public:
    static void tick(PlayerMovementContext &context);

    // once per bubble column cell the box touches, harder at the column's top
    static void push(Level &level, const AxisAlignedBB &box, Vector3f &velocity);
};
