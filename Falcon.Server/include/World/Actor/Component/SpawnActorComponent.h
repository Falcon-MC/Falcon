#pragma once

#include <memory>

class MobEntitySpawner;

struct SpawnActorComponent {
    // spawn callbacks can transfer the mob before the next timer is drawn
    std::shared_ptr<MobEntitySpawner> mState;
};
