#line 1 "/home/claude/tobi/firmware/TobiGarage/tg_crypto.h"
// Garage Tobi – Krypto-Bausteine (laufen auf ESP32 und auf dem PC)
// SHA-256, HMAC-SHA256, X25519 (RFC 7748) über mbedTLS, dazu "seal":
// Verschlüsselung + Authentisierung (HMAC-CTR, Encrypt-then-MAC).
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace tgc {

// Zufallsbytes – wird von der Plattform bereitgestellt (ESP32: Hardware-RNG).
void random(uint8_t* out, size_t n);
uint32_t random32();

void sha256(const void* data, size_t n, uint8_t out[32]);
void hmac(const uint8_t* key, size_t klen, const void* data, size_t n, uint8_t out[32]);

struct Sha256 {
  void* ctx = nullptr;
  Sha256();
  ~Sha256();
  void begin();
  void update(const void* d, size_t n);
  void finish(uint8_t out[32]);
};

struct Hmac {
  void* ctx = nullptr;
  Hmac();
  ~Hmac();
  void begin(const uint8_t* key, size_t klen);
  void update(const void* d, size_t n);
  void update(const char* s);
  void finish(uint8_t out[32]);
};

// X25519: priv wird intern "geklemmt". Liefert false bei ungültigem Ergebnis.
bool x25519(const uint8_t priv[32], const uint8_t peerPub[32], uint8_t shared[32]);
bool x25519Keypair(uint8_t priv[32], uint8_t pub[32]);

// seal: out = nonce(12) | ciphertext(n) | tag(16). Rückgabe: Länge (n+28).
// nonce12 == nullptr -> zufällig.
size_t seal(const uint8_t key[32], const uint8_t* aad, size_t aadLen,
            const uint8_t* pt, size_t n, uint8_t* out, const uint8_t* nonce12 = nullptr);
// open: in = nonce|ct|tag, pt bekommt n-28 Bytes. false = manipuliert/falscher Schlüssel.
bool open(const uint8_t key[32], const uint8_t* aad, size_t aadLen,
          const uint8_t* in, size_t n, uint8_t* pt);

bool equal(const uint8_t* a, const uint8_t* b, size_t n);  // konstante Laufzeit
void wipe(void* p, size_t n);

void toHex(const uint8_t* b, size_t n, char* out);          // out: 2n+1
bool fromHex(const char* s, uint8_t* out, size_t n);       // genau 2n Zeichen

}  // namespace tgc
