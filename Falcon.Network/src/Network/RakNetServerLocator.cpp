#include "Network/RakNetServerLocator.h"

void RakNetServerLocator::setRakPeer(const std::shared_ptr<RakNet::RakPeerInterface> &rakPeer) {
    mRakPeer = rakPeer;
}

void RakNetServerLocator::announceServer(const PingedCompatibleServer &announcement, unsigned short portV4,
                                         unsigned short portV6) {
    const std::shared_ptr<RakNet::RakPeerInterface> rakPeer = mRakPeer.lock();
    if (rakPeer == nullptr)
        return;

    PingedCompatibleServer server = announcement;
    server.mServerId = rakPeer->GetMyGUID().g;

    const std::string rawAnnouncement = server.toAnnouncement(portV4, portV6);
    if (rawAnnouncement == mCurrentAnnouncement)
        return;

    mCurrentAnnouncement = rawAnnouncement;
    rakPeer->SetOfflinePingResponse(mCurrentAnnouncement.c_str(), (unsigned int) mCurrentAnnouncement.length());
}

void RakNetServerLocator::stopAnnouncingServer() {
    const std::shared_ptr<RakNet::RakPeerInterface> rakPeer = mRakPeer.lock();
    if (rakPeer == nullptr)
        return;

    mCurrentAnnouncement.clear();
    rakPeer->SetOfflinePingResponse("", 0);
}
