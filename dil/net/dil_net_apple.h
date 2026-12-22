// dil::net on Apple platforms, inside: what the NSURLSession backend (dil_net_apple.mm) shares with the WebSocket
// one (dil_net_ws_apple.mm) -- the TLS checks made inside the handshake. Not part of the API.
//
// A pin is checked in the server-trust challenge, which NSURLSession raises before it sends anything: a wrong pin
// cancels the challenge, so the server that presented it has been sent nothing -- not the body and not the
// headers (the review-2 fix every backend honours). Verification may be relaxed (Tls::verify false, trust on first
// use) or pointed at a CA of the app's own (Tls::ca_pem); the pins and the peer's own pin are worked out from the
// leaf certificate either way.
#pragma once

#include "dil/net/dil_net.h"

#import <Foundation/Foundation.h>
#import <Security/Security.h>

#include <string>

namespace dil {
namespace net {
namespace backend {
namespace apple {

// What a server-trust challenge decided, for the transfer to report.
struct TrustResult
{
    bool        accepted = true;
    bool        pin_failed = false;
    std::string why;         // when not accepted
    std::string peer_pin;    // "sha256/<base64>" of the leaf's public key info, else the whole certificate's
    std::string peer_cert;   // "cert-sha256/<base64>" of the whole leaf certificate
};

// Whether a request's TLS options need a challenge of its own (and so a connection of its own: a pin never rides
// on a connection made earlier, as no backend lets it).
bool tls_is_special(const Tls& tls);

// Evaluates `trust` for `host` under `tls`: the system's roots, or the CA in Tls::ca_pem alone, or nothing at all
// when Tls::verify is off -- then the pins.
TrustResult check_trust(SecTrustRef trust, const std::string& host, const Tls& tls);

// The pin spellings of a DER certificate, as every backend makes them.
bool pins_of_der(const std::string& der, std::string& spki_pin, std::string& cert_pin);

} // namespace apple
} // namespace backend
} // namespace net
} // namespace dil
