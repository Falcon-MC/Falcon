#pragma once

#include <string>

class Scoreboard;
class ServerNetworkHandler;
class ServerPlayer;

// the text under the name of a player: the client draws it from the data of the player, not from the scores it was sent
class ScoreTags {
public:
    // "13 Health" for the objective below the names; empty without one, or without a score in it
    static std::string textOf(Scoreboard &board, const ServerPlayer &player);

    // a score below the names changed: the next update compares every player
    void invalidate() {
        mStale = true;
    }

    void update(ServerNetworkHandler &owner);

private:
    bool mStale = false;
};
