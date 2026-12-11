// ----------------------------------------------------------- //
// C++ Header File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/18/2026
// Date Last Modified: 11/18/2026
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
// http.h: JSON over HTTPS for every OCA API (oca_public python/oca_apis/http.py's twin), on libcurl.
//
//   get_json(url, params, headers)   GET, parse JSON; retries 429 / 5xx / network errors with a growing wait
//   RateBudget(per_second, burst)    a token bucket per host: callers wait instead of being rate limited
//
// HttpError.kind is the class the traders and the virtual broker share: rate_limit (429), timeout, network,
// server (5xx), client (other 4xx), parse. Errors and logs name the host only, never the URL or a header.
// Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_HTTP_H__
#define __OCA_HTTP_H__

#include <curl/curl.h>

#include <chrono>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "nlohmann/json.hpp"

namespace oca {
namespace http {

const char *const USER_AGENT = "OCA/2 (Open Crypto Analysis)";

struct HttpError : std::runtime_error {
  std::string host, kind;
  long status = 0;
  HttpError(const std::string &h, const std::string &k, const std::string &detail, long st)
      : std::runtime_error(h + ": " + k + (detail.empty() ? "" : " (" + detail + ")")), host(h), kind(k), status(st) {}
};

using Params = std::vector<std::pair<std::string, std::string>>;
using Headers = std::vector<std::pair<std::string, std::string>>;

// The token bucket (thread safe)
class RateBudget {
public:
  RateBudget(double per_second, double burst = 0)
      : rate_(per_second), capacity_(burst > 0 ? burst : std::max(1.0, per_second)), tokens_(capacity_),
        last_(clock()) {}
  double take() {
    double wait = 0;
    {
      std::lock_guard<std::mutex> g(m_);
      double now = clock();
      tokens_ = std::min(capacity_, tokens_ + (now - last_) * rate_);
      last_ = now;
      if(tokens_ >= 1) { tokens_ -= 1; return 0; }
      wait = (1 - tokens_) / rate_;
      tokens_ = 0;
      last_ = now + wait;
    }
    std::this_thread::sleep_for(std::chrono::duration<double>(wait));
    return wait;
  }
private:
  static double clock() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
  }
  double rate_, capacity_, tokens_, last_;
  std::mutex m_;
};

// The shared budget of a host (made on first use)
inline RateBudget *budget(const std::string &host, double per_second, double burst = 0) {
  static std::mutex m;
  static std::map<std::string, std::unique_ptr<RateBudget>> budgets;
  std::lock_guard<std::mutex> g(m);
  auto &b = budgets[host];
  if(!b) b.reset(new RateBudget(per_second, burst));
  return b.get();
}

// urllib.parse.urlencode (quote_plus of each key and value)
inline std::string quote_plus(const std::string &s) {
  static const char *hex = "0123456789ABCDEF";
  std::string o;
  for(unsigned char c : s) {
    if(isalnum(c) || c == '_' || c == '.' || c == '-' || c == '~') o += (char)c;
    else if(c == ' ') o += '+';
    else { o += '%'; o += hex[c >> 4]; o += hex[c & 15]; }
  }
  return o;
}
inline std::string urlencode(const Params &p) {
  std::string o;
  for(size_t i = 0; i < p.size(); i++) o += (i ? "&" : "") + quote_plus(p[i].first) + "=" + quote_plus(p[i].second);
  return o;
}

inline std::string host_of(const std::string &url) {
  size_t a = url.find("://");
  a = a == std::string::npos ? 0 : a + 3;
  size_t b = url.find_first_of("/?", a);
  return url.substr(a, b == std::string::npos ? std::string::npos : b - a);
}

static size_t curl_sink(char *p, size_t s, size_t n, void *u) {
  ((std::string *)u)->append(p, s * n);
  return s * n;
}

// The reusable easy handle of this thread (performance review 12/04): curl_easy_reset() clears the options but keeps
// the open connections, the DNS cache and the TLS sessions, so the next GET to the same host skips the DNS lookup, the
// TCP connect and the TLS handshake (a market_follow pass made ~240 GETs, each with its own lookup and handshake).
// OCA_HTTP_FRESH=1 goes back to one new handle per request. The body a caller gets is the same either way.
struct CurlHandle {
  CURL *c = nullptr;
  ~CurlHandle() { if(c) curl_easy_cleanup(c); }
};
inline bool http_fresh() {
  static const bool fresh = getenv("OCA_HTTP_FRESH") && std::string(getenv("OCA_HTTP_FRESH")) == "1";
  return fresh;
}
inline CURL *thread_handle() {
  thread_local CurlHandle h;
  if(!h.c) h.c = curl_easy_init();
  else curl_easy_reset(h.c);
  return h.c;
}

// One GET: (HTTP status, body); kind is set for a transport failure
inline long curl_get(const std::string &url, const Headers &headers, long timeout_s, std::string &body, std::string &kind) {
  static bool inited = (curl_global_init(CURL_GLOBAL_DEFAULT), true);
  (void)inited;
  const bool fresh = http_fresh();
  CURL *c = fresh ? curl_easy_init() : thread_handle();
  if(!c) { kind = "network"; return 0; }
  struct curl_slist *hl = nullptr;
  bool accept = false;
  for(auto &h : headers) { std::string k = h.first; for(auto &ch : k) ch = (char)tolower((unsigned char)ch); if(k == "accept") accept = true; }
  if(!accept) hl = curl_slist_append(hl, "Accept: application/json");
  for(auto &h : headers) hl = curl_slist_append(hl, (h.first + ": " + h.second).c_str());
  curl_easy_setopt(c, CURLOPT_URL, url.c_str());
  curl_easy_setopt(c, CURLOPT_HTTPHEADER, hl);
  curl_easy_setopt(c, CURLOPT_USERAGENT, USER_AGENT);
  curl_easy_setopt(c, CURLOPT_TIMEOUT, timeout_s);
  curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
  // IPv4 unless OCA_HTTP_IPV6=1: on primary-host every AAAA lookup waits 5 s for its timeout (11/18), which made a
  // 30 day candle fetch take minutes; the vendors all answer on IPv4
  static const bool v6 = getenv("OCA_HTTP_IPV6") && std::string(getenv("OCA_HTTP_IPV6")) == "1";
  if(!v6) curl_easy_setopt(c, CURLOPT_IPRESOLVE, CURL_IPRESOLVE_V4);
  // gzip / deflate / br as libcurl offers them, decoded before the body reaches us (the products list is 1.1 MB plain,
  // 68 KB gzip); a JSON body is byte for byte the same
  curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");
  curl_easy_setopt(c, CURLOPT_TCP_KEEPALIVE, 1L);
  curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, curl_sink);
  curl_easy_setopt(c, CURLOPT_WRITEDATA, &body);
  CURLcode rc = curl_easy_perform(c);
  long status = 0;
  if(rc == CURLE_OK) curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
  else kind = rc == CURLE_OPERATION_TIMEDOUT ? "timeout" : "network";
  curl_slist_free_all(hl);
  curl_easy_setopt(c, CURLOPT_HTTPHEADER, nullptr);   // the list is freed: the kept handle must not point at it
  curl_easy_setopt(c, CURLOPT_WRITEDATA, nullptr);
  if(fresh) curl_easy_cleanup(c);
  return status;
}

// The transport a provider uses (tests give a fake one): url (with its query), headers -> parsed JSON
using Getter = std::function<nlohmann::json(const std::string &url, const Params &params, const Headers &headers)>;

// GET and return the body once it is valid JSON (so a caller parses it keeping the key order)
inline std::string get_body(const std::string &base_url, const Params &params = {}, const Headers &headers = {},
                            RateBudget *rate = nullptr, long timeout_s = 20, int retries = 2, double retry_wait = 2.0) {
  std::string url = base_url;
  if(!params.empty()) url += (url.find('?') == std::string::npos ? "?" : "&") + urlencode(params);
  std::string host = host_of(url), kind = "network";
  long status = 0;
  for(int attempt = 0; attempt <= retries; attempt++) {
    if(rate) rate->take();
    std::string body, tkind;
    status = curl_get(url, headers, timeout_s, body, tkind);
    if(tkind.empty()) {
      if(status >= 200 && status < 300) {
        if(nlohmann::json::accept(body)) return body;
        kind = "parse";
        break;
      }
      kind = status == 429 ? "rate_limit" : status >= 500 ? "server" : "client";
      if(kind == "client") break;
    } else {
      kind = tkind;
      status = 0;
    }
    if(attempt < retries)
      std::this_thread::sleep_for(std::chrono::duration<double>(retry_wait * (1 << attempt)));
  }
  throw HttpError(host, kind, status ? "HTTP " + std::to_string(status) : "", status);
}

// One GET of any body (RSS, Atom, JSON): no retries, a non-2xx answer is an HttpError (urllib's urlopen)
inline std::string get_raw(const std::string &url, const Headers &headers = {}, RateBudget *rate = nullptr, long timeout_s = 20) {
  if(rate) rate->take();
  std::string body, kind;
  long status = curl_get(url, headers, timeout_s, body, kind);
  if(!kind.empty()) throw HttpError(host_of(url), kind, "", 0);
  if(status < 200 || status >= 300)
    throw HttpError(host_of(url), status == 429 ? "rate_limit" : status >= 500 ? "server" : "client", "HTTP " + std::to_string(status), status);
  return body;
}

inline nlohmann::json get_json(const std::string &base_url, const Params &params = {}, const Headers &headers = {},
                               RateBudget *rate = nullptr) {
  return nlohmann::json::parse(get_body(base_url, params, headers, rate));
}

inline Getter default_getter(RateBudget *rate) {
  return [rate](const std::string &url, const Params &p, const Headers &h) { return get_json(url, p, h, rate); };
}

}  // namespace http
}  // namespace oca

#endif  // __OCA_HTTP_H__
