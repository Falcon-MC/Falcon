#include "Server/PlayerAccess.h"

#include "Network/ServerNetworkHandler.h"
#include "Protocol/Types/StartGameTypes.h"
#include "Server/PropertiesSettings.h"
#include "World/Actor/Player/ServerPlayer.h"

bool PlayerAccess::isVisitor(const ServerNetworkHandler &owner, const ServerPlayer &player) {
    return !player.isOp() && !player.isSimulated()
           && owner.getProperties().getDefaultPlayerPermissionLevel() == PlayerPermission::Visitor;
}
