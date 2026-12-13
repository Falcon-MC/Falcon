#pragma once

struct MobHurtTimeComponent {
    static constexpr bool in_place_delete = true;

    // ticks left of the window after a hit
    int mHurtTime = 0;
};
