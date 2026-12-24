#pragma once

#include <cstdint>

// present once the strength of a llama is known from its save; before that the definition gives it
struct StrengthComponent {
    int32_t mValue = 0;
};
