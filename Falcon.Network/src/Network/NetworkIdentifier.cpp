#include "Network/NetworkIdentifier.h"

#include <functional>

const NetworkIdentifier INVALID_NETWORK_IDENTIFIER;

namespace {
    size_t identityHash(NetworkIdentifier::Type type, const RakNet::RakNetGUID &guid,
                        const RakNet::SystemAddress &systemAddress, const std::string &networkID,
                        unsigned long long connectionID) {
        if (type == NetworkIdentifier::Type::RakNet)
            return std::hash<unsigned long long>()(guid.g) ^ RakNet::SystemAddressHash()(systemAddress);
        if (type == NetworkIdentifier::Type::NetherNet)
            return std::hash<std::string>()(networkID) ^ (size_t) connectionID;
        return RakNet::SystemAddressHash()(systemAddress);
    }
}

NetworkIdentifier::NetworkIdentifier()
        : mGuid(RakNet::UNASSIGNED_RAKNET_GUID), mSystemAddress(RakNet::UNASSIGNED_SYSTEM_ADDRESS),
          mConnectionID(0), mType(Type::Generic),
          mHash(identityHash(Type::Generic, mGuid, mSystemAddress, mNetworkID, mConnectionID)) {}

NetworkIdentifier::NetworkIdentifier(const RakNet::RakNetGUID &guid, const RakNet::SystemAddress &systemAddress)
        : mGuid(guid), mSystemAddress(systemAddress), mConnectionID(0), mType(Type::RakNet),
          mHash(identityHash(Type::RakNet, mGuid, mSystemAddress, mNetworkID, mConnectionID)) {}

NetworkIdentifier::NetworkIdentifier(const std::string &networkID, unsigned long long connectionID)
        : mGuid(RakNet::UNASSIGNED_RAKNET_GUID), mSystemAddress(RakNet::UNASSIGNED_SYSTEM_ADDRESS),
          mNetworkID(networkID), mConnectionID(connectionID), mType(Type::NetherNet),
          mHash(identityHash(Type::NetherNet, mGuid, mSystemAddress, mNetworkID, mConnectionID)) {}

std::string NetworkIdentifier::getAddress() const {
    if (mType == Type::NetherNet && mRemoteAddress.empty())
        return mNetworkID;

    return getObservedAddress();
}

std::string NetworkIdentifier::getObservedAddress() const {
    return mType == Type::NetherNet ? mRemoteAddress : mSystemAddress.ToString(false);
}

void NetworkIdentifier::setRemoteAddress(const std::string &address) {
    mRemoteAddress = address;
}

size_t NetworkIdentifier::getHash() const {
    return mHash;
}

std::string NetworkIdentifier::toString() const {
    if (mType == Type::NetherNet) {
        const std::string name = mNetworkID + " (" + std::to_string(mConnectionID) + ")";
        return mRemoteAddress.empty() ? name : mRemoteAddress + " " + name;
    }

    return mSystemAddress.ToString() + " (" + mGuid.ToString() + ")";
}

bool NetworkIdentifier::operator==(const NetworkIdentifier &right) const {
    if (mType != right.mType)
        return false;

    if (mType == Type::RakNet)
        return mGuid == right.mGuid && mSystemAddress == right.mSystemAddress;

    if (mType == Type::NetherNet)
        return mConnectionID == right.mConnectionID && mNetworkID == right.mNetworkID;

    return mSystemAddress == right.mSystemAddress;
}

bool NetworkIdentifier::operator!=(const NetworkIdentifier &right) const {
    return !(*this == right);
}

size_t NetworkIdentifier::Hasher::operator()(const NetworkIdentifier &identifier) const {
    return identifier.getHash();
}
