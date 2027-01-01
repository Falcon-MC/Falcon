#pragma once

#include "World/Level/Block/Block.h"

#include <string>

// lights up when it is used, hit or walked on, and goes dark again on a random tick
class RedstoneOreBlock final : public Block {
public:
    explicit RedstoneOreBlock(const Block &block);

    static bool matches(const std::string &identifier);

    bool onTouch(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                 const BlockState &state) const override;

    bool onPunch(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                 const BlockState &state) const override;

    void onStepOn(ServerNetworkHandler &owner, Actor &actor, const Vector3i &position,
                  const BlockState &state) const override;

    bool hasRandomTick() const override {
        return mLit;
    }

    void onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                      const BlockState &state) const override;

private:
    void _light(Level &level, const Vector3i &position) const;

    bool mLit;
    bool mDeepslate;
};
