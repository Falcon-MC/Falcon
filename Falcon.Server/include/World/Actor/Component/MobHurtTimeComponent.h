#pragma once

struct MobHurtTimeComponent {
    static constexpr bool in_place_delete = true;

    // ticks left of the window after a hit: only a stronger one lands in it, for the difference
    int mHurtTime = 0;
};
