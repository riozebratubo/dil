# 13. Encryption and secrets: dil::crypto and dil::secret

**Modules:** `dil/crypto` (random bytes, hashes, password hashing, encryption)
and `dil::secret` in `dil/support` (a small secret locked by the device's own
key store). **Switch them on:** nothing to switch on; each piece is linked only
if you use it.

Two different jobs, often confused:

| you want to | use |
| --- | --- |
| remember a **token or password** the app needs, on this device only | `dil::secret` |
| **encrypt the person's data** with a passphrase they choose, so it can be moved to another device or a server and still be unreadable | `dil::crypto` |
| make a **random id**, or a **checksum** of some data | `dil::crypto` |

All of it is C++. Every call is safe from any thread. Bytes are carried in a
`std::string` (it can hold any bytes, zeros included).

## Remembering a token: dil::secret

A sign-in token should never sit in a settings file in plain text. Seal it
with a key the device keeps (Android's KeyStore, Windows' DPAPI, the macOS
Keychain, the Linux desktop keyring):

```cpp checked
#include "dil/support/dil_secret.h"

std::string sealed_token;     // what you store: useless without this device

void remember(const std::string& token)
{
    if (dil::secret::available())
        dil::secret::seal("api-token", token, sealed_token);
}

std::string recall()
{
    std::string token;
    if (!dil::secret::open("api-token", sealed_token, token))
        return std::string();    // treat as "sign in again", never as corruption
    return token;
}
```

The sealed blob can be stored anywhere (a `persist property`, a file).
**It only opens on this device, for this install**: uninstalling the app or
clearing its data destroys the key, and then `open()` fails. That is the
point. Your app must handle it by asking the person to sign in again.

## Random bytes and ids

```cpp checked
#include "dil/crypto/dil_crypto.h"

std::string new_id()
{
    // 16 random bytes from the operating system, written as text: "q3N1fA0b..."
    return dil::crypto::base64url_encode(dil::crypto::random_bytes(16));
}
```

Never use `rand()` for anything secret: it is predictable.
`dil::crypto::random_bytes` is the operating system's secure generator.

## Hashes: a fingerprint of some data

A hash turns any amount of data into a short fixed-size fingerprint. The same
data always gives the same fingerprint; any change gives a different one.

```cpp checked
#include "dil/crypto/dil_crypto.h"

bool same_file_contents(const std::string& a, const std::string& b)
{
    return dil::crypto::sha256(a) == dil::crypto::sha256(b);   // 32 bytes each
}
```

`sha256()` and `blake2b()` are the hashes; `hmac_sha256(key, data)` is a hash
only someone with `key` can make, for checking a message was not changed.

**Do not hash passwords with these.** They are fast on purpose, which makes
guessing passwords fast too. For passwords, see the next section.

## Encrypting with a passphrase

The recipe, in three steps:

1. **Turn the passphrase into a key** with `argon2id`. It is slow and uses
   memory *on purpose*, so an attacker cannot try millions of guesses. It needs
   a **salt**: 16 random bytes, made once and stored next to the data (it is
   not secret).
2. **Encrypt** with `aes256gcm_seal`, using the key and a fresh random
   **nonce** (12 bytes) every time. Store the nonce with the result (not
   secret either).
3. **Decrypt** with `aes256gcm_open`. It fails if the passphrase is wrong *or*
   if a single byte of the data was changed — you never get back damaged data
   by mistake.

```cpp checked
#include "dil/crypto/dil_crypto.h"

namespace c = dil::crypto;

// Step 1: passphrase + salt -> 32-byte key. Takes a noticeable moment: do it once.
std::string make_key(const std::string& passphrase, const std::string& salt)
{
    c::Argon2Params p;                 // 3 passes, 64 MiB: a sensible default
    return c::argon2id(passphrase, salt, p, c::kAesKeySize);
}

// Step 2: what you store is nonce + sealed data.
std::string encrypt(const std::string& key, const std::string& plain)
{
    std::string nonce = c::random_bytes(c::kGcmNonceSize);
    std::string sealed;
    if (nonce.empty() || !c::aes256gcm_seal(key, nonce, "", plain, sealed))
        return std::string();
    return nonce + sealed;
}

// Step 3: false for a wrong key or damaged data.
bool decrypt(const std::string& key, const std::string& stored, std::string& plain)
{
    if (stored.size() < c::kGcmNonceSize + c::kGcmTagSize)
        return false;
    return c::aes256gcm_open(key, stored.substr(0, c::kGcmNonceSize), "",
                             stored.substr(c::kGcmNonceSize), plain);
}

void example()
{
    std::string salt = c::random_bytes(16);          // stored next to the data
    std::string key  = make_key("correct horse battery staple", salt);
    std::string box  = encrypt(key, "my diary");

    std::string back;
    if (decrypt(key, box, back))
        printf("%s\n", back.c_str());                // "my diary"
    c::wipe(key);                                    // forget the key when done
}
```

- **Never reuse a nonce with the same key.** Making a new random one for every
  `encrypt` (as above) is enough.
- The empty `""` is the "additional data": text that is not secret but must
  not be changed, such as a record's id. Pass the same on both sides.
- Running Argon2id on the frame thread freezes the screen for a moment: do it
  on a thread of your own and hand the key back with `dil::post()` (see
  [Talking to C++](06-talking-to-cpp.md#4-work-on-another-thread-dilpost)).
- Encrypted bytes are not text. To put them in JSON or a file name, write them
  with `base64url_encode()` and read them back with `base64url_decode()`.

## Why this is safe to rely on

The code is portable C++ with no dependence on the system's crypto library,
so data encrypted on Windows opens on Android and the other way round, byte
for byte. It uses the processor's AES instructions where there are some, and a
constant-time path elsewhere. `tests/runtime-crypto` checks every function
against the published RFC and NIST test vectors.

## Going further

- [dil::crypto and dil::secret reference](../../dil/README.md#keeping-data-secret-dilcrypto-and-dilsecret)

## Next

[14. Bluetooth](14-bluetooth.md)
