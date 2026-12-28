#pragma once

#include "Network/CompressedNetworkPeer.h"
#include "Network/NetworkIdentifier.h"

namespace nethernet {
    class Connection;
}

#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

// asks the attestation service what it makes of a client. The server only gathers what it observed and
// sends it; what is looked at lives in the service, not in this repository. A client is let in at once
// and the answer only says whether the client is to be removed: the service keeps its score
class ClientAttestation {
public:
    static ClientAttestation &getInstance();

    ~ClientAttestation();

    // gathers what was observed of a NetherNet client while it connected and asks; never blocks
    void inspect(const nethernet::Connection &connection);

    // asks again with what was observed of the client once it was playing; never blocks
    void inspectSession(const NetworkIdentifier &id, const CompressedNetworkPeer::BatchTraits &batches);

    // what the server saw of a client's join
    struct JoinObservation {
        // loading screens that followed no dimension change, and ones that did without the change's id
        unsigned char mUnmatchedLoadingScreens = 0;
        unsigned char mLoadingScreensWithoutId = 0;
        // whether its main hand held something, or another hotbar slot was selected, when it said it was ready
        bool mHandSetWhenReady = false;
        // ticks from SetLocalPlayerAsInitialized to its first equipment and emote list, 255 when none came
        unsigned char mEquipmentAfter = 255;
        bool mSkinHasEmotes = false;
        unsigned char mEmoteListAfter = 255;
    };

    // asks with how the client joined; never blocks
    void inspectJoin(const NetworkIdentifier &id, const JoinObservation &observation);

    // asks with the shape of the documents the client wrote for its login; never blocks
    void inspectLogin(const NetworkIdentifier &id, const std::string &authJwt, const std::string &clientJwt);

    // a JSON text with its values taken out: keys, punctuation and whitespace stay as written, a string value
    // becomes "" with only the escapes that say how it was encoded (the escaped forms of <, >, &, the line and
    // paragraph separators and control characters, as written), and each digit of a number becomes 9. Nothing of
    // the player is left
    static std::string shapeOf(const std::string &json, size_t limit);

    // whether an address is one of the internet
    static bool isPublicAddress(const std::string &address);

    // the clients the service said to remove since the last call
    std::vector<NetworkIdentifier> takeRemovals();

    // whether an answer of the service says to remove the client: a positive number, anything else keeps it
    static bool isRemoval(int status, const std::string &body);

private:
    struct Question {
        NetworkIdentifier mId;
        std::string mEvidence;
    };

    ClientAttestation() = default;

    void _ask(const NetworkIdentifier &id, std::string evidence);

    // the device a login names, the initial hop limit of its packets and those seen so far; empty when not known
    std::string _device(const NetworkIdentifier &id, int deviceOS);

    void _run();

    std::mutex mMutex;
    std::condition_variable mWake;
    std::deque<Question> mQuestions;
    std::vector<NetworkIdentifier> mRemovals;
    // the initial hop limit of clients that connected and did not log in yet
    std::deque<std::pair<NetworkIdentifier, int>> mHopLimits;
    // which initial hop limits logged in so far: 1 for 64, 2 for 128, 4 for 255
    unsigned char mHopLimitsSeen = 0;
    std::thread mWorker;
    bool mStopping = false;
};
