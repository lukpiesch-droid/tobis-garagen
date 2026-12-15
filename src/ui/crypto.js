// Garage Tobi – Krypto im Browser (ohne WebCrypto, läuft auch über http://)
// SHA-256, HMAC, PBKDF2, X25519 (RFC 7748), seal/open (wie Firmware).
var TGC = (function () {
  "use strict";
  var K = new Int32Array([
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2]);
  var IV = [0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19];
  var W = new Int32Array(64);

  function compress(h, b, off) {
    var i, t1, t2;
    for (i = 0; i < 16; i++) W[i] = (b[off + 4 * i] << 24) | (b[off + 4 * i + 1] << 16) | (b[off + 4 * i + 2] << 8) | b[off + 4 * i + 3];
    for (i = 16; i < 64; i++) {
      var x = W[i - 15], y = W[i - 2];
      var s0 = ((x >>> 7) | (x << 25)) ^ ((x >>> 18) | (x << 14)) ^ (x >>> 3);
      var s1 = ((y >>> 17) | (y << 15)) ^ ((y >>> 19) | (y << 13)) ^ (y >>> 10);
      W[i] = (W[i - 16] + s0 + W[i - 7] + s1) | 0;
    }
    var a = h[0], bb = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
    for (i = 0; i < 64; i++) {
      t1 = (hh + (((e >>> 6) | (e << 26)) ^ ((e >>> 11) | (e << 21)) ^ ((e >>> 25) | (e << 7))) + ((e & f) ^ (~e & g)) + K[i] + W[i]) | 0;
      t2 = ((((a >>> 2) | (a << 30)) ^ ((a >>> 13) | (a << 19)) ^ ((a >>> 22) | (a << 10))) + ((a & bb) ^ (a & c) ^ (bb & c))) | 0;
      hh = g; g = f; f = e; e = (d + t1) | 0; d = c; c = bb; bb = a; a = (t1 + t2) | 0;
    }
    h[0] = (h[0] + a) | 0; h[1] = (h[1] + bb) | 0; h[2] = (h[2] + c) | 0; h[3] = (h[3] + d) | 0;
    h[4] = (h[4] + e) | 0; h[5] = (h[5] + f) | 0; h[6] = (h[6] + g) | 0; h[7] = (h[7] + hh) | 0;
  }
  function out32(h) {
    var o = new Uint8Array(32);
    for (var i = 0; i < 8; i++) { o[4 * i] = h[i] >>> 24; o[4 * i + 1] = h[i] >>> 16; o[4 * i + 2] = h[i] >>> 8; o[4 * i + 3] = h[i]; }
    return o;
  }
  // Hash über (prefix-Zustand, schon verarbeitete Bytes) + Daten
  function finishFrom(state, done, data) {
    var h = Int32Array.from(state), n = data.length, total = done + n;
    var full = n - (n % 64), i;
    for (i = 0; i < full; i += 64) compress(h, data, i);
    var rest = n - full, padLen = rest < 56 ? 64 : 128, p = new Uint8Array(padLen);
    p.set(data.subarray(full));
    p[rest] = 0x80;
    var bits = total * 8, hi = Math.floor(bits / 4294967296), lo = bits >>> 0;
    p[padLen - 8] = hi >>> 24; p[padLen - 7] = hi >>> 16; p[padLen - 6] = hi >>> 8; p[padLen - 5] = hi;
    p[padLen - 4] = lo >>> 24; p[padLen - 3] = lo >>> 16; p[padLen - 2] = lo >>> 8; p[padLen - 1] = lo;
    for (i = 0; i < padLen; i += 64) compress(h, p, i);
    return out32(h);
  }
  function sha256(data) { return finishFrom(IV, 0, data); }

  var enc = new TextEncoder();
  function utf8(s) { return typeof s === "string" ? enc.encode(s) : s; }
  function concat() {
    var n = 0, i, a = [];
    for (i = 0; i < arguments.length; i++) { a.push(utf8(arguments[i])); n += a[i].length; }
    var o = new Uint8Array(n), p = 0;
    for (i = 0; i < a.length; i++) { o.set(a[i], p); p += a[i].length; }
    return o;
  }
  function hmacStates(key) {
    key = utf8(key);
    if (key.length > 64) key = sha256(key);
    var k = new Uint8Array(64); k.set(key);
    var ip = new Uint8Array(64), op = new Uint8Array(64);
    for (var i = 0; i < 64; i++) { ip[i] = k[i] ^ 0x36; op[i] = k[i] ^ 0x5c; }
    var si = Int32Array.from(IV), so = Int32Array.from(IV);
    compress(si, ip, 0); compress(so, op, 0);
    return [si, so];
  }
  function hmac(key, msg) {
    var s = hmacStates(key);
    return finishFrom(s[1], 64, finishFrom(s[0], 64, utf8(msg)));
  }
  function pbkdf2(pass, salt, iter, len) {
    var s = hmacStates(pass), out = new Uint8Array(len), blocks = Math.ceil(len / 32);
    for (var b = 1; b <= blocks; b++) {
      var u = finishFrom(s[1], 64, finishFrom(s[0], 64, concat(utf8(salt), new Uint8Array([b >>> 24, b >>> 16, b >>> 8, b]))));
      var t = u.slice();
      for (var i = 1; i < iter; i++) {
        u = finishFrom(s[1], 64, finishFrom(s[0], 64, u));
        for (var j = 0; j < 32; j++) t[j] ^= u[j];
      }
      out.set(t.subarray(0, Math.min(32, len - (b - 1) * 32)), (b - 1) * 32);
    }
    return out;
  }

  // ---- X25519 (RFC 7748) mit BigInt ----
  var P = (1n << 255n) - 19n;
  function modp(a) { a %= P; return a < 0n ? a + P : a; }
  function powp(b, e) { var r = 1n; b = modp(b); while (e > 0n) { if (e & 1n) r = r * b % P; b = b * b % P; e >>= 1n; } return r; }
  function leToBig(b) { var r = 0n; for (var i = b.length - 1; i >= 0; i--) r = (r << 8n) | BigInt(b[i]); return r; }
  function bigToLe(x) { var o = new Uint8Array(32); for (var i = 0; i < 32; i++) { o[i] = Number(x & 255n); x >>= 8n; } return o; }
  function x25519(k, u) {
    var kk = k.slice(); kk[0] &= 248; kk[31] &= 127; kk[31] |= 64;
    var uu = u.slice(); uu[31] &= 127;
    var s = leToBig(kk), x1 = modp(leToBig(uu));
    var x2 = 1n, z2 = 0n, x3 = x1, z3 = 1n, sw = 0n, t, kt;
    for (var i = 254; i >= 0; i--) {
      kt = (s >> BigInt(i)) & 1n; sw ^= kt;
      if (sw) { t = x2; x2 = x3; x3 = t; t = z2; z2 = z3; z3 = t; }
      sw = kt;
      var A = x2 + z2, AA = A * A % P, B = x2 - z2 + P, BB = B * B % P, E = modp(AA - BB),
        C = x3 + z3, D = x3 - z3 + P, DA = D * A % P, CB = C * B % P;
      x3 = (DA + CB) % P; x3 = x3 * x3 % P;
      z3 = modp(DA - CB); z3 = z3 * z3 % P * x1 % P;
      x2 = AA * BB % P;
      z2 = E * ((AA + 121665n * E) % P) % P;
    }
    if (sw) { t = x2; x2 = x3; x3 = t; t = z2; z2 = z3; z3 = t; }
    return bigToLe(x2 * powp(z2, P - 2n) % P);
  }
  function rand(n) { var b = new Uint8Array(n); crypto.getRandomValues(b); return b; }
  function keypair() {
    var priv = rand(32); priv[0] &= 248; priv[31] &= 127; priv[31] |= 64;
    var base = new Uint8Array(32); base[0] = 9;
    return { priv: priv, pub: x25519(priv, base) };
  }

  // ---- seal/open (identisch zur Firmware) ----
  function ksXor(kE, nonce, data) {
    var o = new Uint8Array(data.length), blk = new Uint8Array(16); blk.set(nonce);
    for (var off = 0, i = 0; off < data.length; off += 32, i++) {
      blk[12] = i >>> 24; blk[13] = i >>> 16; blk[14] = i >>> 8; blk[15] = i;
      var ks = hmac(kE, blk);
      for (var j = 0; j < 32 && off + j < data.length; j++) o[off + j] = data[off + j] ^ ks[j];
    }
    return o;
  }
  function tagOf(kM, nonce, aad, ct) {
    var l = aad.length;
    return hmac(kM, concat(nonce, new Uint8Array([l >>> 24, l >>> 16, l >>> 8, l]), aad, ct)).subarray(0, 16);
  }
  function seal(key, pt, aad, nonce) {
    pt = utf8(pt); aad = utf8(aad || "");
    nonce = nonce || rand(12);
    var kE = hmac(key, "tg-enc"), kM = hmac(key, "tg-mac");
    var ct = ksXor(kE, nonce, pt);
    return concat(nonce, ct, tagOf(kM, nonce, aad, ct));
  }
  function open(key, box, aad) {
    aad = utf8(aad || "");
    if (box.length < 28) return null;
    var nonce = box.subarray(0, 12), ct = box.subarray(12, box.length - 16), tag = box.subarray(box.length - 16);
    var kE = hmac(key, "tg-enc"), kM = hmac(key, "tg-mac"), t = tagOf(kM, nonce, aad, ct), d = 0;
    for (var i = 0; i < 16; i++) d |= t[i] ^ tag[i];
    return d ? null : ksXor(kE, nonce, ct);
  }

  function hex(b) { var s = ""; for (var i = 0; i < b.length; i++) s += (b[i] < 16 ? "0" : "") + b[i].toString(16); return s; }
  function unhex(s) { var o = new Uint8Array(s.length >> 1); for (var i = 0; i < o.length; i++) o[i] = parseInt(s.substr(2 * i, 2), 16); return o; }

  return { sha256: sha256, hmac: hmac, pbkdf2: pbkdf2, x25519: x25519, keypair: keypair, seal: seal, open: open,
    hex: hex, unhex: unhex, utf8: utf8, concat: concat, rand: rand };
})();
if (typeof module !== "undefined") module.exports = TGC;
