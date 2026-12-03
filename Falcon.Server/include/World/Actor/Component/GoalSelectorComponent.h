#pragma once

#include <memory>

class GoalSelector;

struct GoalSelectorComponent {
    // transfer candidates share the same selector until the new membership is committed
    std::shared_ptr<GoalSelector> mSelector;
};
