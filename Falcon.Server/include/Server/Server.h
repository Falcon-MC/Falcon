#pragma once

#include "Server/ServerHost.h"

#include <string>

struct ServerSettings {
    ServerHostOptions host;
    bool runSetupWizard = true;
    bool acceptLicense = false;
    std::string language;
    // those of main, to start again after an update that did not get through
    char **arguments = nullptr;
};

void startServer(const ServerSettings &settings = ServerSettings());
