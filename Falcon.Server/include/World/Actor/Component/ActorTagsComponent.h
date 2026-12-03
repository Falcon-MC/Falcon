#pragma once

#include <memory>
#include <string>
#include <vector>

struct ActorTagsComponent {
    std::shared_ptr<std::vector<std::string>> mTags;
};
