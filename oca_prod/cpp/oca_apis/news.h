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
// news.h: the crypto news API stack (owner 11/19: "In OCA we need crypt news"; oca_public python/oca_apis/news's
// twin, the same names): each source is a provider returning NEWS_ITEM rows (headline and link only), named by the
// settings key news_api, a rate budget per host (0.5 a second, burst 2), keys from the environment or key files;
// NewsData reads them all and reports each provider's status.
//
//   NEWS_ITEM   id, source, kind (news | status | regulatory), time (UTC ISO Z or ''), title, url, coins (the
//               source's own coin tags, upper case), extra ({impact, components} for status items, else {})
//   providers   RSS: coindesk cointelegraph decrypt theblock cryptoslate blockworks dlnews beincrypto bitcoinmagazine;
//               Statuspage incidents: coinbase_status kraken_status; SEC press releases naming crypto: sec_crypto;
//               keyed: cryptopanic (CRYPTOPANIC_API_KEY / key file), cryptocompare (CRYPTOCOMPARE_API_KEY / key file)
//
// XML with expat in ElementTree's shape (an element's text = the character data before its first child; names as
// {uri}local). Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_APIS_NEWS_H__
#define __OCA_APIS_NEWS_H__

#include <expat.h>
#include <openssl/sha.h>
#include <sys/stat.h>

#include <chrono>
#include <cmath>
#include <ctime>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <regex>
#include <string>
#include <vector>

#include "http.h"
#include "key_source.h"
#include "nlohmann/json.hpp"
#include "oca_clock.h"
#include "py_fmt.h"
#include "pyobj.h"

namespace oca {
namespace news {

using py::Obj;
using ojson = nlohmann::ordered_json;

struct NotConfigured : std::runtime_error { explicit NotConfigured(const std::string &m) : std::runtime_error(m) {} };

// ---- the NEWS_ITEM row ----
inline Obj item(const std::string &id, const std::string &source, const std::string &kind, const std::string &time,
                const std::string &title, const std::string &url, const std::vector<std::string> &coins = {}, const Obj &extra = Obj::new_dict()) {
  Obj o = Obj::new_dict();
  o.set("id", Obj::str(id)); o.set("source", Obj::str(source)); o.set("kind", Obj::str(kind)); o.set("time", Obj::str(time));
  o.set("title", Obj::str(title)); o.set("url", Obj::str(url));
  Obj c = Obj::new_list();
  for(auto &x : coins) c.push(Obj::str(x));
  o.set("coins", c);
  o.set("extra", extra.kind == Obj::DICT ? extra : Obj::new_dict());
  return o;
}

// str.strip(): ASCII whitespace and the Unicode spaces (U+0085, U+00A0, U+1680, U+2000-200A, U+2028/9, U+202F, U+205F,
// U+3000) at either end, in UTF-8
inline size_t uspace_at(const std::string &s, size_t i) {      // its byte length when a space starts at i, else 0
  unsigned char c = (unsigned char)s[i];
  if(c == ' ' || (c >= 9 && c <= 13) || (c >= 0x1c && c <= 0x1f)) return 1;
  if(c == 0xC2 && i + 1 < s.size() && ((unsigned char)s[i + 1] == 0x85 || (unsigned char)s[i + 1] == 0xA0)) return 2;
  if(i + 2 < s.size()) {
    unsigned char a = (unsigned char)s[i + 1], b = (unsigned char)s[i + 2];
    if(c == 0xE1 && a == 0x9A && b == 0x80) return 3;
    if(c == 0xE2 && a == 0x80 && ((b >= 0x80 && b <= 0x8A) || b == 0xA8 || b == 0xA9 || b == 0xAF)) return 3;
    if(c == 0xE2 && a == 0x81 && b == 0x9F) return 3;
    if(c == 0xE3 && a == 0x80 && b == 0x80) return 3;
  }
  return 0;
}
inline std::string strip(const std::string &s) {
  size_t a = 0, b = s.size();
  while(a < b) { size_t n = uspace_at(s, a); if(!n) break; a += n; }
  while(b > a) {
    size_t k = b - 1;
    while(k > a && ((unsigned char)s[k] & 0xC0) == 0x80) k--;      // the start of the last character
    size_t n = uspace_at(s, k);
    if(!n || k + n != b) break;
    b = k;
  }
  return s.substr(a, b - a);
}

inline std::string url_id(const std::string &url) {
  unsigned char d[SHA_DIGEST_LENGTH];
  SHA1((const unsigned char *)url.data(), url.size(), d);
  char hex[41];
  for(int i = 0; i < 20; i++) snprintf(hex + 2 * i, 3, "%02x", d[i]);
  return std::string(hex, 16);
}

// ---- dates: email.utils.parsedate_to_datetime, else datetime.fromisoformat; -> UTC ISO Z ('' when unreadable) ----
inline std::string iso_utc(int64_t t) {
  int64_t days = clock::floor_div(t, 86400), sod = t - days * 86400;
  int y; unsigned m, d;
  clock::civil_from_days(days, y, m, d);
  char b[32];
  snprintf(b, sizeof(b), "%04d-%02u-%02uT%02d:%02d:%02dZ", y, m, d, (int)(sod / 3600), (int)(sod % 3600 / 60), (int)(sod % 60));
  return b;
}

inline bool rfc2822(const std::string &text, int64_t &out) {
  static const char *months[12] = {"jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec"};
  std::vector<std::string> tok;
  std::string cur;
  for(char c : text) {
    if(c == ' ' || c == '\t' || c == '\n' || c == '\r') { if(!cur.empty()) tok.push_back(cur), cur.clear(); }
    else cur += c;
  }
  if(!cur.empty()) tok.push_back(cur);
  if(tok.empty()) return false;
  // a leading weekday ("Tue," or "Tue")
  std::string w = tok[0];
  for(auto &c : w) c = (char)tolower((unsigned char)c);
  if(w.size() >= 3 && !isdigit((unsigned char)w[0])) {
    bool month = false;
    for(auto m : months) if(w.compare(0, 3, m) == 0) month = true;
    if(!month) tok.erase(tok.begin());
  }
  if(tok.size() < 4) return false;
  std::string sd = tok[0], sm = tok[1];
  for(auto &c : sm) c = (char)tolower((unsigned char)c);
  int mon = -1;
  for(int i = 0; i < 12; i++) if(sm.compare(0, 3, months[i]) == 0) mon = i + 1;
  if(mon < 0) {   // "18 Nov" or "Nov 18"
    std::swap(sd, sm);
    for(auto &c : sm) c = (char)tolower((unsigned char)c);
    for(int i = 0; i < 12; i++) if(sm.compare(0, 3, months[i]) == 0) mon = i + 1;
    if(mon < 0) return false;
  }
  if(!sd.empty() && sd.back() == ',') sd.pop_back();
  char *e;
  long day = strtol(sd.c_str(), &e, 10);
  if(*e || day < 1 || day > 31) return false;
  std::string sy = tok[2], st = tok[3];
  if(!sy.empty() && sy.back() == ',') sy.pop_back();
  if(sy.find(':') != std::string::npos) std::swap(sy, st);
  long year = strtol(sy.c_str(), &e, 10);
  if(*e) return false;
  if(sy.size() <= 2) year += year > 68 ? 1900 : 2000;
  else if(sy.size() == 3) year += 1900;
  int hh = 0, mm = 0, ss = 0;
  if(sscanf(st.c_str(), "%d:%d:%d", &hh, &mm, &ss) < 2) return false;
  if(hh > 23 || mm > 59 || ss > 61) return false;
  long off = 0;
  bool known = true;
  if(tok.size() > 4) {
    std::string z = tok[4];
    std::string zu = z;
    for(auto &c : zu) c = (char)toupper((unsigned char)c);
    static const std::map<std::string, int> names = {{"UT", 0}, {"UTC", 0}, {"GMT", 0}, {"Z", 0}, {"AST", -400}, {"ADT", -300},
                                                    {"EST", -500}, {"EDT", -400}, {"CST", -600}, {"CDT", -500}, {"MST", -700},
                                                    {"MDT", -600}, {"PST", -800}, {"PDT", -700}};
    auto it = names.find(zu);
    if(it != names.end()) off = it->second;
    else if((z[0] == '+' || z[0] == '-') && z.size() >= 5 && isdigit((unsigned char)z[1])) {
      long v = strtol(z.c_str() + 1, nullptr, 10);
      if(z == "-0000") known = false;
      off = z[0] == '-' ? -v : v;
    } else known = false;
  } else known = false;
  (void)known;   // a naive time is read as UTC (iso() does that)
  long offs = (off / 100) * 3600 + (off % 100) * 60;
  out = clock::days_from_civil((int)year, (unsigned)mon, (unsigned)day) * 86400 + hh * 3600 + mm * 60 + ss - offs;
  return true;
}

inline bool fromiso(std::string s, int64_t &out) {
  s = strip(s);
  for(auto &c : s) if(c == 'Z' && &c == &s.back()) {}
  if(!s.empty() && (s.back() == 'Z' || s.back() == 'z')) s = s.substr(0, s.size() - 1) + "+00:00";
  int y, mo, d, hh = 0, mm = 0, ss = 0;
  if(s.size() < 10 || sscanf(s.c_str(), "%4d-%2d-%2d", &y, &mo, &d) != 3 || s[4] != '-' || s[7] != '-') return false;
  if(mo < 1 || mo > 12 || d < 1 || d > 31) return false;
  long off = 0;
  size_t p = 10;
  if(p < s.size()) {
    if(s[p] != 'T' && s[p] != ' ') return false;
    p++;
    if(sscanf(s.c_str() + p, "%2d:%2d", &hh, &mm) != 2) return false;
    p += 5;
    if(p < s.size() && s[p] == ':') { if(sscanf(s.c_str() + p + 1, "%2d", &ss) != 1) return false; p += 3; }
    if(p < s.size() && (s[p] == '.' || s[p] == ',')) { p++; while(p < s.size() && isdigit((unsigned char)s[p])) p++; }
    if(p < s.size()) {
      if(s[p] != '+' && s[p] != '-') return false;
      int oh = 0, om = 0;
      if(sscanf(s.c_str() + p + 1, "%2d:%2d", &oh, &om) < 1 && sscanf(s.c_str() + p + 1, "%2d%2d", &oh, &om) < 1) return false;
      off = (oh * 3600 + om * 60) * (s[p] == '-' ? -1 : 1);
    }
  }
  if(hh > 23 || mm > 59 || ss > 59) return false;
  out = clock::days_from_civil(y, (unsigned)mo, (unsigned)d) * 86400 + hh * 3600 + mm * 60 + ss - off;
  return true;
}

inline std::string parse_date_iso(const std::string &text) {
  if(text.empty()) return "";
  int64_t t;
  if(rfc2822(text, t)) return iso_utc(t);
  if(fromiso(text, t)) return iso_utc(t);
  return "";
}

// ---- XML in ElementTree's shape ----
struct Node {
  std::string tag;                                      // {uri}local, or local without a namespace
  std::map<std::string, std::string> attrs;
  std::string text;
  bool has_child = false;
  std::vector<std::unique_ptr<Node>> children;
  const Node *find(const std::string &t) const { for(auto &c : children) if(c->tag == t) return c.get(); return nullptr; }
  bool findtext(const std::string &t, std::string &out) const { const Node *n = find(t); if(!n) return false; out = n->text; return true; }
  void iter(const std::string &t, std::vector<const Node *> &out) const {
    if(tag == t) out.push_back(this);
    for(auto &c : children) c->iter(t, out);
  }
};

struct XmlError : std::runtime_error { explicit XmlError(const std::string &m) : std::runtime_error(m) {} };

inline std::unique_ptr<Node> parse_xml(const std::string &body) {
  // a feed is untrusted input (release review 12/09): at most 16 MB and 256 elements deep (iter() and the Node
  // destructor recurse, so a hostile feed nested a million deep would overflow the stack); expat expands no external
  // entity and limits entity amplification itself
  static const size_t MAX_BODY = 16u << 20, MAX_DEPTH = 256;
  if(body.size() > MAX_BODY) throw XmlError("feed over 16 MB");
  struct B { std::unique_ptr<Node> root; std::vector<Node *> stack; XML_Parser parser = nullptr; bool too_deep = false; };
  B b;
  XML_Parser p = XML_ParserCreateNS(nullptr, '}');
  if(!p) throw XmlError("out of memory");
  b.parser = p;
  XML_SetUserData(p, &b);
  auto tagname = [](const char *n) { std::string s(n); size_t k = s.find('}'); return k == std::string::npos ? s : "{" + s; };
  XML_SetElementHandler(p,
      [](void *ud, const char *name, const char **atts) {
        B *bb = (B *)ud;
        if(bb->stack.size() >= MAX_DEPTH) { bb->too_deep = true; XML_StopParser(bb->parser, XML_FALSE); return; }
        auto n = std::make_unique<Node>();
        std::string s(name);
        size_t k = s.find('}');
        n->tag = k == std::string::npos ? s : "{" + s;
        for(int i = 0; atts[i]; i += 2) {
          std::string a(atts[i]);
          size_t j = a.find('}');
          n->attrs[j == std::string::npos ? a : "{" + a] = atts[i + 1];
        }
        Node *raw = n.get();
        if(bb->stack.empty()) bb->root = std::move(n);
        else { bb->stack.back()->has_child = true; bb->stack.back()->children.push_back(std::move(n)); }
        bb->stack.push_back(raw);
      },
      [](void *ud, const char *) { B *bb = (B *)ud; if(!bb->stack.empty()) bb->stack.pop_back(); });
  XML_SetCharacterDataHandler(p, [](void *ud, const char *s, int len) {
    B *bb = (B *)ud;
    if(bb->stack.empty()) return;
    Node *n = bb->stack.back();
    if(!n->has_child) n->text.append(s, (size_t)len);
  });
  (void)tagname;
  if(XML_Parse(p, body.data(), (int)body.size(), 1) == XML_STATUS_ERROR) {
    std::string m = b.too_deep ? std::string("nested over 256 elements") : std::string(XML_ErrorString(XML_GetErrorCode(p))) + ": line " + std::to_string(XML_GetCurrentLineNumber(p)) +
                    ", column " + std::to_string(XML_GetCurrentColumnNumber(p));
    XML_ParserFree(p);
    throw XmlError(m);
  }
  XML_ParserFree(p);
  if(!b.root) throw XmlError("no element found");
  return std::move(b.root);
}

// ---- feeds.py ----
inline std::vector<Obj> parse_rss(const std::string &body, const std::string &source, const std::string &kind = "news") {
  auto root = parse_xml(body);
  std::vector<Obj> out;
  static const std::string atom = "{http://www.w3.org/2005/Atom}", dc = "{http://purl.org/dc/elements/1.1/}";
  std::vector<const Node *> items;
  root->iter("item", items);
  for(auto *it : items) {
    std::string title, link, d;
    it->findtext("title", title); it->findtext("link", link);
    title = strip(title); link = strip(link);
    if(!it->findtext("pubDate", d) || d.empty()) { d.clear(); it->findtext(dc + "date", d); }
    if(!title.empty() && !link.empty()) out.push_back(item(url_id(link), source, kind, parse_date_iso(d), title, link));
  }
  std::vector<const Node *> entries;
  root->iter(atom + "entry", entries);
  for(auto *it : entries) {
    std::string title, d;
    it->findtext(atom + "title", title);
    title = strip(title);
    const Node *el = it->find(atom + "link");
    std::string link;
    if(el) { auto h = el->attrs.find("href"); if(h != el->attrs.end()) link = h->second; }
    if(!it->findtext(atom + "published", d) || d.empty()) { d.clear(); it->findtext(atom + "updated", d); }
    if(!title.empty() && !link.empty()) out.push_back(item(url_id(link), source, kind, parse_date_iso(d), title, link));
  }
  return out;
}

inline std::string pystr(const ojson &v) {   // '%s' % value of a JSON value
  if(v.is_null()) return "None";
  if(v.is_string()) return v.get<std::string>();
  if(v.is_boolean()) return v.get<bool>() ? "True" : "False";
  if(v.is_number_integer()) return std::to_string(v.get<long long>());
  if(v.is_number_float()) return py::repr(v.get<double>());
  return v.dump();
}
inline std::string jstr(const ojson &o, const char *k) {   // (x.get(k) or '') for a string
  if(!o.is_object() || !o.contains(k) || o[k].is_null()) return "";
  return o[k].is_string() ? o[k].get<std::string>() : pystr(o[k]);
}

inline std::vector<Obj> parse_statuspage(const std::string &body, const std::string &source, const std::string &kind = "status") {
  ojson doc = ojson::parse(body);
  std::vector<Obj> out;
  if(!doc.is_object() || !doc.contains("incidents") || !doc["incidents"].is_array()) return out;
  for(auto &inc : doc["incidents"]) {
    std::string when = jstr(inc, "updated_at");
    if(when.empty()) when = jstr(inc, "created_at");
    std::string status = inc.contains("status") ? pystr(inc["status"]) : "";
    Obj extra = Obj::new_dict();
    extra.set("impact", Obj::str(inc.contains("impact") ? pystr(inc["impact"]) : ""));
    Obj comps = Obj::new_list();
    if(inc.contains("components") && inc["components"].is_array())
      for(auto &c : inc["components"]) comps.push(Obj::str(c.contains("name") ? pystr(c["name"]) : ""));
    extra.set("components", comps);
    out.push_back(item("inc-" + (inc.contains("id") ? pystr(inc["id"]) : "None") + "-" + (inc.contains("status") ? status : "None"), source, kind,
                       parse_date_iso(when), strip(jstr(inc, "name")) + ": " + status, jstr(inc, "shortlink"), {}, extra));
  }
  return out;
}

// ---- keys (oca_apis.keys.load_token): <API>_API_KEY from the environment (automate/oca_keys.sh loads it from the
// encrypted secrets database), else OCA's encrypted key store (oca_keys set <api>); personal 11/19: no plain-text key
// files ----
inline std::string upper(std::string s) { for(auto &c : s) c = (char)toupper((unsigned char)c); return s; }
inline std::string load_token(const std::string &api, const ojson & = ojson::object()) {
  return strip(oca::keys::secret(upper(api) + "_API_KEY"));
}

// ---- providers.py ----
inline const std::vector<std::pair<std::string, std::string>> &RSS() {
  static const std::vector<std::pair<std::string, std::string>> v{
      {"coindesk", "https://www.coindesk.com/arc/outboundfeeds/rss/"}, {"cointelegraph", "https://cointelegraph.com/rss"},
      {"decrypt", "https://decrypt.co/feed"}, {"theblock", "https://www.theblock.co/rss.xml"},
      {"cryptoslate", "https://cryptoslate.com/feed/"}, {"blockworks", "https://blockworks.co/feed"},
      {"dlnews", "https://www.dlnews.com/arc/outboundfeeds/rss/"}, {"beincrypto", "https://beincrypto.com/feed/"},
      {"bitcoinmagazine", "https://bitcoinmagazine.com/.rss/full/"}};
  return v;
}
inline const std::vector<std::pair<std::string, std::string>> &STATUS() {
  static const std::vector<std::pair<std::string, std::string>> v{
      {"coinbase_status", "https://status.coinbase.com/api/v2/incidents.json"},
      {"kraken_status", "https://status.kraken.com/api/v2/incidents.json"}};
  return v;
}
static const char *SEC_URL = "https://www.sec.gov/news/pressreleases.rss";
inline const std::vector<std::string> &NAMES() {
  static std::vector<std::string> v;
  if(v.empty()) {
    for(auto &x : RSS()) v.push_back(x.first);
    for(auto &x : STATUS()) v.push_back(x.first);
    v.push_back("sec_crypto"); v.push_back("cryptopanic"); v.push_back("cryptocompare");
  }
  return v;
}
// SEC press releases that name crypto (re.IGNORECASE; \w is Unicode in Python, ASCII-or-not words here)
inline bool sec_crypto(const std::string &title) {
  static const std::regex re(R"(\b(crypto\w*|digital asset\w*|token\w*|bitcoin|ether(eum)?|blockchain|stablecoin\w*|defi|nft\w*)\b)",
                             std::regex::icase | std::regex::ECMAScript);
  return std::regex_search(title, re);
}

// The transport: (url, headers) -> body (tests give recorded bodies)
using Get = std::function<std::string(const std::string &url, const http::Headers &headers)>;
inline Get default_get() {
  return [](const std::string &url, const http::Headers &extra) {
    http::Headers h{{"Accept", "application/rss+xml, application/xml, application/json"}};
    for(auto &x : extra) h.push_back(x);
    return http::get_raw(url, h, http::budget(http::host_of(url), 0.5, 2));
  };
}

struct Provider {
  std::string name, kind = "news", url;
  bool needs_key = false;
  std::string key;
  Get get;
  std::vector<Obj> items() const {
    if(kind == "status") return parse_statuspage(get(url, {}), name);
    if(name == "sec_crypto") {
      std::vector<Obj> out;
      for(auto &r : parse_rss(get(SEC_URL, {}), name, kind)) if(sec_crypto(r.get("title")->text())) out.push_back(r);
      return out;
    }
    if(name == "cryptopanic") {
      if(key.empty()) throw NotConfigured("cryptopanic: no key (CRYPTOPANIC_API_KEY, EPDB group crypto-news)");
      ojson doc = ojson::parse(get("https://cryptopanic.com/api/developer/v2/posts/?" + http::urlencode({{"auth_token", key}, {"public", "true"}}), {}));
      std::vector<Obj> out;
      if(doc.contains("results") && doc["results"].is_array())
        for(auto &p : doc["results"]) {
          std::string u = jstr(p, "original_url");
          if(u.empty()) u = jstr(p, "url");
          std::vector<std::string> coins;
          const ojson *list = nullptr;
          if(p.contains("instruments") && p["instruments"].is_array() && !p["instruments"].empty()) list = &p["instruments"];
          else if(p.contains("currencies") && p["currencies"].is_array()) list = &p["currencies"];
          if(list) for(auto &c : *list) { std::string code = upper(jstr(c, "code")); if(!code.empty()) coins.push_back(code); }
          out.push_back(item("cp-" + (p.contains("id") ? pystr(p["id"]) : "None"), name, "news", parse_date_iso(jstr(p, "published_at")),
                             strip(jstr(p, "title")), u, coins));
        }
      return out;
    }
    if(name == "cryptocompare") {
      if(key.empty()) throw NotConfigured("cryptocompare: no key (CRYPTOCOMPARE_API_KEY, EPDB group crypto-news)");
      ojson doc = ojson::parse(get("https://min-api.cryptocompare.com/data/v2/news/?lang=EN", {{"authorization", "Apikey " + key}}));
      std::vector<Obj> out;
      if(doc.contains("Data") && doc["Data"].is_array())
        for(auto &d : doc["Data"]) {
          std::vector<std::string> coins;
          std::string cats = jstr(d, "categories"), c;
          std::stringstream ss(cats);
          while(std::getline(ss, c, '|')) {
            std::string u = upper(strip(c));
            bool alnum = !u.empty();
            for(char ch : u) if(!isalnum((unsigned char)ch)) alnum = false;
            if(alnum && u.size() <= 10) coins.push_back(u);
          }
          std::string when;
          if(d.contains("published_on") && !d["published_on"].is_null() && d["published_on"] != 0) when = iso_utc(std::stoll(pystr(d["published_on"])));
          out.push_back(item("cc-" + (d.contains("id") ? pystr(d["id"]) : "None"), name, "news", when, strip(jstr(d, "title")), jstr(d, "url"), coins));
        }
      return out;
    }
    return parse_rss(get(url, {}), name, kind);
  }
};

inline Provider build(const std::string &name, const ojson &settings = ojson::object(), Get get = nullptr) {
  Provider p;
  p.name = name;
  p.get = get ? get : default_get();
  for(auto &x : RSS()) if(x.first == name) { p.url = x.second; return p; }
  for(auto &x : STATUS()) if(x.first == name) { p.url = x.second; p.kind = "status"; return p; }
  if(name == "sec_crypto") { p.kind = "regulatory"; p.url = SEC_URL; return p; }
  if(name == "cryptopanic" || name == "cryptocompare") { p.needs_key = true; p.key = load_token(name, settings); return p; }
  throw std::runtime_error("unknown news provider '" + name + "'");
}

// ---- registry.py: NewsData ----
struct NewsData {
  std::vector<Provider> providers;
  explicit NewsData(const ojson &settings = ojson::object(), Get get = nullptr) {
    std::vector<std::string> names;
    if(settings.is_object() && settings.contains("news_api") && settings["news_api"].is_array() && !settings["news_api"].empty())
      for(auto &n : settings["news_api"]) names.push_back(n.get<std::string>());
    else names = NAMES();
    std::string bad;
    for(auto &n : names) if(std::find(NAMES().begin(), NAMES().end(), n) == NAMES().end()) bad += (bad.empty() ? "" : ", ") + n;
    if(!bad.empty()) throw std::runtime_error("news_api: unknown providers " + bad);
    for(auto &n : names) providers.push_back(build(n, settings, get));
  }
  // (items, status rows {name, kind, ok, items, error, seconds})
  std::vector<Obj> fetch(std::vector<Obj> &status) const {
    std::vector<Obj> items;
    status.clear();
    for(auto &p : providers) {
      auto t0 = std::chrono::steady_clock::now();
      auto secs = [&]() { return py::round(std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(), 2); };
      Obj st = Obj::new_dict();
      st.set("name", Obj::str(p.name)); st.set("kind", Obj::str(p.kind));
      try {
        std::vector<Obj> got = p.items();
        st.set("ok", Obj::boolean(true)); st.set("items", Obj::integer((long long)got.size())); st.set("error", Obj::str(""));
        st.set("seconds", Obj::number(secs()));
        items.insert(items.end(), got.begin(), got.end());
      } catch(const NotConfigured &e) {
        st.set("ok", Obj::boolean(false)); st.set("items", Obj::integer(0)); st.set("error", Obj::str(std::string("not configured: ") + e.what()));
        st.set("seconds", Obj::number(0.0));
      } catch(const std::exception &e) {
        std::string m = e.what();
        st.set("ok", Obj::boolean(false)); st.set("items", Obj::integer(0)); st.set("error", Obj::str(m.substr(0, 200)));
        st.set("seconds", Obj::number(secs()));
      }
      status.push_back(st);
    }
    return items;
  }
};

}  // namespace news
}  // namespace oca

#endif  // __OCA_APIS_NEWS_H__
