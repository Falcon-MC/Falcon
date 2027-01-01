#include "World/Level/Block/SulfurSpikeBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"

FALCON_REGISTER_BLOCK(SulfurSpikeBlock, 324);

bool SulfurSpikeBlock::matches(const std::string &identifier) {
    return identifier == "minecraft:sulfur_spike";
}
