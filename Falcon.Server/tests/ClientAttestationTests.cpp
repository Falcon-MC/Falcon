#include "Network/ClientAttestation.h"
#include "Network/TransportTranscript.h"

#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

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
        falcon_transport_note_check(request.data(), request.size());
        unsigned char types[64];
        const size_t typeSize = falcon_transport_take_checks("abcd", types, sizeof(types));
        const std::vector<unsigned char> wantedTypes = {0x00, 0x06, 0xC0, 0x57, 0x80, 0x2A, 0x00, 0x25, 0x00, 0x24};
        require(std::vector<unsigned char>(types, types + typeSize) == wantedTypes,
                "the connectivity check attributes were not kept by the sender's fragment");
        require(falcon_transport_take_checks("abcd", types, sizeof(types)) == 0, "a check was handed out twice");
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
