#pragma once

#include "Network/Server/ServerTransport.h"
#include "RakNet/RakPeerInterface.h"

#include <memory>

class RakNetServerTransport : public ServerTransport {
public:
    RakNetServerTransport(const std::shared_ptr<RakNet::RakPeerInterface> &rakPeer, const RakNet::RakNetGUID &guid);

protected:
    void _closeTransport() override;

private:
    std::weak_ptr<RakNet::RakPeerInterface> mRakPeer;
    RakNet::RakNetGUID mGuid;
};
