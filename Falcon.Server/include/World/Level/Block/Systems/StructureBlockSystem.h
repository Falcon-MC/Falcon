#pragma once

#include "World/Level/Structure/McStructure.h"

#include <memory>
#include <optional>
#include <vector>

class ScriptStructureRegistry;
class ServerPlayer;
class StructureBlockActor;
class StructureBlockUpdatePacket;
class StructureTemplateDataRequestPacket;

class StructureBlockSystem {
public:
    StructureBlockSystem();
    ~StructureBlockSystem();

    static bool canEdit(ServerPlayer &player, const Vector3i &position);

    void update(ServerNetworkHandler &owner, ServerPlayer &player, const StructureBlockUpdatePacket &packet);

    void request(ServerNetworkHandler &owner, ServerPlayer &player, const StructureTemplateDataRequestPacket &packet);

    static constexpr int32_t MAX_HEIGHT = 257;
    static constexpr float MAX_ANIMATION_SECONDS = 300.0f;

    static bool validName(const std::string &name);

    ScriptStructureRegistry &registry(ServerNetworkHandler &owner, Level &level);
    std::shared_ptr<McStructure> find(ServerNetworkHandler &owner, Level &level, const std::string &name);

    bool activate(ServerNetworkHandler &owner, Level &level, const StructureBlockActor &actor, bool saveToDisk,
                  std::optional<uint32_t> seed = std::nullopt);

    void tick(ServerNetworkHandler &owner, Level &level);

private:
    struct Placement {
        Level *mLevel;
        std::shared_ptr<McStructure> mStructure;
        McStructure::PlaceOptions mOptions;
        Vector3i mPosition;
        int64_t mTicks;
        int64_t mTick;
        int64_t mUnits;
        int64_t mCellsPerUnit;
        std::vector<Vector3i> mPendingBlockUpdates;
        std::vector<int32_t> mCellOrder;
    };

    std::unique_ptr<ScriptStructureRegistry> mRegistry;
    std::vector<Placement> mPending;
};
