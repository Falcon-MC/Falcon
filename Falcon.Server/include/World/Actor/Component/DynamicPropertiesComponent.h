#pragma once

#include "World/Actor/DynamicPropertyValue.h"

#include <string>
#include <unordered_map>

// what scripts store on the actor
struct DynamicPropertiesComponent {
    static constexpr bool in_place_delete = true;

    std::unordered_map<std::string, DynamicPropertyValue> mValues;
};
