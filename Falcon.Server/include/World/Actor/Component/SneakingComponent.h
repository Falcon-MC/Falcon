#pragma once

// how much of its input a player that sneaks or crawls keeps: 0.3, and 0.15 more per level of swift sneak from the
// second tick on
struct SneakingComponent {
    static constexpr bool in_place_delete = true;

    float mInputMultiplier = 0.3f;
};
