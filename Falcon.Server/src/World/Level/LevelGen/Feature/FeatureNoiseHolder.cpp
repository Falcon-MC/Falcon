#include "World/Level/LevelGen/Feature/FeatureNoiseHolder.h"

#include <memory>
#include <vector>

namespace {
    std::unique_ptr<FeatureNoiseHolder> instance;
}

FeatureNoiseHolder::FeatureNoiseHolder(IRandom &random) {
    const IRandomPtr mossCeilingRandom = random.identical();
    mMossSnapToCeiling = std::make_shared<SimplexF>(*mossCeilingRandom, 2.0f, 2.0f / 4.0f, 1.0f / 30.0f);

    const IRandomPtr kelpRandom = random.identical();
    mKelp = std::make_shared<SimplexNoise>(*kelpRandom, -7, std::vector<float>{1.0f});
}

void FeatureNoiseHolder::initialize(IRandom &random) {
    instance.reset(new FeatureNoiseHolder(random));
}

const FeatureNoiseHolder *FeatureNoiseHolder::get() {
    return instance.get();
}
