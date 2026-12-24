#pragma once

// how far a player is into its swimming or crawling pose, a tenth a tick, from 0 to 1
struct SwimAmountComponent {
    static constexpr bool in_place_delete = true;

    float mCurrent = 0.0f;
    float mPrevious = 0.0f;
};
