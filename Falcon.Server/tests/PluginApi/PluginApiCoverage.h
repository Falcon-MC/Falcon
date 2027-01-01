#pragma once

#include <falcon/falcon_api.h>

#include <string>
#include <vector>

// Counts what the tests really call, against the list read from the header the server is built with
namespace PluginApiCoverage {
    // the server's own table behind counting functions; given to the C++ wrapper of the plugin under test
    const FalconServerApi &table();

    struct Exception {
        // a function, an EVENT or an EVENT.function
        std::string mName;
        std::string mReason;
    };

    // only the calls of the plugin of that name count from now on
    void countOnly(const std::string &plugin);

    // the problems: a function never called, an event never heard or one of its values never read or changed, an
    // exception that is no longer one
    int report(const std::string &headers, const std::vector<Exception> &exceptions);
}
