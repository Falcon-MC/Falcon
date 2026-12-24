#pragma once

// a player flew into a wall on its last move: hurt on the same tick
struct GlidingCollisionDamageComponent {
    float mDamage = 0.0f;
};
