// ----------------------------------------------------------- //
// C++ Header File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/19/2026
// Date Last Modified: 11/19/2026
// Copyright (c) 2001-2026 DataReel Software Development
// ----------------------------------------------------------- //
/*
This program is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version, with the additional terms in the
NOTICE file.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program. If not, see <https://www.gnu.org/licenses/>.

NOT FINANCIAL ADVICE: for data analysis only; see NOTICE.
*/
// SPDX-License-Identifier: GPL-3.0-or-later
// ----------------------------------------------------------- //
// cdp_auth.h: Coinbase Developer Platform (CDP) API keys and the JWT each Advanced Trade REST request carries
// (the coinbase-advanced-py jwt_generator's twin): header {alg, kid, nonce, typ}, claims {sub, iss "cdp", nbf,
// exp = nbf + 120, uri "GET api.coinbase.com/<path>"}. ES256 for an EC (P-256) PEM key, EdDSA for an Ed25519 key
// (bare base64 of 32 or 64 bytes, or the same in PEM lines). Signing uses OpenSSL.
//
// The trade key: COINBASE_TRADE_API_KEY + COINBASE_TRADE_API_SECRET from the environment only; automate/oca_keys.sh
// coinbase-trade loads them from the encrypted secrets database (EPDB, KMS unlock on AWS; personal 11/19: no plain-text key
// files). Key material is never printed, logged or put in an error message. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_APIS_CDP_AUTH_H__
#define __OCA_APIS_CDP_AUTH_H__

#include <openssl/bio.h>
#include <openssl/bn.h>
#include <openssl/ec.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rand.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdlib>
#include <ctime>
#include <fstream>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "key_source.h"
#include "nlohmann/json.hpp"

namespace oca {
namespace cdp {

struct KeyError : std::runtime_error { explicit KeyError(const std::string &m) : std::runtime_error(m) {} };

struct Key {
  std::string name, secret, source;    // source: where it came from (a path or "the environment"), safe to show
};

inline std::string b64url(const unsigned char *p, size_t n) {
  std::string out((n + 2) / 3 * 4 + 1, '\0');
  int len = EVP_EncodeBlock((unsigned char *)&out[0], p, (int)n);
  out.resize((size_t)len);
  while(!out.empty() && out.back() == '=') out.pop_back();
  for(auto &c : out) { if(c == '+') c = '-'; else if(c == '/') c = '_'; }
  return out;
}
inline std::string b64url(const std::string &s) { return b64url((const unsigned char *)s.data(), s.size()); }

// strict base64 (whitespace removed): false when it is not valid base64
inline bool b64decode(std::string text, std::vector<unsigned char> &out) {
  std::string t;
  for(char c : text) if(!isspace((unsigned char)c)) t += c;
  if(t.empty() || t.size() % 4) return false;
  for(char c : t) if(!(isalnum((unsigned char)c) || c == '+' || c == '/' || c == '=')) return false;
  out.assign(t.size() / 4 * 3, 0);
  int n = EVP_DecodeBlock(out.data(), (const unsigned char *)t.data(), (int)t.size());
  if(n < 0) return false;
  size_t pad = 0;
  if(t.size() >= 1 && t[t.size() - 1] == '=') pad++;
  if(t.size() >= 2 && t[t.size() - 2] == '=') pad++;
  out.resize((size_t)n - pad);
  return true;
}

// literal "\n" -> newline; an Ed25519 key wrapped in PEM lines -> its bare base64
inline std::string fix_newlines(std::string s) {
  size_t p;
  while((p = s.find("\\n")) != std::string::npos) s.replace(p, 2, "\n");
  size_t a = s.find_first_not_of(" \t\r\n");
  std::string text = a == std::string::npos ? "" : s.substr(a);
  if(text.rfind("-----BEGIN", 0) != 0) return s;
  static const std::regex armor("-----(BEGIN|END) [A-Z0-9 ]{1,40}-----");
  std::string body = std::regex_replace(text, armor, "");
  std::string bare;
  for(char c : body) if(!isspace((unsigned char)c)) bare += c;
  std::vector<unsigned char> raw;
  if(b64decode(bare, raw) && (raw.size() == 32 || raw.size() == 64)) return bare;
  return s;
}

inline std::string trim(const char *v) {
  std::string s = v ? v : "";
  size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
  return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

// Trading keys (12/10/2026 safeguards): OCA accepts the Coinbase trade key for the user's own account, from the
// encrypted secrets store only (drsecrets / EPDB; no plain key file), and the live switch (trade_settings.h) decides
// whether it is used at all. Make the key view + trade only, with transfers and withdrawals off.
// No owner record is needed (owner 12/10/2026: the owner exception record's code check is retired, the same key
// setup as OOA and OSA); the private and the public source behave the same.
const bool TRADE_KEYS_ACCEPTED = true;

// The trade key pair, checked and parsed (no policy check: cdp_jwt_test signs test keys): the environment first
// (automate/oca_keys.sh coinbase-trade from the node's secrets database), else OCA's encrypted key store (the
// coinbase-trade record, oca_keys set coinbase-trade; cpp/oca_keys/key_source.h live_key). Never a plain key file.
inline Key read_trade_key_env() {
  const bool from_env = !trim(getenv("COINBASE_TRADE_API_KEY")).empty() || !trim(getenv("COINBASE_TRADE_API_SECRET")).empty();
  std::string key = trim(oca::keys::live_key("COINBASE_TRADE_API_KEY").c_str()),
              secret = trim(oca::keys::live_key("COINBASE_TRADE_API_SECRET").c_str());
  if(key.empty() && secret.empty())
    throw KeyError("no Coinbase trade key: COINBASE_TRADE_API_KEY / COINBASE_TRADE_API_SECRET are not set (the secrets database "
                   "group coinbase-trade loaded by automate/oca_keys.sh coinbase-trade, or the keys store: oca_keys set coinbase-trade)");
  if(key.empty() || secret.empty()) throw KeyError("set both COINBASE_TRADE_API_KEY and COINBASE_TRADE_API_SECRET, or neither");
  // read once: out of this process's environment from here on, so no child it starts inherits the key (review 11/21 S9)
  unsetenv("COINBASE_TRADE_API_KEY");
  unsetenv("COINBASE_TRADE_API_SECRET");
  return {key, fix_newlines(secret), from_env ? "the environment (EPDB group coinbase-trade)" : "the keys store (coinbase-trade)"};
}

// The trade key for the trader: refused unless this build accepts trading keys (TRADE_KEYS_ACCEPTED)
inline Key load_trade_key() {
  const char *why = nullptr;
  if(!TRADE_KEYS_ACCEPTED)
    why = "trading keys are not accepted by this build of OCA (TRADE_KEYS_ACCEPTED in cpp/oca_apis/cdp_auth.h): "
          "it does research and virtual trading only";
  if(why) {
    unsetenv("COINBASE_TRADE_API_KEY");
    unsetenv("COINBASE_TRADE_API_SECRET");
    throw KeyError(why);
  }
  return read_trade_key_env();
}

struct PKey {
  EVP_PKEY *k = nullptr;
  bool ed = false;
  ~PKey() { if(k) EVP_PKEY_free(k); }
};

inline void load_private(const std::string &secret, PKey &pk) {
  size_t a = secret.find_first_not_of(" \t\r\n");
  if(a != std::string::npos && secret.compare(a, 10, "-----BEGIN") == 0) {
    BIO *bio = BIO_new_mem_buf(secret.data(), (int)secret.size());
    pk.k = PEM_read_bio_PrivateKey(bio, nullptr, nullptr, nullptr);
    BIO_free(bio);
    if(!pk.k) throw KeyError("the PEM private key cannot be read");
    int id = EVP_PKEY_get_base_id(pk.k);
    if(id == EVP_PKEY_ED25519) pk.ed = true;
    else if(id != EVP_PKEY_EC) throw KeyError("unsupported private key type: expected ECDSA (P-256) or Ed25519");
    return;
  }
  std::vector<unsigned char> raw;
  if(!b64decode(secret, raw)) throw KeyError("private key is neither PEM nor valid base64");
  if(raw.size() != 32 && raw.size() != 64) throw KeyError("Ed25519 raw key must decode to 32 or 64 bytes, got " + std::to_string(raw.size()));
  pk.k = EVP_PKEY_new_raw_private_key(EVP_PKEY_ED25519, nullptr, raw.data(), 32);
  OPENSSL_cleanse(raw.data(), raw.size());
  if(!pk.k) throw KeyError("the Ed25519 key cannot be loaded");
  pk.ed = true;
}

// the JWT for one request: uri = "GET api.coinbase.com/api/v3/brokerage/accounts" (no query)
inline std::string build_jwt(const Key &key, const std::string &uri, int64_t now = 0) {
  PKey pk;
  load_private(key.secret, pk);
  unsigned char nb[32];
  if(RAND_bytes(nb, sizeof(nb)) != 1) throw KeyError("no random bytes for the nonce");
  static const char *hx = "0123456789abcdef";
  std::string nonce;
  for(unsigned char c : nb) { nonce += hx[c >> 4]; nonce += hx[c & 15]; }
  if(!now) now = (int64_t)time(nullptr);
  nlohmann::ordered_json h, c;
  h["alg"] = pk.ed ? "EdDSA" : "ES256"; h["kid"] = key.name; h["nonce"] = nonce; h["typ"] = "JWT";
  c["sub"] = key.name; c["iss"] = "cdp"; c["nbf"] = now; c["exp"] = now + 120;
  if(!uri.empty()) c["uri"] = uri;
  std::string input = b64url(h.dump()) + "." + b64url(c.dump());
  EVP_MD_CTX *ctx = EVP_MD_CTX_new();
  if(!ctx) throw KeyError("no signing context");
  std::string sig;
  bool ok = EVP_DigestSignInit(ctx, nullptr, pk.ed ? nullptr : EVP_sha256(), nullptr, pk.k) == 1;
  size_t n = 0;
  ok = ok && EVP_DigestSign(ctx, nullptr, &n, (const unsigned char *)input.data(), input.size()) == 1;
  std::vector<unsigned char> buf(n);
  ok = ok && EVP_DigestSign(ctx, buf.data(), &n, (const unsigned char *)input.data(), input.size()) == 1;
  EVP_MD_CTX_free(ctx);
  if(!ok) throw KeyError("the request token cannot be signed with this key");
  buf.resize(n);
  if(pk.ed) sig = b64url(buf.data(), buf.size());
  else {        // DER (r, s) -> the JWS raw r || s, 32 bytes each
    const unsigned char *p = buf.data();
    ECDSA_SIG *es = d2i_ECDSA_SIG(nullptr, &p, (long)buf.size());
    if(!es) throw KeyError("bad ECDSA signature");
    const BIGNUM *r, *s;
    ECDSA_SIG_get0(es, &r, &s);
    unsigned char rs[64];
    BN_bn2binpad(r, rs, 32); BN_bn2binpad(s, rs + 32, 32);
    ECDSA_SIG_free(es);
    sig = b64url(rs, 64);
  }
  return input + "." + sig;
}

// None ("") when a request token can be signed with the key, else why not (no key material in it)
inline std::string key_problem(const Key &key) {
  try { build_jwt(key, "GET api.coinbase.com/api/v3/brokerage/key_permissions"); return ""; }
  catch(const std::exception &e) { return e.what(); }
}

}  // namespace cdp
}  // namespace oca

#endif  // __OCA_APIS_CDP_AUTH_H__
