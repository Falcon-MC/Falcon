// macOS declares the hop limit options only with this, set before any socket header
#ifdef __APPLE__
#define __APPLE_USE_RFC_3542
#endif

#include "Network/TransportTranscript.h"

// before OpenSSL: it may pull in the older Windows socket header
#ifdef _WIN32
#include <winsock2.h>
#else
#include <cerrno>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/uio.h>

extern "C" {
#include "addr.h"
}
#endif

#include <openssl/evp.h>
#include <openssl/ssl.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace {
    struct Transcript {
        std::vector<unsigned char> mRecords;
        std::vector<unsigned char> mAssociation;
        std::string mFingerprint;
        uint64_t mOpened = 0;
        bool mSawInit = false;
        bool mSawInitAck = false;
    };

    struct Checks {
        std::vector<unsigned char> mTypes;
        int mHopLimit = 0;
        uint64_t mOpened = 0;
    };

    // an association packet: ports, verification tag and checksum, then chunks of type, flags and length
    const size_t SCTP_COMMON_HEADER = 12;
    const unsigned char SCTP_INIT = 1;
    const unsigned char SCTP_INIT_ACK = 2;
    // initiate tag, receiver window, outbound and inbound streams, initial TSN
    const size_t SCTP_INIT_FIELDS = 16;
    const unsigned int SCTP_STATE_COOKIE = 7;
    const size_t COOKIE_PREFIX = 8;
    const size_t MAX_ASSOCIATION = 512;

    // a binding request: type, length, magic cookie, transaction id, then attributes of type and length
    const size_t STUN_HEADER = 20;
    const unsigned int STUN_BINDING_REQUEST = 0x0001;
    const uint32_t STUN_MAGIC_COOKIE = 0x2112A442;
    const unsigned int STUN_USERNAME = 0x0006;
    const size_t MAX_CHECK_TYPES = 32;
    const size_t MAX_CHECKS = 2048;

    // type, length, sequence, fragment offset, fragment length
    const size_t HEADER_LENGTH = 12;
    const size_t MAX_RECORD = 4096;
    const size_t MAX_TRANSCRIPT = 16 * 1024;
    const size_t MAX_SESSIONS = 2048;

    const unsigned char CLIENT_HELLO = 1;
    const unsigned char CERTIFICATE = 11;

    std::mutex gMutex;
    std::unordered_map<const void *, Transcript> gSessions;
    uint64_t gNextOpened = 0;
    std::unordered_map<std::string, Checks> gChecks;

    unsigned int big16(const unsigned char *data) {
        return ((unsigned int) data[0] << 8) | data[1];
    }

    void appendRecord(std::vector<unsigned char> &out, unsigned char tag, const unsigned char *bytes, size_t size) {
        out.push_back(tag);
        out.push_back((unsigned char) (size >> 8));
        out.push_back((unsigned char) (size & 255));
        out.insert(out.end(), bytes, bytes + size);
    }

    // per INIT or INIT ACK chunk, its parameter types in order, and the first bytes of a state cookie
    std::vector<unsigned char> associationTraits(const unsigned char *packet, size_t length) {
        std::vector<unsigned char> out;
        size_t offset = SCTP_COMMON_HEADER;
        while (offset + 4 <= length) {
            const unsigned char type = packet[offset];
            const size_t chunkLength = big16(packet + offset + 2);
            if (chunkLength < 4 || offset + chunkLength > length)
                break;

            if (type == SCTP_INIT || type == SCTP_INIT_ACK) {
                std::vector<unsigned char> types;
                size_t parameter = offset + 4 + SCTP_INIT_FIELDS;
                const size_t end = offset + chunkLength;
                while (parameter + 4 <= end) {
                    const unsigned int parameterType = big16(packet + parameter);
                    const size_t parameterLength = big16(packet + parameter + 2);
                    if (parameterLength < 4 || parameter + parameterLength > end)
                        break;
                    types.push_back(packet[parameter]);
                    types.push_back(packet[parameter + 1]);
                    if (parameterType == SCTP_STATE_COOKIE) {
                        const size_t cookie = std::min(parameterLength - 4, COOKIE_PREFIX);
                        appendRecord(out, (unsigned char) SCTP_STATE_COOKIE, packet + parameter + 4, cookie);
                    }
                    parameter += (parameterLength + 3) & ~(size_t) 3;
                }
                appendRecord(out, type, types.data(), types.size());
            }
            offset += (chunkLength + 3) & ~(size_t) 3;
        }
        return out;
    }

    void recordAssociation(const void *session, const unsigned char *packet, size_t length) {
        // an INIT or INIT ACK is never bundled: the first chunk says whether to look further
        if (length < SCTP_COMMON_HEADER + 4
            || (packet[SCTP_COMMON_HEADER] != SCTP_INIT && packet[SCTP_COMMON_HEADER] != SCTP_INIT_ACK))
            return;

        std::lock_guard<std::mutex> lock(gMutex);
        const auto found = gSessions.find(session);
        if (found == gSessions.end())
            return;
        Transcript &transcript = found->second;
        bool &seen = packet[SCTP_COMMON_HEADER] == SCTP_INIT ? transcript.mSawInit : transcript.mSawInitAck;
        if (seen)
            return;
        seen = true;

        const std::vector<unsigned char> traits = associationTraits(packet, length);
        if (transcript.mAssociation.size() + traits.size() <= MAX_ASSOCIATION)
            transcript.mAssociation.insert(transcript.mAssociation.end(), traits.begin(), traits.end());
    }

    std::string fingerprintOf(const unsigned char *certificate, size_t size) {
        unsigned char digest[EVP_MAX_MD_SIZE];
        unsigned int length = 0;
        if (EVP_Digest(certificate, size, digest, &length, EVP_sha256(), nullptr) != 1)
            return std::string();

        static const char HEX[] = "0123456789ABCDEF";
        std::string fingerprint;
        for (unsigned int index = 0; index < length; index++) {
            if (index != 0)
                fingerprint.push_back(':');
            fingerprint.push_back(HEX[digest[index] >> 4]);
            fingerprint.push_back(HEX[digest[index] & 15]);
        }
        return fingerprint;
    }

    bool sameFingerprint(const std::string &left, const char *right) {
        const size_t length = std::strlen(right);
        if (left.size() != length)
            return false;
        for (size_t index = 0; index < length; index++) {
            char a = left[index];
            char b = right[index];
            if (a >= 'a' && a <= 'f')
                a = (char) (a - 32);
            if (b >= 'a' && b <= 'f')
                b = (char) (b - 32);
            if (a != b)
                return false;
        }
        return true;
    }

    void record(const void *session, bool sent, const unsigned char *data, size_t length) {
        if (length < HEADER_LENGTH)
            return;

        std::lock_guard<std::mutex> lock(gMutex);
        // a first hello opens a new session on a pointer that may have served another
        if (sent && data[0] == CLIENT_HELLO && data[4] == 0 && data[5] == 0) {
            // full: the oldest goes, a burst of hellos must not wipe the handshakes in progress
            if (gSessions.size() >= MAX_SESSIONS && gSessions.find(session) == gSessions.end()) {
                auto oldest = gSessions.begin();
                for (auto it = gSessions.begin(); it != gSessions.end(); ++it) {
                    if (it->second.mOpened < oldest->second.mOpened)
                        oldest = it;
                }
                gSessions.erase(oldest);
            }
            Transcript &opened = gSessions[session];
            opened = Transcript();
            opened.mOpened = gNextOpened++;
        }

        const auto found = gSessions.find(session);
        if (found == gSessions.end())
            return;
        Transcript &transcript = found->second;

        // of what the server sent itself, the header says enough
        const size_t kept = sent ? HEADER_LENGTH : length;
        if (kept > MAX_RECORD || transcript.mRecords.size() + 3 + kept > MAX_TRANSCRIPT)
            return;

        transcript.mRecords.push_back(sent ? 1 : 0);
        transcript.mRecords.push_back((unsigned char) (kept >> 8));
        transcript.mRecords.push_back((unsigned char) (kept & 255));
        transcript.mRecords.insert(transcript.mRecords.end(), data, data + kept);

        // a certificate list: its length, then the first certificate's length and bytes
        if (!sent && data[0] == CERTIFICATE && length >= HEADER_LENGTH + 6) {
            const unsigned char *body = data + HEADER_LENGTH;
            const size_t size = ((size_t) body[3] << 16) | ((size_t) body[4] << 8) | body[5];
            if (size != 0 && HEADER_LENGTH + 6 + size <= length)
                transcript.mFingerprint = fingerprintOf(body + 6, size);
        }
    }

    void onMessage(int sent, int version, int contentType, const void *data, size_t length, SSL *session,
                   void *argument) {
        (void) version;
        (void) argument;
        if (contentType != SSL3_RT_HANDSHAKE || data == nullptr || session == nullptr || SSL_is_dtls(session) != 1)
            return;
        record(session, sent != 0, static_cast<const unsigned char *>(data), length);
    }
}

extern "C" {

// the transport library is built to read its decrypted records through this: what a peer's association
// opened with is in the first of them
int falcon_transport_read(SSL *session, void *buffer, int size) {
    const int read = SSL_read(session, buffer, size);
    if (read > 0 && SSL_is_dtls(session) == 1)
        recordAssociation(session, static_cast<const unsigned char *>(buffer), (size_t) read);
    return read;
}

size_t falcon_transport_association_traits(const unsigned char *packet, size_t length, unsigned char *out,
                                           size_t capacity) {
    if (packet == nullptr || out == nullptr)
        return 0;
    const std::vector<unsigned char> traits = associationTraits(packet, length);
    if (traits.size() > capacity)
        return 0;
    std::memcpy(out, traits.data(), traits.size());
    return traits.size();
}

size_t falcon_transport_take_association(const char *fingerprint, unsigned char *out, size_t capacity) {
    if (fingerprint == nullptr || out == nullptr)
        return 0;

    std::lock_guard<std::mutex> lock(gMutex);
    for (const auto &entry: gSessions) {
        if (!sameFingerprint(entry.second.mFingerprint, fingerprint))
            continue;
        const std::vector<unsigned char> &association = entry.second.mAssociation;
        if (association.size() > capacity)
            return 0;
        std::memcpy(out, association.data(), association.size());
        return association.size();
    }
    return 0;
}

void falcon_transport_note_check(const unsigned char *datagram, size_t length, int hopLimit) {
    if (datagram == nullptr || length < STUN_HEADER || big16(datagram) != STUN_BINDING_REQUEST)
        return;
    const uint32_t cookie = ((uint32_t) datagram[4] << 24) | ((uint32_t) datagram[5] << 16)
                            | ((uint32_t) datagram[6] << 8) | datagram[7];
    if (cookie != STUN_MAGIC_COOKIE)
        return;

    const size_t end = std::min(length, STUN_HEADER + big16(datagram + 2));
    std::vector<unsigned char> types;
    std::string fragment;
    size_t offset = STUN_HEADER;
    while (offset + 4 <= end) {
        const unsigned int type = big16(datagram + offset);
        const size_t size = big16(datagram + offset + 2);
        if (offset + 4 + size > end)
            break;
        if (types.size() < MAX_CHECK_TYPES * 2) {
            types.push_back(datagram[offset]);
            types.push_back(datagram[offset + 1]);
        }
        // the sender writes the receiver's fragment, a colon, then its own
        if (type == STUN_USERNAME) {
            const std::string username(reinterpret_cast<const char *>(datagram + offset + 4), size);
            const size_t colon = username.find(':');
            if (colon != std::string::npos)
                fragment = username.substr(colon + 1);
        }
        offset += 4 + ((size + 3) & ~(size_t) 3);
    }
    if (fragment.empty())
        return;

    std::lock_guard<std::mutex> lock(gMutex);
    if (gChecks.count(fragment) != 0)
        return;
    // full: the oldest goes
    if (gChecks.size() >= MAX_CHECKS) {
        auto oldest = gChecks.begin();
        for (auto it = gChecks.begin(); it != gChecks.end(); ++it) {
            if (it->second.mOpened < oldest->second.mOpened)
                oldest = it;
        }
        gChecks.erase(oldest);
    }
    Checks &checks = gChecks[fragment];
    checks.mTypes = std::move(types);
    checks.mHopLimit = hopLimit;
    checks.mOpened = gNextOpened++;
}

int falcon_transport_initial_hop_limit(const char *fragment) {
    if (fragment == nullptr)
        return 0;

    std::lock_guard<std::mutex> lock(gMutex);
    const auto found = gChecks.find(fragment);
    if (found == gChecks.end() || found->second.mHopLimit <= 0)
        return 0;
    // systems start at one of these and every router takes one off
    for (const int initial: {64, 128}) {
        if (found->second.mHopLimit <= initial)
            return initial;
    }
    return 255;
}

size_t falcon_transport_take_checks(const char *fragment, unsigned char *out, size_t capacity) {
    if (fragment == nullptr || out == nullptr)
        return 0;

    std::lock_guard<std::mutex> lock(gMutex);
    const auto found = gChecks.find(fragment);
    if (found == gChecks.end())
        return 0;
    const size_t size = found->second.mTypes.size();
    const bool fits = size <= capacity;
    if (fits)
        std::memcpy(out, found->second.mTypes.data(), size);
    gChecks.erase(found);
    return fits ? size : 0;
}

#ifdef _WIN32
typedef SOCKET FalconJuiceSocket;
#else
typedef int FalconJuiceSocket;
#endif

int udp_recvfrom(FalconJuiceSocket socket, char *buffer, size_t size, void *source);

FalconJuiceSocket udp_create_socket(const void *config);

void falcon_transport_report_hop_limit(FalconJuiceSocket socket) {
#ifndef _WIN32
    // a socket of one family refuses the option of the other: what is refused is only not reported
    const int enabled = 1;
    setsockopt(socket, IPPROTO_IP, IP_RECVTTL, &enabled, sizeof(enabled));
    setsockopt(socket, IPPROTO_IPV6, IPV6_RECVHOPLIMIT, &enabled, sizeof(enabled));
#else
    (void) socket;
#endif
}

// the ICE library is built to open its sockets through this
FalconJuiceSocket falcon_juice_create_socket(const void *config) {
    const FalconJuiceSocket socket = udp_create_socket(config);
#ifndef _WIN32
    if (socket >= 0)
        falcon_transport_report_hop_limit(socket);
#endif
    return socket;
}

#ifndef _WIN32
// the hop limit a datagram arrived with, 0 when the system did not say
static int hopLimitOf(msghdr &message) {
    for (cmsghdr *control = CMSG_FIRSTHDR(&message); control != nullptr; control = CMSG_NXTHDR(&message, control)) {
        const bool v4 = control->cmsg_level == IPPROTO_IP
                        && (control->cmsg_type == IP_TTL || control->cmsg_type == IP_RECVTTL);
        const bool v6 = control->cmsg_level == IPPROTO_IPV6 && control->cmsg_type == IPV6_HOPLIMIT;
        if (!v4 && !v6)
            continue;
        // an int on Linux, one byte for IPv4 on macOS
        if (control->cmsg_len >= CMSG_LEN(sizeof(int))) {
            int value = 0;
            std::memcpy(&value, CMSG_DATA(control), sizeof(value));
            return value;
        }
        return control->cmsg_len >= CMSG_LEN(1) ? (int) *CMSG_DATA(control) : 0;
    }
    return 0;
}

// what udp_recvfrom does, and the hop limit with it
static int receiveWithHopLimit(int socket, char *buffer, size_t size, addr_record_t *source, int &hopLimit) {
    for (;;) {
        alignas(cmsghdr) char control[128];
        iovec part = {buffer, size};
        msghdr message = {};
        message.msg_name = &source->addr;
        message.msg_namelen = sizeof(source->addr);
        message.msg_iov = &part;
        message.msg_iovlen = 1;
        message.msg_control = control;
        message.msg_controllen = sizeof(control);

        source->socktype = SOCK_DGRAM;
        const int length = (int) recvmsg(socket, &message, 0);
        if (length < 0 && (errno == ECONNRESET || errno == ENETRESET || errno == ECONNREFUSED))
            continue;
        if (length >= 0) {
            source->len = message.msg_namelen;
            addr_unmap_inet6_v4mapped(reinterpret_cast<sockaddr *>(&source->addr), &source->len);
            hopLimit = hopLimitOf(message);
        }
        return length;
    }
}
#endif

// the ICE library is built to receive its datagrams through this: connectivity checks are only seen there
int falcon_juice_recvfrom(FalconJuiceSocket socket, char *buffer, size_t size, void *source) {
    int hopLimit = 0;
#ifdef _WIN32
    const int length = udp_recvfrom(socket, buffer, size, source);
#else
    const int length = receiveWithHopLimit(socket, buffer, size, static_cast<addr_record_t *>(source), hopLimit);
#endif
    if (length > 0)
        falcon_transport_note_check(reinterpret_cast<const unsigned char *>(buffer), (size_t) length, hopLimit);
    return length;
}

// the transport library is built to call this where it would set its info callback: its contexts are
// not reachable any other way
void falcon_transport_install(SSL_CTX *context, void (*callback)(const SSL *, int, int)) {
    SSL_CTX_set_info_callback(context, callback);
    SSL_CTX_set_msg_callback(context, &onMessage);
}

size_t falcon_transport_take(const char *fingerprint, unsigned char *out, size_t capacity) {
    if (fingerprint == nullptr || out == nullptr)
        return 0;

    std::lock_guard<std::mutex> lock(gMutex);
    for (auto it = gSessions.begin(); it != gSessions.end(); ++it) {
        if (!sameFingerprint(it->second.mFingerprint, fingerprint))
            continue;

        const size_t size = it->second.mRecords.size();
        const bool fits = size <= capacity;
        if (fits)
            std::memcpy(out, it->second.mRecords.data(), size);
        gSessions.erase(it);
        return fits ? size : 0;
    }
    return 0;
}
}
