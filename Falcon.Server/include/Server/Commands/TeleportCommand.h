#pragma once

#include "Server/Commands/Command.h"
#include "Core/Math/Vector3f.h"

#include <optional>

class Actor;
class Level;
class ServerNetworkHandler;

class TeleportCommand : public Command {
public:
    explicit TeleportCommand(ServerNetworkHandler &handler);

    bool execute(CommandOrigin &sender, const std::vector<std::string> &arguments) override;

    std::vector<CommandOverloadData> getOverloads() const override;

private:
    struct Request {
        Vector3f mPosition;
        // null: the level each victim is in
        Level *mLevel = nullptr;
        // the entity teleported to, null for coordinates
        Actor *mTarget = nullptr;
        std::optional<Vector3f> mLookAt;
        // as typed, ~ counts from the rotation of each victim
        std::string mYaw;
        std::string mPitch;
        bool mCheckForBlocks = false;
    };

    // players, then the other entities, then the items the selector names; answers the sender when there is none
    std::vector<Actor *> _select(CommandOrigin &sender, const std::string &selector);

    // nothing, and the sender is told, unless the selector names exactly one entity
    Actor *_selectOne(CommandOrigin &sender, const std::string &selector);

    bool _teleport(CommandOrigin &sender, const std::vector<Actor *> &victims, const Request &request);

    bool _move(Actor &victim, Level &level, const Vector3f &position, const std::optional<Vector3f> &rotation);

    ServerNetworkHandler &mHandler;
};
