#line 1 "/home/claude/tobi/firmware/TobiGarage/tg_crypto.cpp"
// Garage Tobi – Krypto-Bausteine, Implementierung über mbedTLS 3.6
#include "tg_crypto.h"
#include <string.h>
#include "mbedtls/sha256.h"
#include "mbedtls/md.h"
#include "mbedtls/ecp.h"
#include "mbedtls/ecdh.h"
#include "mbedtls/bignum.h"

namespace tgc {

uint32_t random32() {
  uint32_t v;
  random((uint8_t*)&v, 4);
  return v;
}

void sha256(const void* data, size_t n, uint8_t out[32]) {
  mbedtls_sha256((const unsigned char*)data, n, out, 0);
}

void hmac(const uint8_t* key, size_t klen, const void* data, size_t n, uint8_t out[32]) {
  mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), key, klen,
                  (const unsigned char*)data, n, out);
}

Sha256::Sha256() { ctx = new mbedtls_sha256_context; mbedtls_sha256_init((mbedtls_sha256_context*)ctx); }
Sha256::~Sha256() { mbedtls_sha256_free((mbedtls_sha256_context*)ctx); delete (mbedtls_sha256_context*)ctx; }
void Sha256::begin() { mbedtls_sha256_starts((mbedtls_sha256_context*)ctx, 0); }
void Sha256::update(const void* d, size_t n) { mbedtls_sha256_update((mbedtls_sha256_context*)ctx, (const unsigned char*)d, n); }
void Sha256::finish(uint8_t out[32]) { mbedtls_sha256_finish((mbedtls_sha256_context*)ctx, out); }

Hmac::Hmac() {
  ctx = new mbedtls_md_context_t;
  mbedtls_md_init((mbedtls_md_context_t*)ctx);
  mbedtls_md_setup((mbedtls_md_context_t*)ctx, mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), 1);
}
Hmac::~Hmac() { mbedtls_md_free((mbedtls_md_context_t*)ctx); delete (mbedtls_md_context_t*)ctx; }
void Hmac::begin(const uint8_t* key, size_t klen) { mbedtls_md_hmac_starts((mbedtls_md_context_t*)ctx, key, klen); }
void Hmac::update(const void* d, size_t n) { mbedtls_md_hmac_update((mbedtls_md_context_t*)ctx, (const unsigned char*)d, n); }
void Hmac::update(const char* s) { update(s, strlen(s)); }
void Hmac::finish(uint8_t out[32]) { mbedtls_md_hmac_finish((mbedtls_md_context_t*)ctx, out); }

static int rngCb(void*, unsigned char* b, size_t n) {
  random(b, n);
  return 0;
}

bool x25519(const uint8_t priv[32], const uint8_t peerPub[32], uint8_t shared[32]) {
  mbedtls_ecp_group g;
  mbedtls_mpi d, z;
  mbedtls_ecp_point Q;
  mbedtls_ecp_group_init(&g);
  mbedtls_mpi_init(&d);
  mbedtls_mpi_init(&z);
  mbedtls_ecp_point_init(&Q);
  uint8_t k[32], u[32];
  memcpy(k, priv, 32);
  k[0] &= 248; k[31] &= 127; k[31] |= 64;
  memcpy(u, peerPub, 32);
  u[31] &= 127;
  bool ok = false;
  if (mbedtls_ecp_group_load(&g, MBEDTLS_ECP_DP_CURVE25519) == 0 &&
      mbedtls_mpi_read_binary_le(&d, k, 32) == 0 &&
      mbedtls_ecp_point_read_binary(&g, &Q, u, 32) == 0 &&
      mbedtls_ecdh_compute_shared(&g, &z, &Q, &d, rngCb, nullptr) == 0 &&
      mbedtls_mpi_write_binary_le(&z, shared, 32) == 0) {
    uint8_t acc = 0;
    for (int i = 0; i < 32; i++) acc |= shared[i];
    ok = acc != 0;
  }
  wipe(k, sizeof k);
  mbedtls_mpi_free(&d);
  mbedtls_mpi_free(&z);
  mbedtls_ecp_point_free(&Q);
  mbedtls_ecp_group_free(&g);
  return ok;
}

bool x25519Keypair(uint8_t priv[32], uint8_t pub[32]) {
  static const uint8_t base[32] = {9};
  random(priv, 32);
  priv[0] &= 248; priv[31] &= 127; priv[31] |= 64;
  return x25519(priv, base, pub);
}

static void deriveKeys(const uint8_t key[32], uint8_t kE[32], uint8_t kM[32]) {
  hmac(key, 32, "tg-enc", 6, kE);
  hmac(key, 32, "tg-mac", 6, kM);
}

static void keystreamXor(const uint8_t kE[32], const uint8_t nonce[12], const uint8_t* in, size_t n, uint8_t* out) {
  uint8_t blk[16], ks[32];
  memcpy(blk, nonce, 12);
  for (size_t off = 0, i = 0; off < n; off += 32, i++) {
    blk[12] = (uint8_t)(i >> 24); blk[13] = (uint8_t)(i >> 16); blk[14] = (uint8_t)(i >> 8); blk[15] = (uint8_t)i;
    hmac(kE, 32, blk, 16, ks);
    size_t m = n - off < 32 ? n - off : 32;
    for (size_t j = 0; j < m; j++) out[off + j] = in[off + j] ^ ks[j];
  }
  wipe(ks, sizeof ks);
}

static void tagOf(const uint8_t kM[32], const uint8_t nonce[12], const uint8_t* aad, size_t aadLen,
                  const uint8_t* ct, size_t n, uint8_t tag[32]) {
  Hmac h;
  h.begin(kM, 32);
  h.update(nonce, 12);
  uint8_t al[4] = {(uint8_t)(aadLen >> 24), (uint8_t)(aadLen >> 16), (uint8_t)(aadLen >> 8), (uint8_t)aadLen};
  h.update(al, 4);
  if (aadLen) h.update(aad, aadLen);
  if (n) h.update(ct, n);
  h.finish(tag);
}

size_t seal(const uint8_t key[32], const uint8_t* aad, size_t aadLen, const uint8_t* pt, size_t n,
            uint8_t* out, const uint8_t* nonce12) {
  uint8_t kE[32], kM[32], tag[32];
  deriveKeys(key, kE, kM);
  if (nonce12) memcpy(out, nonce12, 12); else random(out, 12);
  keystreamXor(kE, out, pt, n, out + 12);
  tagOf(kM, out, aad, aadLen, out + 12, n, tag);
  memcpy(out + 12 + n, tag, 16);
  wipe(kE, 32); wipe(kM, 32);
  return n + 28;
}

bool open(const uint8_t key[32], const uint8_t* aad, size_t aadLen, const uint8_t* in, size_t n, uint8_t* pt) {
  if (n < 28) return false;
  size_t m = n - 28;
  uint8_t kE[32], kM[32], tag[32];
  deriveKeys(key, kE, kM);
  tagOf(kM, in, aad, aadLen, in + 12, m, tag);
  bool ok = equal(tag, in + 12 + m, 16);
  if (ok) keystreamXor(kE, in, in + 12, m, pt);
  wipe(kE, 32); wipe(kM, 32);
  return ok;
}

bool equal(const uint8_t* a, const uint8_t* b, size_t n) {
  uint8_t d = 0;
  for (size_t i = 0; i < n; i++) d |= a[i] ^ b[i];
  return d == 0;
}

void wipe(void* p, size_t n) {
  volatile uint8_t* v = (volatile uint8_t*)p;
  while (n--) *v++ = 0;
}

void toHex(const uint8_t* b, size_t n, char* out) {
  static const char* hx = "0123456789abcdef";
  for (size_t i = 0; i < n; i++) { out[2 * i] = hx[b[i] >> 4]; out[2 * i + 1] = hx[b[i] & 15]; }
  out[2 * n] = 0;
}

static int hv(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

bool fromHex(const char* s, uint8_t* out, size_t n) {
  if (!s || strlen(s) != 2 * n) return false;
  for (size_t i = 0; i < n; i++) {
    int a = hv(s[2 * i]), b = hv(s[2 * i + 1]);
    if (a < 0 || b < 0) return false;
    out[i] = (uint8_t)(a * 16 + b);
  }
  return true;
}

}  // namespace tgc
