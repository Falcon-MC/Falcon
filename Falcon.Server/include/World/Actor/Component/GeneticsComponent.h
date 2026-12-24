#pragma once

#include <cstdint>
#include <vector>

struct GeneticsComponent {
    struct Gene {
        int32_t mMainAllele = 0;
        int32_t mHiddenAllele = 0;
    };

    // in the order of the genes of minecraft:genetics
    std::vector<Gene> mGenes;
};
