#include "Server/Commands/UpdateCommand.h"

#include "Network/ServerNetworkHandler.h"
#include "Server/PropertiesSettings.h"
#include "Server/VersionChecker.h"

UpdateCommand::UpdateCommand(ServerNetworkHandler &handler)
        : Command("update", "Installs the newest build of Falcon for the next restart", "/update"), mHandler(handler) {}

bool UpdateCommand::execute(CommandOrigin &sender, const std::vector<std::string> &arguments) {
    (void) arguments;

    if (!VersionChecker::updateNow(VersionChecker::channelOf(mHandler.getProperties().getAutoUpdate()))) {
        sender.sendError("Falcon is already looking for an update");
        return false;
    }
    sender.sendMessage("Looking for an update. The console tells when it is ready, then restart the server");
    return true;
}
