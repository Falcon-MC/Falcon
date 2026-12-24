#pragma once

#include <cstdint>

// present while a golem holds a flower out: whoever takes the flower removes it
struct OfferFlowerTickComponent {
    int32_t mTicks = 0;
};
