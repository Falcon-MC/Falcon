#pragma once

#include <cstddef>

extern "C" {

// what the peer holding this certificate sent while its secure session was set up, as records of one
// byte (set when the server sent it), two bytes of length and the handshake message. Zero when
// nothing is held; a transcript is handed out once
size_t falcon_transport_take(const char *fingerprint, unsigned char *out, size_t capacity);

// how the same peer opened its association once the session was up: per INIT and INIT ACK chunk it sent, a
// record of the chunk type, two bytes of length and its parameter types in order, and a record of type 7 with
// the first bytes of the state cookie it chose. Read before falcon_transport_take, which forgets the peer
size_t falcon_transport_take_association(const char *fingerprint, unsigned char *out, size_t capacity);

// the attribute types, two bytes each and in order, of the first connectivity check the peer with this ICE
// username fragment sent. Zero when nothing is held; handed out once
size_t falcon_transport_take_checks(const char *fragment, unsigned char *out, size_t capacity);

// the hop limit the same check left the peer's system with, from the one it arrived with: 64, 128 or 255, zero when
// it is not known. Read before falcon_transport_take_checks, which forgets the check
int falcon_transport_initial_hop_limit(const char *fragment);

// the records falcon_transport_take_association hands out for one decrypted association packet
size_t falcon_transport_association_traits(const unsigned char *packet, size_t length, unsigned char *out,
                                           size_t capacity);

// keeps what a received datagram tells if it is a connectivity check; hopLimit is what it arrived with, zero when
// the system did not say
void falcon_transport_note_check(const unsigned char *datagram, size_t length, int hopLimit);
}
