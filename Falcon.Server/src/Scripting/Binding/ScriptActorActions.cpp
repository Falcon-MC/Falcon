#include "Scripting/Binding/ScriptActorActions.h"

#include "Core/Math/VectorMath.h"
#include "Network/ServerNetworkHandler.h"
#include "Server/Localization.h"
#include "Server/Commands/CommandMap.h"
#include "Server/Commands/CommandSyntax.h"
#include "Server/Commands/ScriptCommandOrigin.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/ServerActor.h"
#include "World/Level/Block/BlockData.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Level.h"

#include <algorithm>
#include <cmath>

namespace {
    // commands.generic.syntax in english, as the game words it for scripts
    std::string syntaxProblem(const CommandSyntaxError &error) {
        return "Syntax error: Unexpected \"" + error.mToken + "\": at \"" + error.mBefore + ">>" + error.mToken + "<<"
               + error.mAfter + "\"";
    }

    // the game refuses these words while it reads the line; a command here finds them out once it runs
    bool refusesToken(const std::string &key) {
        for (const char *refused: {"commands.generic.parameter.invalid", "commands.generic.num.invalid",
                                   "commands.generic.boolean.invalid", "commands.setblock.notFound",
                                   "commands.give.item.notFound", "commands.effect.notFound",
                                   "commands.enchant.notFound"}) {
            if (key == refused)
                return true;
        }
        return false;
    }

    std::string tokenProblem(const std::string &line, std::string token) {
        size_t start = line.rfind(token);
        if (start == std::string::npos && token.starts_with("minecraft:")) {
            token.erase(0, 10);
            start = line.rfind(token);
        }
        return start == std::string::npos ? std::string()
                                          : syntaxProblem(CommandSyntax::around(line, start, start + token.size()));
    }

    const Block *blockAt(Level &level, const Vector3f &position) {
        const BlockState *state = level.peekBlockPtr((int32_t) std::floor(position.x), (int32_t) std::floor(position.y),
                                                     (int32_t) std::floor(position.z));
        return state == nullptr ? nullptr : VanillaBlocks::fromIdentifier(state->mName);
    }
}

bool ScriptActorActions::state(ServerNetworkHandler &host, Actor &actor, State state) {
    ServerPlayer *player = dynamic_cast<ServerPlayer *>(&actor);
    switch (state) {
        case State::Sneaking:
            return actor.getFlags().get(ActorFlag::Sneaking);
        case State::Sprinting:
            return actor.getFlags().get(ActorFlag::Sprinting);
        case State::Climbing: {
            const Block *block = blockAt(host.getLevelFor(actor), actor.getPosition());
            return block != nullptr && block->isClimbable();
        }
        case State::Falling:
            return !actor.isOnGround() && actor.getFallDistance() > 0.0f;
        case State::InWater:
            return LiquidBlocksFetch::at(host.getLevelFor(actor), actor.getPosition()).water;
        case State::OnGround:
            return actor.isOnGround();
        case State::Sleeping:
            return player != nullptr ? player->isSleeping() : actor.getFlags().get(ActorFlag::Sleeping);
        case State::Swimming:
            return actor.getFlags().get(ActorFlag::Swimming);
        case State::Gliding:
            return actor.getFlags().get(ActorFlag::Gliding);
        case State::Jumping:
            return player != nullptr && player->getInputState().mJumping;
        case State::Emoting:
            return player != nullptr && actor.getFlags().get(ActorFlag::Emoting);
    }
    return false;
}

// 1.62001 above the feet, lowered when sneaking (0.35), lying (0.4) or asleep (0.2)
float ScriptActorActions::eyeHeight(const ServerPlayer &player) {
    const ActorFlags &flags = player.getFlags();
    if (flags.get(ActorFlag::Swimming) || flags.get(ActorFlag::Gliding) || flags.get(ActorFlag::Crawling))
        return 0.4f;
    if (flags.get(ActorFlag::Sneaking))
        return 1.62001f - 0.35f;
    if (flags.get(ActorFlag::Sleeping))
        return 0.2f;
    return 1.62001f;
}

void ScriptActorActions::turn(Actor &actor, float pitch, float yaw) {
    // the game turns the body only: the head keeps its yaw. A player's head is its view
    const bool player = dynamic_cast<const ServerPlayer *>(&actor) != nullptr;
    actor.setRotation(Vector3f(pitch, yaw, player ? yaw : actor.getRotation().z));
}

void ScriptActorActions::setRotation(ServerNetworkHandler &host, Actor &actor, float pitch, float yaw) {
    turn(actor, VectorMath::wrapDegrees(pitch), VectorMath::wrapDegrees(yaw));
    if (ServerPlayer *player = dynamic_cast<ServerPlayer *>(&actor))
        player->teleport(host, player->getPosition());
    else if (ServerActor *server = dynamic_cast<ServerActor *>(&actor))
        host.broadcastActorMove(*server);
}

void ScriptActorActions::lookAt(ServerNetworkHandler &host, Actor &actor, const Vector3f &target) {
    Vector3f from = actor.getPosition();
    if (const ServerPlayer *player = dynamic_cast<const ServerPlayer *>(&actor))
        from.y += eyeHeight(*player);
    const float dx = target.x - from.x, dy = target.y - from.y, dz = target.z - from.z;
    const float epsilon = 0.00000011920929f;
    const float yaw = std::fabs(dx) > epsilon || std::fabs(dz) > epsilon ? std::atan2(dx, dz) * -57.295776f : 0.0f;
    const float pitch = dx * dx + dy * dy + dz * dz > epsilon
                                ? std::atan2(dy, std::sqrt(dz * dz + dx * dx)) * -57.295776f
                                : 0.0f;
    setRotation(host, actor, pitch, yaw);
}

ScriptActorActions::DestinationState ScriptActorActions::destinationState(Level &level, const Vector3f &position,
                                                                          const ActorSize &size) {
    const float half = size.mWidth / 2.0f;
    DestinationState result = DestinationState::Clear;
    for (int32_t x = (int32_t) std::floor(position.x - half); x <= (int32_t) std::floor(position.x + half); ++x) {
        for (int32_t y = (int32_t) std::floor(position.y); y <= (int32_t) std::floor(position.y + size.mHeight); ++y) {
            for (int32_t z = (int32_t) std::floor(position.z - half); z <= (int32_t) std::floor(position.z + half);
                 ++z) {
                if (level.peekChunkPtr(x >> 4, z >> 4) == nullptr)
                    return DestinationState::Unloaded;
                // above and below the world there is only air
                const BlockState *state = level.peekBlockPtr(x, y, z);
                if (state == nullptr)
                    continue;
                const BlockData *data = BlockDataTable::find(state->mName.c_str());
                if (data != nullptr && data->mSolid)
                    result = DestinationState::Blocked;
            }
        }
    }
    return result;
}

void ScriptActorActions::setMotion(ServerNetworkHandler &host, Actor &actor, const Vector3f &motion) {
    actor.setMotion(motion);
    host.sendActorMotion(actor);
}

void ScriptActorActions::syncProperties(ServerNetworkHandler &host, Actor &actor) {
    if (ServerPlayer *player = dynamic_cast<ServerPlayer *>(&actor))
        host.syncPlayerProperties(*player);
    else if (ServerActor *server = dynamic_cast<ServerActor *>(&actor))
        host.syncActorProperties(*server);
}

ScriptActorActions::CommandRun ScriptActorActions::runCommand(ServerNetworkHandler &host, Level &level, Actor *entity,
                                                             const std::string &commandLine) {
    ScriptCommandOrigin sender(level, entity);
    std::string line = commandLine;
    if (!line.empty() && line[0] == '/')
        line.erase(0, 1);

    CommandRun run;
    const bool success = host.getCommands().dispatch(sender, line);
    // syntax, permission and unknown command errors throw; a command that ran on nothing counts zero
    const std::string &key = sender.getLastKey();
    if (!success) {
        const std::string blank = line.substr(0, line.find_first_not_of(' '));
        const size_t start = blank.size();
        std::string problem;
        if (key == "commands.generic.unknown" || (start == line.size() && !commandLine.starts_with('/')))
            problem = syntaxProblem(CommandSyntax::around(line, start, line.find(' ', start)));
        else if (line.empty())
            problem = Localization::getInstance().translate(sender.getLocale(), "commands.generic.unknown", {""});
        else if (key == "commands.generic.syntax" && sender.getLastParameters().size() == 3)
            problem = syntaxProblem({sender.getLastParameters()[0], sender.getLastParameters()[1],
                                     sender.getLastParameters()[2]});
        else if (key == "commands.generic.usage")
            problem = sender.getLastMessage();
        else if (refusesToken(key) && !sender.getLastParameters().empty())
            problem = tokenProblem(line, sender.getLastParameters()[0]);
        // a pack's command out of the script's reach
        if (key == "commands.generic.error.permissions" && line.find(':') != std::string::npos) {
            run.mError = true;
            run.mMessage = sender.getLastMessage();
            return run;
        }
        if (!problem.empty()) {
            run.mError = true;
            run.mMessage = "Error occurred with parsing command params: " + problem + "\n";
            return run;
        }
    }
    // commands report no count: each output names one target, a silent success counts one
    run.mSuccessCount = success ? std::max(1, sender.getOutputCount()) : 0;
    return run;
}

std::vector<Actor *> ScriptActorActions::select(ServerNetworkHandler &host, const Level *level, Scope scope,
                                                const Area &area, const std::function<bool(Actor &)> &accept) {
    struct Candidate {
        Actor *mActor;
        double mDistance;
    };
    std::vector<Candidate> kept;
    const Vector3f &center = area.mCenter;
    const auto consider = [&](Actor &candidate) {
        const Vector3f &position = candidate.getPosition();
        const double dx = position.x - center.x, dy = position.y - center.y, dz = position.z - center.z;
        const double distance = dx * dx + dy * dy + dz * dz;
        bool keep = (area.mMinDistance < 0.0 || distance >= area.mMinDistance * area.mMinDistance)
                    && (area.mMaxDistance < 0.0 || distance <= area.mMaxDistance * area.mMaxDistance);
        // the volume spans from the location, both ends included
        if (keep && area.mHasVolume) {
            const Vector3f &volume = area.mVolume;
            const double low[3] = {std::min(center.x, center.x + volume.x), std::min(center.y, center.y + volume.y),
                                   std::min(center.z, center.z + volume.z)};
            const double high[3] = {std::max(center.x, center.x + volume.x), std::max(center.y, center.y + volume.y),
                                    std::max(center.z, center.z + volume.z)};
            keep = position.x >= low[0] && position.x <= high[0] + 1.0 && position.y >= low[1]
                   && position.y <= high[1] + 1.0 && position.z >= low[2] && position.z <= high[2] + 1.0;
        }
        if (keep && accept(candidate))
            kept.push_back(Candidate{&candidate, distance});
    };

    if (scope != Scope::PlayersOnly) {
        for (auto &entry: host.getActorMap()) {
            ServerActor &actor = *entry.second;
            if (actor.isAlive() && !actor.isRemoved() && (level == nullptr || actor.isIn(*level)))
                consider(actor);
        }
    }
    if (scope == Scope::EntitiesAndItems) {
        for (const auto &item: host.getItemEntities()) {
            if (!item->isRemoved() && (level == nullptr || item->isIn(*level)))
                consider(*item);
        }
    }
    for (auto &entry: host.getPlayers()) {
        ServerPlayer &player = entry.second;
        if (player.isSpawned() && (level == nullptr || player.isIn(*level)))
            consider(player);
    }

    size_t limit = kept.size();
    if (area.mClosest >= 1 || area.mFarthest >= 1) {
        const bool nearFirst = area.mClosest >= 1;
        std::stable_sort(kept.begin(), kept.end(), [nearFirst](const Candidate &left, const Candidate &right) {
            return nearFirst ? left.mDistance < right.mDistance : left.mDistance > right.mDistance;
        });
        limit = std::min(limit, nearFirst ? area.mClosest : area.mFarthest);
    }

    std::vector<Actor *> selected;
    selected.reserve(limit);
    for (size_t i = 0; i < limit; ++i)
        selected.push_back(kept[i].mActor);
    return selected;
}
