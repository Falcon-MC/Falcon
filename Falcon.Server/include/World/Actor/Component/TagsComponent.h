#pragma once

#include <string>
#include <vector>

// declared only to spell the game's component type: Falcon has no level tag set yet
struct LevelTagSetIDType;

template <typename Type>
struct IDType;

// the game keeps an id into a tag set the level shares; Falcon keeps the actor's tags here, in their order
template <typename TagSetID>
struct TagsComponent {
    static constexpr bool in_place_delete = true;

    std::vector<std::string> mTags;
};
