#pragma once

#include "Network/PingedCompatibleServer.h"
#include "RakNet/RakPeerInterface.h"

#include <memory>
#include <string>

class RakNetServerLocator {
public:
    void setRakPeer(const std::shared_ptr<RakNet::RakPeerInterface> &rakPeer);

    void announceServer(const PingedCompatibleServer &announcement, unsigned short portV4, unsigned short portV6);

    void stopAnnouncingServer();

    const std::string &getCurrentAnnouncement() const {
        return mCurrentAnnouncement;
    }

private:
    std::weak_ptr<RakNet::RakPeerInterface> mRakPeer;
    std::string mCurrentAnnouncement;
};
