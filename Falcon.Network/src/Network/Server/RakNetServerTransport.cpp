#include "Network/Server/RakNetServerTransport.h"

RakNetServerTransport::RakNetServerTransport(const std::shared_ptr<RakNet::RakPeerInterface> &rakPeer,
                                             const RakNet::RakNetGUID &guid)
        : mRakPeer(rakPeer), mGuid(guid) {
}

void RakNetServerTransport::_closeTransport() {
    if (const std::shared_ptr<RakNet::RakPeerInterface> rakPeer = mRakPeer.lock())
        rakPeer->CloseConnection(mGuid, true);
}
