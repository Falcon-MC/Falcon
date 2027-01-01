#pragma once

#include "Server/Commands/Command.h"

#include "Core/Math/Vector3f.h"

#include <string>
#include <vector>

class Actor;
class Level;
class ServerNetworkHandler;

class SummonCommand : public Command {
public:
    explicit SummonCommand(ServerNetworkHandler &handler);

    bool execute(CommandOrigin &sender, const std::vector<std::string> &arguments) override;

    std::vector<CommandOverloadData> getOverloads() const override;

private:
    struct Request {
        std::string mIdentifier;
        Vector3f mPosition;
        // pitch, yaw
        Vector3f mRotation;
        std::string mSpawnEvent;
        std::string mNameTag;

        void turnTowards(const Vector3f &target);
    };

    const Actor *_lookedAt(CommandOrigin &sender, const std::string &selector) const;

    bool _summon(CommandOrigin &sender, Level &level, Request request);

    ServerNetworkHandler &mHandler;
};
