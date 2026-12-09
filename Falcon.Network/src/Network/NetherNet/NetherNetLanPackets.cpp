#include "Network/NetherNet/NetherNetLanPackets.h"

#include "Core/Utility/BinaryStream.h"

#include <algorithm>
#include <limits>

#include <openssl/rand.h>

namespace nethernet {

    namespace {

        // the reliable header: the recipient, the sender's nonce and the sequence after the usual header
        const size_t RELIABLE_HEADER_LENGTH = lan::HEADER_LENGTH + 24;
        // a reliable packet carries a whole message packet: its header, then the recipient and the signal length
        const size_t MESSAGE_HEADER_LENGTH = lan::HEADER_LENGTH + 12;
        const size_t MIN_RELIABLE_LENGTH = RELIABLE_HEADER_LENGTH + MESSAGE_HEADER_LENGTH;

        const size_t MAX_WAITING = 64;
        const size_t MAX_WINDOWS = 256;
        const uint64_t WINDOW_SIZE = 256;
        const int FIRST_REPEAT_MS = 100;
        const int MAX_REPEAT_MS = 500;
        const auto DELIVERY_TIMEOUT = std::chrono::seconds(3);
        const auto WINDOW_TIMEOUT = std::chrono::seconds(60);

        uint64_t readLong(const std::string &data, size_t offset) {
            uint64_t value = 0;
            for (size_t index = 0; index < 8; ++index)
                value |= (uint64_t) (unsigned char) data[offset + index] << (8 * index);
            return value;
        }

        uint16_t readShort(const std::string &data, size_t offset) {
            return (uint16_t) ((unsigned char) data[offset] | ((unsigned char) data[offset + 1] << 8));
        }

        std::string reliablePayload(uint64_t recipientId, uint64_t nonce, uint64_t sequence) {
            BinaryStream stream;
            stream.putLLong(recipientId);
            stream.putLLong(nonce);
            stream.putLLong(sequence);
            return stream.getBuffer();
        }

        uint64_t randomNonce() {
            uint64_t nonce = 0;
            while (nonce == 0) {
                unsigned char raw[8];
                if (RAND_bytes(raw, sizeof(raw)) != 1)
                    continue;
                for (size_t index = 0; index < sizeof(raw); ++index)
                    nonce |= (uint64_t) raw[index] << (8 * index);
            }
            return nonce;
        }

        // ages every sequence of the window by `steps`: bit n moves to bit n + steps
        void age(std::array<uint64_t, 4> &seen, uint64_t steps) {
            if (steps >= WINDOW_SIZE) {
                seen.fill(0);
                return;
            }
            const size_t words = (size_t) (steps / 64);
            const unsigned bits = (unsigned) (steps % 64);
            for (size_t index = seen.size(); index-- > 0;) {
                uint64_t value = 0;
                if (index >= words) {
                    value = seen[index - words] << bits;
                    if (bits != 0 && index > words)
                        value |= seen[index - words - 1] >> (64 - bits);
                }
                seen[index] = value;
            }
        }

    }

    std::string lan::frame(uint16_t packetId, uint64_t senderId, uint64_t version, const std::string &payload) {
        BinaryStream stream;
        stream.putLShort((uint16_t) (HEADER_LENGTH + payload.size()));
        stream.putLShort(packetId);
        stream.putLLong(senderId);
        stream.putLLong(version);
        stream.put(payload);
        return stream.getBuffer();
    }

    bool lan::readHeader(const std::string &frame, Header &header) {
        if (frame.size() < HEADER_LENGTH)
            return false;

        header.mLength = readShort(frame, 0);
        header.mPacketId = readShort(frame, 2);
        header.mSenderId = readLong(frame, 4);
        header.mVersion = readLong(frame, 12);
        return frame.size() >= header.mLength;
    }

    std::string lan::messageFrame(uint64_t senderId, uint64_t version, uint64_t recipientId, const std::string &data) {
        const uint32_t declared = (uint32_t) std::min<size_t>(data.size(), MAX_MESSAGE_LENGTH);
        BinaryStream payload;
        payload.putLLong(recipientId);
        payload.putLInt(declared);
        payload.put(data);

        // the game gives the capped signal's length, not the whole packet's
        std::string out = frame(PACKET_MESSAGE, senderId, version, payload.getBuffer());
        const uint16_t length = (uint16_t) (MESSAGE_HEADER_LENGTH + declared);
        out[0] = (char) (length & 0xff);
        out[1] = (char) (length >> 8);
        return out;
    }

    bool ReliableSignals::send(uint64_t senderId, uint64_t recipientId, const std::string &data,
                               const std::string &address, Clock::time_point now, std::string &frame) {
        std::lock_guard<std::mutex> lock(mMutex);
        if (mPending.size() >= MAX_WAITING || mSequence == std::numeric_limits<uint64_t>::max())
            return false;

        if (mNonce == 0)
            mNonce = randomNonce();
        const uint64_t sequence = ++mSequence;

        frame = lan::frame(lan::PACKET_RELIABLE, senderId, lan::VERSION,
                           reliablePayload(recipientId, mNonce, sequence)
                                   + lan::messageFrame(senderId, lan::VERSION, recipientId, data));

        Pending &pending = mPending[sequence];
        pending.mSenderId = senderId;
        pending.mRecipientId = recipientId;
        pending.mFrame = frame;
        pending.mAddress = address;
        pending.mDeadline = now + DELIVERY_TIMEOUT;
        pending.mNextSend = now + std::chrono::milliseconds(FIRST_REPEAT_MS);
        pending.mIntervalMs = FIRST_REPEAT_MS;
        return true;
    }

    bool ReliableSignals::receive(const std::string &frame, const std::string &address, Clock::time_point now,
                                  std::string &acknowledgement, uint64_t &recipientId, std::string &data) {
        acknowledgement.clear();

        lan::Header header;
        if (frame.size() < RELIABLE_HEADER_LENGTH || !lan::readHeader(frame, header) || header.mVersion != lan::VERSION
            || header.mLength != frame.size()
            || (header.mPacketId != lan::PACKET_RELIABLE && header.mPacketId != lan::PACKET_ACKNOWLEDGEMENT))
            return false;

        const uint64_t recipient = readLong(frame, lan::HEADER_LENGTH);
        const uint64_t nonce = readLong(frame, lan::HEADER_LENGTH + 8);
        const uint64_t sequence = readLong(frame, lan::HEADER_LENGTH + 16);
        if (header.mSenderId == 0 || recipient == 0 || nonce == 0 || sequence == 0)
            return false;

        std::lock_guard<std::mutex> lock(mMutex);
        if (header.mPacketId == lan::PACKET_ACKNOWLEDGEMENT) {
            if (frame.size() == RELIABLE_HEADER_LENGTH)
                _acknowledge(header, recipient, nonce, sequence, address);
            return false;
        }

        // the message inside is whole: from the same sender to the same recipient
        if (frame.size() < MIN_RELIABLE_LENGTH)
            return false;
        const std::string message = frame.substr(RELIABLE_HEADER_LENGTH);
        lan::Header inner;
        if (!lan::readHeader(message, inner) || inner.mLength < MESSAGE_HEADER_LENGTH
            || inner.mPacketId != lan::PACKET_MESSAGE || inner.mVersion != lan::VERSION
            || inner.mSenderId != header.mSenderId || readLong(message, lan::HEADER_LENGTH) != recipient)
            return false;

        for (auto it = mWindows.begin(); it != mWindows.end();) {
            if (now - it->second.mLastSeen >= WINDOW_TIMEOUT)
                it = mWindows.erase(it);
            else
                ++it;
        }

        const std::pair<uint64_t, uint64_t> key(header.mSenderId, nonce);
        auto found = mWindows.find(key);
        if (found == mWindows.end()) {
            if (mWindows.size() >= MAX_WINDOWS)
                return false;
            found = mWindows.emplace(key, Window()).first;
        }

        Window &window = found->second;
        if (sequence > window.mHighest) {
            age(window.mSeen, sequence - window.mHighest);
            window.mHighest = sequence;
        }
        const uint64_t offset = window.mHighest - sequence;
        if (offset >= WINDOW_SIZE)
            return false;

        uint64_t &word = window.mSeen[(size_t) (offset / 64)];
        const uint64_t bit = 1ull << (offset % 64);
        const bool seen = (word & bit) != 0;
        word |= bit;
        window.mLastSeen = now;

        // every copy is acknowledged, from the recipient it was sent to
        acknowledgement = lan::frame(lan::PACKET_ACKNOWLEDGEMENT, recipient, lan::VERSION,
                                     reliablePayload(header.mSenderId, nonce, sequence));
        if (seen)
            return false;

        recipientId = recipient;
        data = frame.substr(MIN_RELIABLE_LENGTH);
        return true;
    }

    bool ReliableSignals::_acknowledge(const lan::Header &header, uint64_t recipientId, uint64_t nonce,
                                       uint64_t sequence, const std::string &address) {
        const auto found = mPending.find(sequence);
        if (found == mPending.end())
            return false;

        const Pending &pending = found->second;
        if (nonce != mNonce || pending.mRecipientId != header.mSenderId || pending.mSenderId != recipientId
            || pending.mAddress != address)
            return false;

        mPending.erase(found);
        return true;
    }

    std::vector<ReliableSignals::Repeat> ReliableSignals::due(Clock::time_point now) {
        std::lock_guard<std::mutex> lock(mMutex);
        std::vector<Repeat> repeats;
        for (auto it = mPending.begin(); it != mPending.end();) {
            Pending &pending = it->second;
            if (now >= pending.mDeadline) {
                it = mPending.erase(it);
                continue;
            }
            if (now >= pending.mNextSend) {
                repeats.push_back(Repeat{pending.mFrame, pending.mAddress});
                pending.mIntervalMs = std::min(pending.mIntervalMs * 2, MAX_REPEAT_MS);
                pending.mNextSend = now + std::chrono::milliseconds(pending.mIntervalMs);
            }
            ++it;
        }
        return repeats;
    }

    bool ReliableSignals::nextRepeat(Clock::time_point &when) const {
        std::lock_guard<std::mutex> lock(mMutex);
        bool any = false;
        for (const auto &entry: mPending) {
            const Clock::time_point next = std::min(entry.second.mNextSend, entry.second.mDeadline);
            if (!any || next < when)
                when = next;
            any = true;
        }
        return any;
    }

    size_t ReliableSignals::waiting() const {
        std::lock_guard<std::mutex> lock(mMutex);
        return mPending.size();
    }

}
