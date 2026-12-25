#include "Network/ServerNetworkHandler.h"
#include "Protocol/Types/CameraTypes.h"
#include "Server/Commands/CameraCommand.h"
#include "Server/Commands/CommandOrigin.h"
#include "Server/Commands/ControlSchemeCommand.h"
#include "Server/ServerPaths.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    class RecordingOrigin : public CommandOrigin {
    public:
        std::string mKey;

        std::string getSenderName() const override {
            return "controlscheme-test";
        }

        bool isPlayer() const override {
            return false;
        }

        ServerPlayer *asPlayer() override {
            return nullptr;
        }

        void sendMessage(const std::string &message) override {
            (void) message;
        }

        void sendTranslation(const std::string &key, const std::vector<std::string> &parameters) override {
            (void) parameters;
            mKey = key;
        }

        CommandPermission getCommandPermission() const override {
            return CommandPermission::Internal;
        }
    };

    std::string run(Command &command, const std::vector<std::string> &arguments) {
        RecordingOrigin origin;
        command.execute(origin, arguments);
        return origin.mKey;
    }

    void followsTheCamera(ServerNetworkHandler &owner) {
        const NetworkIdentifier id("controlscheme", 1);
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 1).first->second;
        player.moveToLevel(owner.getWorlds().getDefault().getLevel(DimensionType::Overworld));
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        ControlSchemeCommand command(owner);
        CameraCommand camera(owner);
        const int32_t locked = (int32_t) ControlScheme::LockedPlayerRelativeStrafe;
        const int32_t relative = (int32_t) ControlScheme::CameraRelative;

        require(run(command, {"@a", "set", "camera_relative"}) == "commands.controlscheme.failed"
                        && player.getControlScheme() == locked,
                "a scheme was set without a camera");
        run(camera, {"@a", "set", "minecraft:free"});
        require(run(command, {"@a", "set", "camera_relative"}) == "commands.controlscheme.success"
                        && player.getControlScheme() == relative,
                "the free camera refused a scheme it allows");
        run(camera, {"@a", "set", "minecraft:free"});
        require(player.getControlScheme() == relative, "the next camera dropped a scheme it allows");
        run(camera, {"@a", "set", "minecraft:third_person"});
        require(player.getControlScheme() == locked, "a camera kept a scheme it does not allow");
        run(camera, {"@a", "set", "minecraft:free"});
        require(player.getControlScheme() == locked, "a dropped scheme came back with the camera that allows it");

        run(command, {"@a", "set", "camera_relative"});
        require(run(command, {"@a", "clear"}) == "commands.controlscheme.success" && player.getControlScheme() == locked,
                "clear did not bring the camera's scheme back");
        run(command, {"@a", "set", "camera_relative"});
        run(camera, {"@a", "clear"});
        require(player.getControlScheme() == locked, "clearing the camera left its scheme");

        require(run(command, {"@a", "set", "sideways"}) == "commands.generic.usage", "an unknown scheme was taken");
        require(run(command, {"@a", "set"}) == "commands.generic.usage", "set ran without a scheme");
    }
}

int main() {
    const std::filesystem::path originalRoot = ServerPaths::getRoot();
    const std::filesystem::path directory =
            std::filesystem::temp_directory_path()
            / ("falcon-controlscheme-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        ServerNetworkHandler owner("Control scheme command", "", 1);
        followsTheCamera(owner);
        std::cout << "controlscheme command checks passed\n";
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
