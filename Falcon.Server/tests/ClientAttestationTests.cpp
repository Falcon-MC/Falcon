#include "Network/ClientAttestation.h"
#include "Network/TransportTranscript.h"

#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef __linux__
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

extern "C" {
void falcon_transport_report_hop_limit(int socket);
int falcon_juice_recvfrom(int socket, char *buffer, size_t size, void *source);
}
#endif

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

#ifdef __linux__
    // an IPv4 datagram on the socket of both families the ICE library opens
    void receivesTheHopLimit(const std::vector<unsigned char> &request) {
        const int receiver = socket(AF_INET6, SOCK_DGRAM, 0);
        if (receiver < 0)
            return;
        const int off = 0;
        setsockopt(receiver, IPPROTO_IPV6, IPV6_V6ONLY, &off, sizeof(off));
        sockaddr_in6 bound = {};
        bound.sin6_family = AF_INET6;
        socklen_t boundLength = sizeof(bound);
        require(bind(receiver, reinterpret_cast<sockaddr *>(&bound), sizeof(bound)) == 0
                        && getsockname(receiver, reinterpret_cast<sockaddr *>(&bound), &boundLength) == 0,
                "the receiving socket could not be bound");
        falcon_transport_report_hop_limit(receiver);
        const timeval patience = {5, 0};
        setsockopt(receiver, SOL_SOCKET, SO_RCVTIMEO, &patience, sizeof(patience));

        const int sender = socket(AF_INET, SOCK_DGRAM, 0);
        const int hops = 100;
        setsockopt(sender, IPPROTO_IP, IP_TTL, &hops, sizeof(hops));
        sockaddr_in target = {};
        target.sin_family = AF_INET;
        target.sin_port = bound.sin6_port;
        target.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        sendto(sender, request.data(), request.size(), 0, reinterpret_cast<sockaddr *>(&target), sizeof(target));

        char buffer[2048];
        // the address, its length and the socket type
        alignas(sockaddr_storage) unsigned char source[sizeof(sockaddr_storage) + 16] = {};
        const int length = falcon_juice_recvfrom(receiver, buffer, sizeof(buffer), source);
        close(sender);
        close(receiver);
        require(length == (int) request.size(), "the datagram was not received whole");
        require(reinterpret_cast<const sockaddr *>(source)->sa_family == AF_INET, "the sender's address stayed mapped");
        require(falcon_transport_initial_hop_limit("abcd") == 128, "the hop limit of a datagram was not read");
        unsigned char types[64];
        falcon_transport_take_checks("abcd", types, sizeof(types));
    }
#endif

    // only a clear removal counts; a clean client, a note or a broken answer keeps the player
    void run() {
        require(ClientAttestation::isRemoval(200, "1"), "the removal answer was not read");
        require(ClientAttestation::isRemoval(200, "3"), "an older service's positive score was not a removal");
        require(!ClientAttestation::isRemoval(204, ""), "an empty answer removed the client");
        require(!ClientAttestation::isRemoval(200, ""), "an empty body removed the client");
        require(!ClientAttestation::isRemoval(200, "0"), "a zero removed the client");
        require(!ClientAttestation::isRemoval(200, "-4"), "a note removed the client");
        require(!ClientAttestation::isRemoval(500, "1"), "a failing service removed the client");
        require(!ClientAttestation::isRemoval(429, "1"), "a refused question removed the client");
        require(!ClientAttestation::isRemoval(200, "1x"), "a broken answer removed the client");
        require(!ClientAttestation::isRemoval(200, "1001"), "a number out of range removed the client");
        require(!ClientAttestation::isRemoval(200, "123456789"), "a long answer removed the client");

        // the shape keeps how a document was written and nothing of what it says
        const std::string document = "{\"b\":\"secret\",\"a\":[1,-2.50,true,null],\"c\": {\"d\":\"x\\\"y\"}}\n";
        require(ClientAttestation::shapeOf(document, 1024) == "{\"b\":\"\",\"a\":[9,-9.99,true,null],\"c\": {\"d\":\"\"}}\n",
                "the shape lost the layout or kept a value");
        require(ClientAttestation::shapeOf(document, 4) == "{\"b\"", "the shape went past its limit");
        // only the escapes that tell an encoder apart stay, exactly as written
        require(ClientAttestation::shapeOf("{\"x\":\"a\\u003cb\\u001f\\u00e9\\n\"}", 1024) == "{\"x\":\"\\u003c\\u001f\"}",
                "an escape that tells the encoder was lost, or a character of the player kept");
        require(ClientAttestation::shapeOf("{\"x\":\"a<b\\u001F\"}", 1024) == "{\"x\":\"\\u001F\"}",
                "the case of a control escape was not kept");

        // an INIT ACK: common header, chunk header, fixed fields, then a state cookie, forward TSN supported
        // and supported extensions padded to four bytes
        std::vector<unsigned char> packet(12, 0);
        const std::vector<unsigned char> cookie = {'d', 'c', 'S', 'C', 'T', 'P', '0', '0', 1, 2, 3, 4};
        std::vector<unsigned char> parameters = {0x00, 0x07, 0x00, (unsigned char) (4 + cookie.size())};
        parameters.insert(parameters.end(), cookie.begin(), cookie.end());
        parameters.insert(parameters.end(), {0xC0, 0x00, 0x00, 0x04, 0x80, 0x08, 0x00, 0x06, 0x82, 0xC0, 0x00, 0x00});
        const size_t chunkLength = 4 + 16 + parameters.size() - 2;
        packet.insert(packet.end(), {0x02, 0x00, 0x00, (unsigned char) chunkLength});
        packet.insert(packet.end(), 16, 0);
        packet.insert(packet.end(), parameters.begin(), parameters.end());
        unsigned char traits[64];
        const size_t size = falcon_transport_association_traits(packet.data(), packet.size(), traits, sizeof(traits));
        const std::vector<unsigned char> wanted = {7, 0, 8, 'd', 'c', 'S', 'C', 'T', 'P', '0', '0',
                                                   2, 0, 6, 0x00, 0x07, 0xC0, 0x00, 0x80, 0x08};
        require(std::vector<unsigned char>(traits, traits + size) == wanted,
                "the INIT ACK parameters or the cookie start were not read");

        // a binding request: username "srv1:abcd", then four attributes; the check is kept by the sender's
        // fragment, the part after the colon
        std::vector<unsigned char> request = {0x00, 0x01, 0x00, 0x00, 0x21, 0x12, 0xA4, 0x42};
        request.insert(request.end(), 12, 7);
        const std::vector<unsigned char> attributes = {0x00, 0x06, 0x00, 0x09, 's', 'r', 'v', '1', ':', 'a', 'b', 'c',
                                                       'd', 0, 0, 0, 0xC0, 0x57, 0x00, 0x04, 0, 0, 0, 0,
                                                       0x80, 0x2A, 0x00, 0x08, 0, 0, 0, 0, 0, 0, 0, 0,
                                                       0x00, 0x25, 0x00, 0x00, 0x00, 0x24, 0x00, 0x04, 0, 0, 0, 0};
        request[3] = (unsigned char) attributes.size();
        request.insert(request.end(), attributes.begin(), attributes.end());
        falcon_transport_note_check(request.data(), request.size(), 116);
        require(falcon_transport_initial_hop_limit("abcd") == 128, "the initial hop limit was not worked out");
        require(falcon_transport_initial_hop_limit("none") == 0, "a hop limit was made up");
        unsigned char types[64];
        const size_t typeSize = falcon_transport_take_checks("abcd", types, sizeof(types));
        const std::vector<unsigned char> wantedTypes = {0x00, 0x06, 0xC0, 0x57, 0x80, 0x2A, 0x00, 0x25, 0x00, 0x24};
        require(std::vector<unsigned char>(types, types + typeSize) == wantedTypes,
                "the connectivity check attributes were not kept by the sender's fragment");
        require(falcon_transport_take_checks("abcd", types, sizeof(types)) == 0, "a check was handed out twice");
        require(falcon_transport_initial_hop_limit("abcd") == 0, "a check taken was still known");
        falcon_transport_note_check(request.data(), request.size(), 0);
        require(falcon_transport_initial_hop_limit("abcd") == 0, "an unknown hop limit was given one");
        falcon_transport_take_checks("abcd", types, sizeof(types));

        for (const char *address: {"203.0.113.7", "172.32.0.1", "100.128.0.1", "2001:db8::1", "::ffff:203.0.113.7"})
            require(ClientAttestation::isPublicAddress(address), std::string("taken for private: ") + address);
        for (const char *address: {"", "12345", "127.0.0.1", "10.0.0.2", "172.17.0.1", "192.168.1.4", "169.254.1.1",
                                   "100.64.0.9", "::1", "fe80::1", "fd00::1", "::ffff:192.168.1.4"})
            require(!ClientAttestation::isPublicAddress(address), std::string("taken for public: ") + address);

#ifdef __linux__
        receivesTheHopLimit(request);
#endif
    }
}

int main() {
    try {
        run();
        std::cout << "client attestation checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::clog << "Client attestation regression failed: " << error.what() << '\n';
        return 1;
    }
}
