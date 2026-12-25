// ----------------------------------------------------------- //
// C++ Header File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/24/2026
// Date Last Modified: 11/27/2026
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
// agent.h: the AI agent cores (owner 11/23-25; OSA's ai_trader framework carried over: claude_code_docs
// OCA_AI_TRADER_HANDOFF_20261125.md; oca_public python/oca_cores/agent.py's twin). Off by default. A dev core in
// virtual mode whose core.json has an "agent" block runs one of two decision points (`oca_cores agent --core NAME
// [--point pick_review|trade_plan] [--due]`):
//
//   pick_review  (a review core) after each CIP run: the agent may only drop picks; the core's trader skips a dropped
//                coin for 90 minutes (decision_drops)
//   trade_plan   (an ai_trader core, "own_trades": true) every every_min inside the windows: up to 5 {product, buy,
//                stop, target, reason} with stop < buy < target; a bad entry is left out with a note and the rest
//                stands; the newest valid plan of the day applies all day. The core's trader trades only these
//                (plan_rows), sized by its own risk settings; with the agent off or killed it trades nothing new
//
// The agent block: enabled own_trades live_ok (false); backend claude_code (the logged-in `claude -p`, no key) | api
// (one Messages API request over libcurl) | command (another AI's CLI: "command" an argv with {prompt}
// {context_file} {decision_file} {folder}, no shell; "reply" file | stdout); auth api_key (key_env, default
// ANTHROPIC_API_KEY, or the owner-only key_file) | cli; model, timeout_sec (300), windows [["HH:MM", "HH:MM"], ...]
// (US Eastern, start included, end excluded), every_min (10), max_cost_usd_per_day, kill_if_net_negative_days,
// price_usd_per_mtok {"in", "out"}. Before any agent call: the kill switch (cores/<core>/agent/KILL), the windows and
// the day's cost cap. Each run's cost goes into agent/<day>/costs.jsonl (the scoreboard nets it from the P&L). The
// judgment inputs are copied into agent/<day>/inputs/ before each trade_plan. Never writes or logs a key. Rules-based
// research, not financial advice. Header only.
//
// 11/27 (personal: the agents develop their own trading plans, risk strategies and caps): a window may carry its own
// interval, ["HH:MM", "HH:MM", every_min]; --due allows DUE_SLACK_SEC of timer drift. With etc/agent_policy.on the
// core's agent keeps its own policy (agent/policy.json: plan, risk_strategy, stop_method, caps, a dated history):
// every trade_plan and nightly_tune reads it and may revise it ("policy" in the decision), the trader enforces its
// caps as the core's only trade limits (trader.h apply_agent_policy), a plan entry may name its own "dollars", the
// policy prompts (trade_plan_policy.md, nightly_tune_policy.md) carry no preset strategy, and every closed trade is
// written once into the shared lessons as an outcome (record_outcomes). A trade plan's "settings" go through the
// self-tune at once; etc/agent_self_tune_any.on lets them change any setting of the files (never live_ or
// secret-like keys, nor the simulated account, fees or fills).
// ----------------------------------------------------------- //
#ifndef __OCA_CORES_AGENT_H__
#define __OCA_CORES_AGENT_H__

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <curl/curl.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "../oca_common/oca_clock.h"
#include "key_source.h"
#include "registry.h"
#include "scoreboard.h"

extern char **environ;

namespace oca {
namespace cores {
namespace agent {

using ojson = nlohmann::ordered_json;

static const long FRESH_MIN = 90;
static const size_t TRADE_PLAN_MAX = 5;
static const char *DEFAULT_API_MODEL = "claude-opus-5-5";   // the api backend's model when core.json names none
static const char *API_VERSION = "2026-10-21";

inline const std::vector<std::string> &PICK_KEYS() {
  static const std::vector<std::string> k{"Product", "Day_Trade_Score", "Collapse_Risk", "Entry_Style", "Buy_Start", "Stop_Exit",
                                          "Sell_Target_1", "Reward_Risk", "Warnings", "Entry_Window", "Peak_State", "Change_24h", "RVOL", "Spread_Pct"};
  return k;
}
inline const std::set<std::string> &TEXT_KEYS() {
  static const std::set<std::string> k{"Product", "Collapse_Risk", "Entry_Style", "Warnings", "Entry_Window", "Peak_State"};
  return k;
}
inline const std::vector<std::string> &CANDIDATE_KEYS() {
  static const std::vector<std::string> k{"Product", "CIP_Score", "Direction", "Close", "Change_1h", "Change_24h", "RVOL", "ATR_Pct",
                                          "RSI_14", "Daily_Trend", "Entry", "Stop", "Target_1"};
  return k;
}
inline const std::set<std::string> &CANDIDATE_TEXT() { static const std::set<std::string> k{"Product", "Direction", "Daily_Trend"}; return k; }

struct Config {
  bool enabled = false, own_trades = false, live_ok = false;
  std::string backend = "claude_code", auth = "api_key", model, reply = "file", key_env = "ANTHROPIC_API_KEY", key_file = "~/.config/oca/anthropic_api_key";
  long long timeout_sec = 300, every_min = 10;
  std::vector<std::pair<std::string, std::string>> windows;
  std::vector<long long> window_every;    // a window's own interval in minutes (0: every_min)
  std::vector<std::string> command;
  bool have_cap = false; double cap = 0;
  bool have_price = false; double price_in = 0, price_out = 0;
  bool event_crypto_only = false;         // 12/08: an OSA bus wake runs the model only when an event touches crypto (crypto_event)
  bool web_search = false;                // 12/21 (personal: "out of the box thinking"): the claude_code run may use WebSearch
};

inline std::string slurp(const std::string &p) { std::ifstream in(p, std::ios::binary); std::stringstream ss; ss << in.rdbuf(); return ss.str(); }

// Python's text[:n] (code points of UTF-8 text)
inline std::string py_slice(const std::string &s, size_t n) {
  size_t cps = 0;
  for(size_t i = 0; i < s.size(); i++)
    if(((unsigned char)s[i] & 0xC0) != 0x80) { if(cps == n) return s.substr(0, i); cps++; }
  return s;
}
// %r of a JSON value the way Python prints it ('text', None, True, numbers)
inline std::string py_repr_ojson(const ojson &j) {
  if(j.is_string()) return "'" + j.get<std::string>() + "'";
  if(j.is_null()) return "None";
  if(j.is_boolean()) return j.get<bool>() ? "True" : "False";
  return j.dump();
}

inline bool hhmm_ok(const json &x) {
  if(!x.is_string()) return false;
  std::string s = x.get<std::string>();
  return s.size() == 5 && s[2] == ':' && isdigit((unsigned char)s[0]) && isdigit((unsigned char)s[1]) && isdigit((unsigned char)s[3]) &&
         isdigit((unsigned char)s[4]);
}

inline Config agent_config(const json &m) {
  Config c;
  if(!m.contains("agent") || !m["agent"].is_object()) return c;
  const json &a = m["agent"];
  auto B = [&](const char *k, bool &v) { v = a.contains(k) && a[k].is_boolean() && a[k].get<bool>(); };
  auto S = [&](const char *k, std::string &v) { if(a.contains(k) && a[k].is_string()) v = a[k].get<std::string>(); };
  B("enabled", c.enabled); B("own_trades", c.own_trades); B("live_ok", c.live_ok); B("event_crypto_only", c.event_crypto_only); B("web_search", c.web_search);
  S("backend", c.backend); S("auth", c.auth); S("model", c.model); S("reply", c.reply); S("key_env", c.key_env); S("key_file", c.key_file);
  if(a.contains("timeout_sec") && a["timeout_sec"].is_number_integer()) c.timeout_sec = a["timeout_sec"].get<long long>();
  if(a.contains("every_min") && a["every_min"].is_number_integer()) c.every_min = a["every_min"].get<long long>();
  if(a.contains("windows") && a["windows"].is_array())
    for(auto &w : a["windows"])
      if(w.is_array() && (w.size() == 2 || (w.size() == 3 && w[2].is_number_integer() && w[2].get<long long>() > 0)) && hhmm_ok(w[0]) && hhmm_ok(w[1])) {
        c.windows.push_back({w[0].get<std::string>(), w[1].get<std::string>()});
        c.window_every.push_back(w.size() == 3 ? w[2].get<long long>() : 0);
      }
  if(a.contains("command") && a["command"].is_array()) for(auto &x : a["command"]) if(x.is_string()) c.command.push_back(x.get<std::string>());
  if(a.contains("max_cost_usd_per_day") && a["max_cost_usd_per_day"].is_number()) { c.have_cap = true; c.cap = a["max_cost_usd_per_day"].get<double>(); }
  if(a.contains("price_usd_per_mtok") && a["price_usd_per_mtok"].is_object() && a["price_usd_per_mtok"].contains("in") &&
     a["price_usd_per_mtok"].contains("out") && a["price_usd_per_mtok"]["in"].is_number() && a["price_usd_per_mtok"]["out"].is_number()) {
    c.have_price = true; c.price_in = a["price_usd_per_mtok"]["in"].get<double>(); c.price_out = a["price_usd_per_mtok"]["out"].get<double>();
  }
  return c;
}

// '' when the agent may run at the US Eastern HH:MM, else why not (OSA's agent.outside_windows)
inline std::string outside_windows(const Config &c, const std::string &hhmm) {
  if(c.windows.empty()) return "";
  for(auto &w : c.windows) if(w.first <= hhmm && hhmm < w.second) return "";
  std::string ws;
  for(auto &w : c.windows) ws += (ws.empty() ? "" : ", ") + w.first + "-" + w.second;
  return "outside the agent windows (" + ws + ") at " + hhmm;
}
// the interval at the US Eastern HH:MM: the first window holding it that has its own, else every_min (10)
inline long long every_at(const Config &c, const std::string &hhmm) {
  for(size_t i = 0; i < c.windows.size(); i++)
    if(c.windows[i].first <= hhmm && hhmm < c.windows[i].second && i < c.window_every.size() && c.window_every[i] > 0) return c.window_every[i];
  return c.every_min > 0 ? c.every_min : 10;
}
// the market data pass that runs the agent comes every 5 minutes, a few seconds early or late: a run this close to
// its interval is due (otherwise a 5 minute interval runs every 10)
static const long long DUE_SLACK_SEC = 60;

inline std::string folder(const std::string &root, const std::string &day) { return root + "/agent/" + day; }
inline std::string kill_path(const std::string &root) { return root + "/agent/KILL"; }
// an AI policy core (11/27): its agent keeps its own policy (agent/policy.json), see the header
inline bool policy_on(const std::string &root) { struct stat st; return ::stat((root + "/etc/agent_policy.on").c_str(), &st) == 0; }

// '' unless cores/<core>/agent/KILL exists, else why (its first line, or 'agent/KILL')
inline std::string killed(const std::string &root) {
  std::string p = kill_path(root);
  struct stat st;
  if(::stat(p.c_str(), &st) != 0) return "";
  std::string t = slurp(p);
  while(!t.empty() && isspace((unsigned char)t.front())) t.erase(0, 1);
  std::string first = t.substr(0, t.find('\n'));
  std::string probe = first;
  while(!probe.empty() && isspace((unsigned char)probe.back())) probe.pop_back();
  return "killed: " + (probe.empty() ? std::string("agent/KILL") : py_slice(first, 200));
}

inline double cost_today(const std::string &fold) {
  double total = 0;
  std::ifstream in(fold + "/costs.jsonl");
  std::string line;
  while(std::getline(in, line)) {
    try {
      auto j = ojson::parse(line);
      if(j.is_object() && j.contains("cost_usd") && j["cost_usd"].is_number()) total += j["cost_usd"].get<double>();
    } catch(...) {}
  }
  return total;
}

inline std::string fmt_g(double v) { char b[64]; snprintf(b, sizeof b, "%g", v); return b; }
inline std::string fmt_2(double v) { char b[64]; snprintf(b, sizeof b, "%.2f", v); return b; }

inline std::string cost_cap(const Config &c, const std::string &fold) {
  if(!c.have_cap || !(c.cap > 0)) return "";
  double spent = cost_today(fold);
  return spent >= c.cap ? "daily AI cost cap $" + fmt_g(c.cap) + " reached ($" + fmt_2(spent) + " today)" : "";
}

inline void record_cost(const std::string &fold, const std::string &point, const std::string &backend, bool have, double cost, const std::string &time) {
  if(!have) return;
  std::filesystem::create_directories(fold);
  ojson r = ojson::object();
  r["time"] = time; r["point"] = point; r["backend"] = backend; r["cost_usd"] = cost;
  std::ofstream f(fold + "/costs.jsonl", std::ios::app | std::ios::binary);
  f << r.dump() << "\n";
}

// a CLI's JSON stdout total_cost_usd (Claude Code: API-equivalent dollars)
inline bool stdout_cost(const std::string &text, double &cost) {
  try {
    auto j = ojson::parse(text);
    if(j.is_object() && j.contains("total_cost_usd") && j["total_cost_usd"].is_number() && !j["total_cost_usd"].is_boolean()) {
      cost = j["total_cost_usd"].get<double>();
      return true;
    }
  } catch(...) {}
  return false;
}

inline std::string expand_user(const std::string &p) {
  if(p.rfind("~", 0) != 0) return p;
  const char *h = getenv("HOME");
  return std::string(h ? h : "") + p.substr(1);
}

// the key_env variable (default ANTHROPIC_API_KEY) from the environment, else OCA's encrypted key store (oca_keys set
// anthropic; cpp/oca_keys/key_source.h); throws; never logged. No plain key file (12/10/2026 key setup, the same as
// OOA's and OSA's): a core.json key_file is ignored
inline std::string api_key(const Config &c) {
  const std::string name = c.key_env.empty() ? "ANTHROPIC_API_KEY" : c.key_env;
  std::string why;
  std::string k = oca::keys::secret(name, &why);
  while(!k.empty() && isspace((unsigned char)k.back())) k.pop_back();
  while(!k.empty() && isspace((unsigned char)k.front())) k.erase(0, 1);
  if(k.empty()) {
    std::string rec, fld;
    oca::keys::record_for(name, rec, fld);
    throw std::runtime_error("no API key: set " + name + ", or store it: oca_keys set " + (rec.empty() ? name : rec) +
                             " (no plain key file)");
  }
  return k;
}

inline std::string decision_text(std::string text) {
  while(!text.empty() && isspace((unsigned char)text.back())) text.pop_back();
  while(!text.empty() && isspace((unsigned char)text.front())) text.erase(0, 1);
  if(text.rfind("```", 0) == 0) {
    size_t a = text.find_first_not_of('`'), b = text.find_last_not_of('`');
    std::string s = a == std::string::npos ? "" : text.substr(a, b - a + 1);
    size_t nl = s.find('\n');
    if(nl != std::string::npos) s = s.substr(nl + 1);
    size_t f = s.rfind("```");
    if(f != std::string::npos) s = s.substr(0, f);
    text = s;
  }
  return text;
}

// the judgment inputs next to the context (inputs/, name order, not empty ones), for the api backend
inline std::string inputs_text(const std::string &cpath) {
  std::string d = std::filesystem::path(cpath).parent_path().string() + "/inputs";
  std::vector<std::string> names;
  std::error_code ec;
  if(!std::filesystem::is_directory(d, ec)) return "";
  for(auto &e : std::filesystem::directory_iterator(d, ec)) if(e.is_regular_file()) names.push_back(e.path().filename().string());
  std::sort(names.begin(), names.end());
  std::string out;
  for(auto &n : names) {
    std::string t = slurp(d + "/" + n);
    bool blank = true;
    for(char ch : t) if(!isspace((unsigned char)ch)) { blank = false; break; }
    if(!blank) out += "\n\nInput inputs/" + n + ":\n" + t;
  }
  return out;
}

inline void write_decision(const std::string &dpath, const ojson &doc) {
  std::ofstream f(dpath, std::ios::binary);
  f << doc.dump(1) << "\n";
}

struct RunResult { std::string backend; bool ok = false; std::string why; bool have_rc = false; int rc = 0; bool have_cost = false; double cost = 0; };

inline size_t api_sink(char *p, size_t s, size_t n, void *u) { static_cast<std::string *>(u)->append(p, s * n); return s * n; }

// the api backend: one Messages API request (the prompt as the system prompt, the context and the inputs as the user
// message); the JSON reply written as the decision file
inline RunResult run_api(const Config &cfg, const std::string &prompt, const std::string &cpath, const std::string &dpath) {
  RunResult r;
  r.backend = "api";
  std::string key = api_key(cfg);
  const char *bu = getenv("ANTHROPIC_BASE_URL");
  std::string base = bu && *bu ? bu : "https://api.anthropic.com";
  while(!base.empty() && base.back() == '/') base.pop_back();
  ojson req = ojson::object();
  req["model"] = cfg.model.empty() ? DEFAULT_API_MODEL : cfg.model;
  req["max_tokens"] = 16000;
  req["system"] = prompt;
  req["messages"] = ojson::array({ojson{{"role", "user"}, {"content", "Context (JSON):\n" + slurp(cpath) + inputs_text(cpath) + "\n\nAnswer with the decision JSON only."}}});
  std::string body = req.dump(), resp;
  CURL *c = curl_easy_init();
  if(!c) { r.why = "curl init"; return r; }
  struct curl_slist *hl = nullptr;
  std::string kh = "x-api-key: " + key, vh = std::string("anthropic-version: ") + API_VERSION;
  hl = curl_slist_append(hl, "content-type: application/json");
  hl = curl_slist_append(hl, vh.c_str());
  hl = curl_slist_append(hl, kh.c_str());
  std::string url = base + "/v1/messages";
  curl_easy_setopt(c, CURLOPT_URL, url.c_str());
  curl_easy_setopt(c, CURLOPT_HTTPHEADER, hl);
  curl_easy_setopt(c, CURLOPT_POSTFIELDS, body.c_str());
  curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, (long)body.size());
  curl_easy_setopt(c, CURLOPT_TIMEOUT, (long)cfg.timeout_sec);
  curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(c, CURLOPT_USERAGENT, "oca_cores_agent");
  curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, api_sink);
  curl_easy_setopt(c, CURLOPT_WRITEDATA, &resp);
  CURLcode rc = curl_easy_perform(c);
  long status = 0;
  if(rc == CURLE_OK) curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
  curl_slist_free_all(hl);
  curl_easy_cleanup(c);
  std::fill(kh.begin(), kh.end(), '\0'); std::fill(key.begin(), key.end(), '\0');
  if(rc != CURLE_OK) { r.why = std::string("api: ") + curl_easy_strerror(rc); return r; }
  if(status < 200 || status >= 300) { r.why = "api: HTTP " + std::to_string(status) + " " + resp.substr(0, 200); return r; }
  ojson j;
  try { j = ojson::parse(resp); } catch(...) { r.why = "api: the response is not JSON"; return r; }
  if(j.contains("stop_reason") && j["stop_reason"] == "refusal") { r.why = "refused"; return r; }
  if(cfg.have_price && j.contains("usage") && j["usage"].is_object()) {
    auto n = [&](const char *k) { const ojson &u = j["usage"]; return u.contains(k) && u[k].is_number_integer() ? (double)u[k].get<long long>() : 0.0; };
    r.have_cost = true;
    r.cost = std::round((n("input_tokens") * cfg.price_in + n("cache_read_input_tokens") * cfg.price_in / 10 +
                         n("cache_creation_input_tokens") * cfg.price_in * 2 + n("output_tokens") * cfg.price_out) / 1e6 * 1e6) / 1e6;
  }
  std::string text;
  if(j.contains("content") && j["content"].is_array())
    for(auto &b : j["content"]) if(b.is_object() && b.value("type", "") == "text" && b.contains("text") && b["text"].is_string()) text += b["text"].get<std::string>();
  ojson doc;
  try { doc = ojson::parse(decision_text(text)); } catch(const std::exception &e) { r.why = std::string("not JSON: ") + e.what(); return r; }
  write_decision(dpath, doc);
  r.ok = true;
  return r;
}

// the headless run's argv: reading the day's folder and writing the one decision file only
inline std::vector<std::string> claude_argv(const Config &cfg, const std::string &prompt, const std::string &dir, const std::string &cname,
                                            const std::string &dname) {
  const char *cl = getenv("OCA_AGENT_CLAUDE");          // tests: a stand-in for claude
  std::vector<std::string> a{cl && *cl ? cl : "claude", "-p",
                             prompt + "\n\nThe context file is " + dir + "/" + cname + ". Write your decision as JSON to " + dir + "/" + dname +
                                 " and nothing else.",
                             "--output-format", "json", "--strict-mcp-config", "--allowedTools", "Read(/" + dir + "/**)",
                             "Edit(/" + dir + "/" + dname + ")", "Write(/" + dir + "/" + dname + ")"};
  if(cfg.web_search) a.push_back("WebSearch");          // 12/21: the owner's switch (core.json agent.web_search)
  for(const char *t : {"--disallowedTools", "Bash", "WebFetch", "NotebookEdit"}) a.push_back(t);
  if(!cfg.web_search) a.push_back("WebSearch");
  if(!cfg.model.empty()) { a.push_back("--model"); a.push_back(cfg.model); }
  return a;
}

// agent.command with {prompt} {context_file} {decision_file} {folder} filled in (plain replacement, no shell)
inline std::vector<std::string> command_argv(const Config &cfg, const std::string &prompt, const std::string &dir, const std::string &cname,
                                             const std::string &dname) {
  std::string ctx = dir + "/" + cname, dec = dir + "/" + dname;
  std::string full = cfg.reply == "stdout" ? prompt + "\n\nThe context file is " + ctx + ". Answer with the decision JSON only, on standard output."
                                           : prompt + "\n\nThe context file is " + ctx + ". Write your decision as JSON to " + dec + " and nothing else.";
  std::vector<std::pair<std::string, std::string>> vals{{"{prompt}", full}, {"{context_file}", ctx}, {"{decision_file}", dec}, {"{folder}", dir}};
  std::vector<std::string> out;
  for(auto a : cfg.command) {
    for(auto &kv : vals) {
      size_t at = 0;
      while((at = a.find(kv.first, at)) != std::string::npos) { a.replace(at, kv.first.size(), kv.second); at += kv.second.size(); }
    }
    out.push_back(a);
  }
  if(out.empty()) throw std::runtime_error("the command backend needs \"command\" (its argv) in the core's agent config");
  return out;
}

struct Child { bool timed_out = false; int rc = 0; std::string out, err; };

inline Child run_child(const std::vector<std::string> &argv, const std::string &cwd, double limit, const std::vector<std::string> *env = nullptr) {
  Child r;
  int po[2], pe[2];
  if(::pipe2(po, O_CLOEXEC)) { r.rc = 127; return r; }
  if(::pipe2(pe, O_CLOEXEC)) { ::close(po[0]); ::close(po[1]); r.rc = 127; return r; }      // no fd leak (review 12/09)
  std::vector<char *> av, ev;
  for(auto &x : argv) av.push_back(const_cast<char *>(x.c_str()));
  av.push_back(nullptr);
  if(env) { for(auto &x : *env) ev.push_back(const_cast<char *>(x.c_str())); ev.push_back(nullptr); }
  pid_t pid = ::fork();
  if(pid < 0) { for(int fd : {po[0], po[1], pe[0], pe[1]}) ::close(fd); r.rc = 127; return r; }
  if(pid == 0) {
    ::setpgid(0, 0);
    int dn = ::open("/dev/null", O_RDONLY);
    if(::chdir(cwd.c_str()) != 0) ::_exit(127);
    ::dup2(dn, 0); ::dup2(po[1], 1); ::dup2(pe[1], 2);
    // no other inherited descriptor (review 12/04): oca_run.sh's job lock (fd 9) must not live on in a helper the
    // agent CLI leaves behind (the 11/22 ssh-agent lock leak); 0-2 are the ones above
    if(::close_range(3, ~0U, 0) != 0)
      for(int fd = 3, top = (int)std::min<long>(::sysconf(_SC_OPEN_MAX) > 0 ? ::sysconf(_SC_OPEN_MAX) : 1024, 65536); fd < top; fd++) ::close(fd);
    ::signal(SIGPIPE, SIG_DFL);
    if(env) environ = ev.data();
    ::execvp(av[0], av.data());
    ::_exit(127);
  }
  ::close(po[1]); ::close(pe[1]);
  auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds((long long)(limit * 1000));
  struct pollfd fds[2] = {{po[0], POLLIN, 0}, {pe[0], POLLIN, 0}};
  int open_n = 2;
  char buf[65536];
  while(open_n > 0) {
    auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
    if(left <= 0) { r.timed_out = true; break; }
    int n = ::poll(fds, 2, (int)std::min<long long>(left, 1000));
    if(n < 0) { if(errno == EINTR) continue; break; }
    for(int k = 0; k < 2; k++) {
      if(fds[k].fd < 0 || !(fds[k].revents & (POLLIN | POLLHUP | POLLERR))) continue;
      ssize_t m = ::read(fds[k].fd, buf, sizeof buf);
      if(m > 0) (k ? r.err : r.out).append(buf, (size_t)m);
      else { ::close(fds[k].fd); fds[k].fd = -1; open_n--; }
    }
  }
  int st = 0;
  if(r.timed_out) {
    ::kill(-pid, SIGKILL); ::kill(pid, SIGKILL);
    for(auto &f : fds) if(f.fd >= 0) ::close(f.fd);
    ::waitpid(pid, &st, 0);
    return r;
  }
  while(true) {
    if(::waitpid(pid, &st, WNOHANG) == pid) break;
    if(std::chrono::steady_clock::now() >= deadline) { ::kill(-pid, SIGKILL); ::waitpid(pid, &st, 0); r.timed_out = true; return r; }
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  r.rc = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
  return r;
}

// Python's text[-n:] on decoded text (approximately: byte tail, then no torn UTF-8 lead)
inline std::string tail(const std::string &s, size_t n) {
  // the tails are compared as code points by Python: cut by code points
  std::vector<size_t> starts;
  for(size_t i = 0; i < s.size(); i++) if(((unsigned char)s[i] & 0xC0) != 0x80) starts.push_back(i);
  if(starts.size() <= n) return s;
  return s.substr(starts[starts.size() - n]);
}

// the claude_code and command backends: a child with an argv (no shell), a time limit, runs.log
inline RunResult run_cli(const Config &cfg, const std::string &prompt, const std::string &cpath, const std::string &dpath, const std::string &rec_time) {
  RunResult r;
  r.backend = cfg.backend;
  std::string d = std::filesystem::path(cpath).parent_path().string();
  std::string cn = std::filesystem::path(cpath).filename().string(), dn = std::filesystem::path(dpath).filename().string();
  std::vector<std::string> argv, env;
  bool with_env = false;
  if(cfg.backend == "command") {
    argv = command_argv(cfg, prompt, d, cn, dn);
    if(cfg.auth == "api_key") {                         // the key goes to the command in key_env only
      std::string key = api_key(cfg), name = cfg.key_env.empty() ? "ANTHROPIC_API_KEY" : cfg.key_env;
      for(char **e = environ; e && *e; e++) { std::string s = *e; if(s.rfind(name + "=", 0) != 0) env.push_back(s); }
      env.push_back(name + "=" + key);
      with_env = true;
    }
  } else argv = claude_argv(cfg, prompt, d, cn, dn);
  Child c = run_child(argv, d, (double)cfg.timeout_sec, with_env ? &env : nullptr);
  for(auto &x : env) std::fill(x.begin(), x.end(), '\0');
  if(c.timed_out) { r.why = "timed out after " + std::to_string(cfg.timeout_sec) + "s"; return r; }
  ojson log = ojson::object();
  log["time"] = rec_time; log["rc"] = c.rc; log["context"] = cn; log["stdout"] = tail(c.out, 4000); log["stderr"] = tail(c.err, 2000);
  { std::ofstream f(d + "/runs.log", std::ios::app | std::ios::binary); f << log.dump(-1, ' ', false, ojson::error_handler_t::replace) << "\n"; }
  r.have_rc = true; r.rc = c.rc; r.ok = c.rc == 0;
  if(c.rc == 0 && cfg.backend == "command" && cfg.reply == "stdout") {
    try { write_decision(dpath, ojson::parse(decision_text(c.out))); }
    catch(const std::exception &e) { r.ok = false; r.why = std::string("not JSON: ") + e.what(); }
    return r;
  }
  r.have_cost = stdout_cost(c.out, r.cost);
  return r;
}

inline bool load(const std::string &p, ojson &out) {
  std::ifstream in(p, std::ios::binary);
  if(!in) return false;
  try { out = ojson::parse(slurp(p)); return true; } catch(...) { return false; }
}

inline bool num(const std::string &s0, double &x) {
  std::string s = s0;
  while(!s.empty() && isspace((unsigned char)s.back())) s.pop_back();
  while(!s.empty() && isspace((unsigned char)s.front())) s.erase(0, 1);
  if(s.empty()) return false;
  char *end = nullptr;
  x = std::strtod(s.c_str(), &end);
  return end && !*end && x == x;
}

inline ojson pick_rows(const std::string &path, const std::vector<std::string> &keys, const std::set<std::string> &text, size_t limit) {
  ojson out = ojson::array();
  auto rows = scoreboard::csv_rows(slurp(path));
  if(rows.empty()) return out;
  for(size_t r = 1; r < rows.size() && (!limit || r <= limit); r++) {
    ojson p = ojson::object();
    for(auto &k : keys) {
      std::string v;
      for(size_t i = 0; i < rows[0].size(); i++) if(rows[0][i] == k && i < rows[r].size()) v = rows[r][i];
      double x;
      if(!text.count(k) && num(v, x)) p[k] = x;
      else if(v.empty()) p[k] = nullptr;
      else p[k] = v;
    }
    if(p["Product"].is_string()) out.push_back(p);
  }
  return out;
}

inline ojson picks(const std::string &root) { return pick_rows(root + "/screeners/cip/reports/cip_daytrade_top10.csv", PICK_KEYS(), TEXT_KEYS(), 0); }
inline ojson candidates(const std::string &root) { return pick_rows(root + "/screeners/cip/reports/cip_candidates.csv", CANDIDATE_KEYS(), CANDIDATE_TEXT(), 20); }

// the core's own risk settings the trader sizes with (trading/trade_settings.json, None when unset)
inline ojson limits(const std::string &root) {
  ojson s;
  if(!load(root + "/trading/trade_settings.json", s) || !s.is_object()) s = ojson::object();
  ojson o = ojson::object();
  for(const char *k : {"max_risk_per_trade", "max_position_dollars", "max_open_positions", "max_daily_loss"}) o[k] = s.contains(k) ? s[k] : ojson(nullptr);
  o["trade_plan_max"] = (long long)TRADE_PLAN_MAX;
  return o;
}

// the context of a decision point for a core at `et` (US Eastern wall time: "YYYY-MM-DDTHH:MM:SS")
inline ojson context(const std::string &point, const std::string &root, const std::string &main, const std::string &et) {
  ojson reg, brk;
  if(!load(main + "/var/oca_market/regime.json", reg) || !reg.is_object()) reg = ojson::object();
  if(!load(main + "/var/oca_news/breaking.json", brk) || !brk.is_object()) brk = ojson::object();
  std::string day = et.substr(0, 10);
  auto drows = scoreboard::csv_rows(slurp(root + "/screeners/cip/trader/cip_trader_days.csv"));
  ojson today = nullptr;
  if(drows.size() > 1 && !drows.back().empty() && drows.back()[0] == day) {
    today = ojson::object();
    for(const char *k : {"Trades", "Wins", "Net", "Fees", "Cumulative"}) {
      std::string v;
      for(size_t i = 0; i < drows[0].size(); i++) if(drows[0][i] == k && i < drows.back().size()) v = drows.back()[i];
      today[k] = v;
    }
  }
  ojson rg = ojson::object();
  for(const char *k : {"state", "drawdown_pct", "cycle_drawdown_pct", "fear_greed", "btc_change_24h", "btc_change_7d", "days_to_halving", "narrative"})
    rg[k] = reg.contains(k) ? reg[k] : ojson(nullptr);
  ojson br = ojson::array();
  if(brk.contains("items") && brk["items"].is_array()) {
    const auto &items = brk["items"];
    size_t from = items.size() > 15 ? items.size() - 15 : 0;
    for(size_t i = from; i < items.size(); i++) {
      if(!items[i].is_object()) continue;
      ojson o = ojson::object();
      for(const char *k : {"time", "title", "tone", "products", "market_wide"}) o[k] = items[i].contains(k) ? items[i][k] : ojson(nullptr);
      br.push_back(o);
    }
  }
  ojson c = ojson::object();
  c["point"] = point; c["day"] = day; c["time"] = et; c["picks"] = picks(root);
  if(point == "trade_plan") { c["candidates"] = candidates(root); c["limits"] = limits(root); }
  c["regime"] = rg; c["breaking"] = br; c["trader_today"] = today;
  return c;
}

inline std::string tail_lines(const std::string &path, size_t n) {
  std::vector<std::string> lines;
  std::string t = slurp(path), line;
  std::stringstream ss(t);
  while(std::getline(ss, line)) { if(!line.empty() && line.back() == '\r') line.pop_back(); lines.push_back(line); }
  std::string out;
  for(size_t i = lines.size() > n ? lines.size() - n : 0; i < lines.size(); i++) out += lines[i] + "\n";
  return out;
}

inline bool product_ok(const std::string &p) {
  static const std::regex re("^[A-Z0-9]{1,15}-(USD|USDC)$");
  return std::regex_match(p, re);
}

inline std::string upper_strip(std::string s) {
  while(!s.empty() && isspace((unsigned char)s.back())) s.pop_back();
  while(!s.empty() && isspace((unsigned char)s.front())) s.erase(0, 1);
  for(auto &c : s) c = (char)toupper((unsigned char)c);
  return s;
}

inline std::string trim(std::string s) {
  while(!s.empty() && isspace((unsigned char)s.back())) s.pop_back();
  while(!s.empty() && isspace((unsigned char)s.front())) s.erase(0, 1);
  return s;
}

inline std::string et_now_text() {
  time_t t = time(nullptr);
  char b[32];
  struct tm tmv;
  setenv("TZ", "America/New_York", 1); tzset();
  localtime_r(&t, &tmv);
  strftime(b, sizeof b, "%Y-%m-%dT%H:%M:%S", &tmv);
  return b;
}

// ---- 11/25 (OSA 1ea5fa2 / da88a38, personal: "the core provides feedback to the AI models", "allows the AI models to
// change their trading settings", "feedback to the core manager for learning DB, news DB updates", "each core has a
// today list"); oca_public agent.py is the twin (agent_parity.py) ----

// a product id from a list line: upper case, "-USD" added to a bare symbol; "" when it is not one
inline std::string list_product(std::string t) {
  t = upper_strip(t.substr(0, t.find('#')));
  if(t.empty()) return "";
  if(t.find('-') == std::string::npos) t += "-USD";
  return product_ok(t) ? t : "";
}

// The core's today list (etc/today_list.json {"source": "file:PATH", "max": 25}: a .txt file with one product a
// line, # comments, or a .json list / {"products": [...]}; a relative PATH is under the core root): the coins its
// owner wants looked at that the screener may not have. Written to etc/today_list.txt; {} without the config.
inline std::vector<std::string> today_list(const std::string &root, std::string *why = nullptr) {
  std::vector<std::string> out;
  ojson cfg;
  if(!load(root + "/etc/today_list.json", cfg) || !cfg.is_object()) return out;
  std::string src = cfg.contains("source") && cfg["source"].is_string() ? cfg["source"].get<std::string>() : "";
  long long mx = cfg.contains("max") && cfg["max"].is_number_integer() ? cfg["max"].get<long long>() : 25;
  std::vector<std::string> raw;
  if(src.rfind("file:", 0) == 0) {
    std::string path = expand_user(src.substr(5));
    if(!path.empty() && path[0] != '/') path = root + "/" + path;
    std::string text = slurp(path);
    if(path.size() > 5 && path.substr(path.size() - 5) == ".json") {
      try {
        ojson j = ojson::parse(text);
        const ojson &l = j.is_object() ? (j.contains("products") ? j["products"] : j["tickers"]) : j;
        if(l.is_array()) for(auto &x : l) if(x.is_string()) raw.push_back(x.get<std::string>());
      } catch(...) { if(why) *why = path + " is not JSON"; }
    } else {
      std::stringstream ss(text);
      std::string line;
      while(std::getline(ss, line)) raw.push_back(line);
    }
  } else if(why) *why = "unknown today_list source '" + src + "' (file:PATH)";
  for(auto &r : raw) {
    std::string p = list_product(r);
    if(!p.empty() && std::find(out.begin(), out.end(), p) == out.end() && (long long)out.size() < mx) out.push_back(p);
  }
  std::ofstream f(root + "/etc/today_list.txt", std::ios::binary);
  f << "# " << src << ", " << et_now_text() << "\n";
  for(auto &p : out) f << p << "\n";
  return out;
}

// the core's report card (inputs/feedback.json): its last 10 trade days before today, each trade and how it ended
// (screeners/cip/trader/cip_trader_trades.csv), and its P&L after its AI cost
inline std::string feedback_json(const std::string &root, const std::string &day, bool with_today = false) {
  auto rows = scoreboard::csv_rows(slurp(root + "/screeners/cip/trader/cip_trader_trades.csv"));
  std::vector<std::string> days;
  ojson trades = ojson::array();
  double realized = 0, fees = 0;
  long long wins = 0, losses = 0;
  if(rows.size() > 1) {
    auto col = [&](const char *k) { for(size_t i = 0; i < rows[0].size(); i++) if(rows[0][i] == k) return (long)i; return -1L; };
    long cd = col("Day"), cp = col("Product"), cr = col("Result"), cn = col("Net"), cf = col("Fees"), cb = col("Avg_Buy"), cs = col("Avg_Sell"),
         ce = col("Exits"), cm = col("Entry");
    std::set<std::string> ds;
    for(size_t r = 1; r < rows.size(); r++) if(cd >= 0 && (size_t)cd < rows[r].size() && (rows[r][cd] < day || (with_today && rows[r][cd] == day))) ds.insert(rows[r][cd]);
    days.assign(ds.begin(), ds.end());
    if(days.size() > 10) days.erase(days.begin(), days.end() - 10);
    std::set<std::string> keep(days.begin(), days.end());
    auto get = [&](size_t r, long c) { return c >= 0 && (size_t)c < rows[r].size() ? rows[r][c] : std::string(); };
    for(size_t r = 1; r < rows.size(); r++) {
      if(!keep.count(get(r, cd))) continue;
      double net = scoreboard::num_of(get(r, cn));
      realized += net; fees += scoreboard::num_of(get(r, cf));
      (net > 0 ? wins : losses)++;
      ojson t = ojson::object();
      t["day"] = get(r, cd); t["product"] = get(r, cp); t["entry"] = get(r, cm); t["result"] = get(r, cr);
      t["net"] = std::round(net * 100) / 100; t["avg_buy"] = scoreboard::num_of(get(r, cb)); t["avg_sell"] = scoreboard::num_of(get(r, cs));
      t["exits"] = get(r, ce);
      trades.push_back(t);
    }
  }
  double cost = 0;
  for(auto &kv : scoreboard::ai_costs(root)) cost += kv.second;
  ojson o = ojson::object();
  o["days"] = days;
  o["totals"] = ojson{{"trades", wins + losses}, {"wins", wins}, {"losses", losses}, {"net", std::round(realized * 100) / 100},
                      {"fees", std::round(fees * 100) / 100}};
  o["ai_cost_total"] = std::round(cost * 100) / 100;
  o["net_after_ai_cost"] = std::round((realized - cost) * 100) / 100;
  ojson last = ojson::array();
  for(size_t i = trades.size() > 40 ? trades.size() - 40 : 0; i < trades.size(); i++) last.push_back(trades[i]);
  o["trades"] = last;
  o["note"] = "your own results after your AI cost: repeat what won, drop what lost";
  return o.dump(1) + "\n";
}

inline std::string lessons_path(const std::string &main) { return main + "/var/oca_agent_learning/lessons.jsonl"; }

// the products the agent may look at: the today list first, then the picks, then the candidates
inline std::vector<std::string> context_products(const ojson &ctx) {
  std::vector<std::string> out;
  auto add = [&](const std::string &p) { if(!p.empty() && std::find(out.begin(), out.end(), p) == out.end()) out.push_back(p); };
  if(ctx.contains("today_list")) for(auto &p : ctx["today_list"]) if(p.is_string()) add(p.get<std::string>());
  for(const char *k : {"picks", "candidates"})
    if(ctx.contains(k)) for(auto &r : ctx[k]) if(r.is_object() && r.contains("Product") && r["Product"].is_string()) add(r["Product"].get<std::string>());
  return out;
}

// the news database per product (inputs/news_by_product.json): each product's newest 5 items of today and yesterday
inline std::string news_by_product(const std::string &main, const std::string &day, const std::vector<std::string> &products) {
  std::map<std::string, std::vector<ojson>> by;
  std::set<std::string> want(products.begin(), products.end());
  int y, m, d;
  std::string prev;
  if(sscanf(day.c_str(), "%d-%d-%d", &y, &m, &d) == 3) {
    int64_t days = clock::days_from_civil(y, (unsigned)m, (unsigned)d) - 1;
    int yy; unsigned mm, dd;
    clock::civil_from_days(days, yy, mm, dd);
    char b[16];
    snprintf(b, sizeof b, "%04d-%02u-%02u", yy, mm, dd);
    prev = b;
  }
  for(auto &f : {prev, day}) {
    std::stringstream ss(slurp(main + "/var/oca_news/" + f + ".jsonl"));
    std::string line;
    while(std::getline(ss, line)) {
      ojson it;
      try { it = ojson::parse(line); } catch(...) { continue; }
      if(!it.is_object() || !it.contains("products") || !it["products"].is_array()) continue;
      for(auto &p : it["products"]) if(p.is_string() && want.count(p.get<std::string>())) {
        ojson o = ojson::object();
        for(const char *k : {"time", "title", "source", "tone", "weight", "tags"}) if(it.contains(k)) o[k] = it[k];
        by[p.get<std::string>()].push_back(o);
      }
    }
  }
  ojson out = ojson::object();
  for(auto &p : products) {
    auto it = by.find(p);
    if(it == by.end()) continue;
    auto v = it->second;
    std::stable_sort(v.begin(), v.end(), [](const ojson &a, const ojson &b) {
      return a.value("time", std::string()) > b.value("time", std::string()); });
    if(v.size() > 5) v.resize(5);
    out[p] = v;
  }
  return out.dump(1) + "\n";
}

// the OSA event bus (owner 12/08: "OSA now has an event processor that goes directly to the cores the instant the event
// hits"; osa_prod cpp/osa_news_hot/bus.h): OCA_OSA_BUS (bash/env/set_vars.sh) is its folder, events.jsonl one event a
// line {"id", "time", "ts", "kind", "symbols", "rating", "title", "source", "by"}; read only, never written here
inline std::string osa_bus_dir() { const char *e = getenv("OCA_OSA_BUS"); return e ? std::string(e) : std::string(); }
// the bus events with ts in (after, now], oldest first, at most n (the newest n)
inline std::vector<ojson> osa_bus_events(double after, size_t n) {
  std::vector<ojson> out;
  std::string dir = osa_bus_dir();
  if(dir.empty()) return out;
  std::stringstream ss(tail_lines(dir + "/events.jsonl", 2000));
  std::string line;
  while(std::getline(ss, line)) {
    ojson e = ojson::parse(line, nullptr, false);
    if(!e.is_object() || !e.contains("ts") || !e["ts"].is_number()) continue;
    if(e["ts"].get<double>() <= after) continue;
    out.push_back(e);
  }
  if(out.size() > n) out.erase(out.begin(), out.end() - (long)n);
  return out;
}
inline std::string osa_bus_jsonl(double after, size_t n) {
  std::string t;
  for(auto &e : osa_bus_events(after, n)) t += e.dump(-1, ' ', false, ojson::error_handler_t::replace) + "\n";
  return t;
}

// crypto_event (12/08 early-signals study: the OSA bus carried stock items that each woke the Claude core for ~$0.13
// and changed nothing): an event touches crypto when a symbol is a crypto stock or ETF, or the title names crypto or a
// macro driver (the Fed, rates, CPI, jobs, tariffs, the dollar). Coin tickers are not matched: stock tickers share
// them (ZEN, QNT, GFI, MOD on 12/08).
inline bool crypto_event(const ojson &e) {
  static const std::set<std::string> stocks = {"COIN", "MSTR", "HOOD", "IBIT", "FBTC", "GBTC", "BITO", "ETHA", "ETHE", "MARA", "RIOT",
                                               "CLSK", "HUT", "CIFR", "BITF", "WULF", "CORZ", "GLXY", "CRCL", "BLSH", "BMNR", "SBET", "BTBT"};
  if(e.contains("symbols") && e["symbols"].is_array())
    for(auto &x : e["symbols"]) if(x.is_string()) {
      std::string sy = x.get<std::string>();
      if(stocks.count(sy)) return true;
    }
  // the bus is another program's file: a title that is not a string (null, a number) is no title, not a throw
  std::string t = e.contains("title") && e["title"].is_string() ? e["title"].get<std::string>() : std::string();
  std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return (char)std::tolower(c); });
  static const char *words[] = {"crypto", "bitcoin", "btc", "ether", "solana", "stablecoin", "blockchain", "token", "coinbase", "binance",
                                "digital asset", "defi", "fomc", "federal reserve", "the fed", "powell", "rate cut", "rate hike",
                                "interest rate", "cpi", "inflation", "jobs report", "payrolls", "tariff", "treasury yield", "dollar index"};
  for(const char *w : words)              // whole words only ("defi" is not in "definitive")
    for(size_t at = t.find(w); at != std::string::npos; at = t.find(w, at + 1)) {
      size_t end = at + strlen(w);
      bool left = at == 0 || !std::isalnum((unsigned char)t[at - 1]);
      bool right = end >= t.size() || !std::isalnum((unsigned char)t[end]) || t[end] == 's';    // plurals: tokens, tariffs
      if(left && right) return true;
    }
  return false;
}
// early_signals.json (12/08 study): what leads a move, for the agent - per perpetual root the funding now, its z
// score over 72 hours and the newest daily open interest change (Coinbase reports open interest about once a day);
// per followed coin the last hour's prints buy share and 2% book bid/ask depth ratio. Plus BTC's 4 hour change.
inline std::string early_signals_json(const std::string &main) {
  int64_t now = (int64_t)time(nullptr), today = clock::oca_day(now);
  auto utc = [](const std::string &s) -> int64_t {
    int y, mo, d, hh, mm, ss;
    if(sscanf(s.c_str(), "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &hh, &mm, &ss) != 6) return 0;
    return clock::days_from_civil(y, (unsigned)mo, (unsigned)d) * 86400 + hh * 3600 + mm * 60 + ss;
  };
  ojson out = ojson::object();
  out["note"] = "12/08 early-signals study: order flow (buys >= 60% of prints with bid depth >= 2.5x ask) led +2.6% in 12h; "
                "crowded-long funding (z >= 2) led small declines; open interest is a daily figure, a filter only; "
                "volume spikes and 24h gainers predict big moves both ways, not direction.";
  // perps: funding and open interest from the last 4 days of snapshots
  std::map<std::string, std::map<int64_t, std::pair<double, double>>> perp;     // root -> hour -> (funding, oi)
  for(int64_t d = today - 3; d <= today; d++) {
    std::ifstream in(main + "/var/oca_market/futures/" + clock::day_string(d) + ".jsonl");
    std::string line;
    while(std::getline(in, line)) {
      if(line.find("\"perpetual\": true") == std::string::npos) continue;
      ojson j = ojson::parse(line, nullptr, false);
      if(!j.is_object()) continue;
      std::string r = j.value("root", "");
      int64_t t = utc(j.value("timestamp_utc", ""));
      if(r.empty() || r.rfind("CDE", 0) == 0 || !t) continue;
      auto &h = perp[r][t / 3600 * 3600];
      h.first = j.contains("funding_rate") && j["funding_rate"].is_number() ? j["funding_rate"].get<double>() : NAN;
      h.second = j.contains("open_interest") && j["open_interest"].is_number() ? j["open_interest"].get<double>() : NAN;
    }
  }
  ojson perps = ojson::object();
  for(auto &kv : perp) {
    auto &m = kv.second;
    if(m.empty()) continue;
    double f = m.rbegin()->second.first, oi = m.rbegin()->second.second;
    std::vector<double> fs;
    for(auto &h : m) if(h.first > m.rbegin()->first - 72 * 3600 && h.second.first == h.second.first) fs.push_back(h.second.first);
    ojson p = ojson::object();
    p["funding_per_hour"] = f == f ? ojson(f) : ojson(nullptr);
    if(fs.size() >= 24 && f == f) {
      double mean = 0, var = 0;
      for(double x : fs) mean += x;
      mean /= fs.size();
      for(double x : fs) var += (x - mean) * (x - mean);
      double sd = std::sqrt(var / (fs.size() - 1));
      p["funding_z_72h"] = sd > 0 ? ojson(std::round(100 * (f - mean) / sd) / 100) : ojson(nullptr);
    }
    double prev = NAN;                                   // the open interest value before the newest daily change
    for(auto it = m.rbegin(); it != m.rend(); ++it)
      if(it->second.second == it->second.second && it->second.second != oi) { prev = it->second.second; break; }
    p["open_interest"] = oi == oi ? ojson(oi) : ojson(nullptr);
    p["oi_daily_change_pct"] = prev > 0 && oi == oi ? ojson(std::round(10000 * (oi / prev - 1)) / 100) : ojson(nullptr);
    perps[kv.first + "-USD"] = p;
  }
  out["perps"] = perps;
  // order flow of the followed coins: the last hour
  ojson flow = ojson::object();
  std::string day = clock::day_string(today);
  std::error_code ec;
  for(const char *kind : {"trades", "books"}) {
    std::string dir = main + "/var/oca_market/" + kind + "/" + day;
    if(!std::filesystem::is_directory(dir, ec)) continue;
    for(auto &e : std::filesystem::directory_iterator(dir, ec)) {
      std::string prod = e.path().stem().string();
      std::stringstream ss(tail_lines(e.path().string(), 40));
      std::string line;
      double sum = 0; int n = 0;
      while(std::getline(ss, line)) {
        ojson j = ojson::parse(line, nullptr, false);
        if(!j.is_object() || now - utc(j.value("time", "")) > 3600) continue;
        if(std::string(kind) == "trades" && j.contains("buy_share") && j["buy_share"].is_number()) { sum += j["buy_share"].get<double>(); n++; }
        if(std::string(kind) == "books" && j.value("bid_depth_2pct_usd", 0.0) > 0 && j.value("ask_depth_2pct_usd", 0.0) > 0) {
          sum += std::log(j["bid_depth_2pct_usd"].get<double>() / j["ask_depth_2pct_usd"].get<double>()); n++;
        }
      }
      if(!n) continue;
      if(std::string(kind) == "trades") flow[prod]["buy_share_1h"] = std::round(1000 * sum / n) / 1000;
      else flow[prod]["book_bid_ask_ratio_1h"] = std::round(100 * std::exp(sum / n)) / 100;
    }
  }
  out["order_flow"] = flow;
  // BTC's last 4 closed hourly bars
  std::vector<std::pair<int64_t, double>> btc;
  for(int64_t d = today - 1; d <= today; d++) {
    std::ifstream in(main + "/var/oca_market/candles/ONE_HOUR/" + clock::day_string(d) + "/BTC-USD.jsonl");
    std::string line;
    while(std::getline(in, line)) {
      ojson j = ojson::parse(line, nullptr, false);
      if(!j.is_object() || !j.contains("close") || !j["close"].is_number()) continue;
      int64_t t = utc(j.value("start", ""));
      if(t && t + 3600 <= now) btc.push_back({t, j["close"].get<double>()});
    }
  }
  std::sort(btc.begin(), btc.end());
  if(btc.size() >= 5) out["btc_change_4h_pct"] = std::round(10000 * (btc.back().second / btc[btc.size() - 5].second - 1)) / 100;
  // token unlocks the owner keeps ($OCA_DATA/etc/oca_unlocks.json)
  ojson u;
  { std::ifstream in(main + "/etc/oca_unlocks.json"); if(in) u = ojson::parse(in, nullptr, false); }
  if(u.is_object() && u.contains("unlocks")) out["token_unlocks"] = u["unlocks"];
  return out.dump(1) + "\n";
}

// 12/21: the core's own learning database: its own lines of the shared learning file, the newest n
inline std::string own_learning(const std::string &main, const std::string &core, size_t n) {
  std::vector<std::string> keep;
  std::stringstream ss(slurp(lessons_path(main)));
  std::string line, want = "\"core\":\"" + core + "\"";
  while(std::getline(ss, line)) if(line.find(want) != std::string::npos) keep.push_back(line);
  std::string out;
  for(size_t i = keep.size() > n ? keep.size() - n : 0; i < keep.size(); i++) out += keep[i] + "\n";
  return out;
}

// 12/21 (personal: "Really need the AI trader to do some out of the box thinking"): what every OCA book has earned
// (var/oca_scoreboard/books.json, the nightly scoreboard) and every core's winter book per setup (closed trades)
inline std::string books_scoreboard(const std::string &main) {
  ojson out = ojson::object();
  ojson b = ojson::parse(slurp(main + "/var/oca_scoreboard/books.json"), nullptr, false);
  if(!b.is_discarded()) out["books"] = b;
  ojson w = ojson::object();
  std::vector<std::pair<std::string, std::string>> roots{{"public", main}};
  std::error_code ec;
  if(std::filesystem::is_directory(main + "/cores", ec))
    for(auto &e : std::filesystem::directory_iterator(main + "/cores", ec))
      if(e.is_directory()) roots.push_back({e.path().filename().string(), e.path().string()});
  for(auto &r : roots) {
    std::string dir = r.second + "/trading/coinbase/virtual_winter";
    if(!std::filesystem::is_directory(dir, ec)) continue;
    std::vector<std::string> files;
    for(auto &e : std::filesystem::directory_iterator(dir, ec)) { std::string n = e.path().filename().string(); if(n.size() == 16 && n.substr(10) == ".jsonl") files.push_back(e.path().string()); }
    std::sort(files.begin(), files.end());
    ojson setups = ojson::object();
    for(auto &f : files) {
      std::stringstream ss(slurp(f));
      std::string line;
      while(std::getline(ss, line)) {
        ojson e = ojson::parse(line, nullptr, false);
        if(!e.is_object() || e.value("event", "") != "closed" || !e.contains("net") || !e["net"].is_number()) continue;
        std::string k = e.value("setup", "?");
        if(!setups.contains(k)) setups[k] = ojson{{"trades", 0}, {"won", 0}, {"net", 0.0}, {"first", f.substr(f.size() - 16, 10)}};
        ojson &x = setups[k];
        double net = e["net"].get<double>();
        x["trades"] = x["trades"].get<int>() + 1;
        if(net > 0) x["won"] = x["won"].get<int>() + 1;
        x["net"] = std::round((x["net"].get<double>() + net) * 100) / 100;
      }
    }
    if(!setups.empty()) w[r.first] = setups;
  }
  out["winter_by_setup"] = w;
  out["note"] = "books: each core's books since it started, marked to market, net of fees (virtual = CIP day trader, virtual_futures = "
                "shorts, virtual_tam / virtual_fam = hold traders); winter_by_setup: each core's perps book per setup (trend_short, "
                "flush_long, funding_short, ai_short), closed trades net of fees";
  return out.dump(1) + "\n";
}

// 12/21: what the levels of the core's own entries did after it named them (today's and yesterday's plans, the newest
// 40 distinct product/side/level): reached or not, the first of target and stop after the touch, and the price now,
// from the 5 minute candles (var/oca_market/candles/FIVE_MINUTE/<UTC day>/<product>.jsonl)
inline std::string entry_levels_review(const std::string &root, const std::string &main, const std::string &day) {
  struct Lvl { std::string product, side, at; double level = 0, stop = 0, target = 0; int named = 0; };
  std::map<std::string, Lvl> lv;
  std::vector<std::string> order;
  int64_t d0 = 0;
  { int y, m, dd; if(sscanf(day.c_str(), "%d-%d-%d", &y, &m, &dd) == 3) d0 = clock::days_from_civil(y, (unsigned)m, (unsigned)dd); }
  for(int64_t dd : {d0 - 1, d0}) {
    std::string dname = clock::day_string(dd);
    std::stringstream ss(slurp(folder(root, dname) + "/decisions.jsonl"));
    std::string line;
    while(std::getline(ss, line)) {
      ojson r = ojson::parse(line, nullptr, false);
      if(!r.is_object() || r.value("point", "") != "trade_plan" || !r.contains("entries") || !r["entries"].is_array()) continue;
      for(auto &e : r["entries"]) {
        if(!e.is_object() || !e.contains("product") || !e["product"].is_string()) continue;
        std::string side = e.value("side", std::string("long"));
        const char *lk = side == "short" ? "sell" : "buy";
        if(!e.contains(lk) || !e[lk].is_number() || !e.contains("stop") || !e["stop"].is_number() || !e.contains("target") || !e["target"].is_number()) continue;
        double level = e[lk].get<double>();
        char kb[64]; snprintf(kb, sizeof kb, "%.8g", level);
        std::string key = e["product"].get<std::string>() + "|" + side + "|" + kb;
        auto it = lv.find(key);
        if(it == lv.end()) {
          Lvl l; l.product = e["product"].get<std::string>(); l.side = side; l.level = level; l.stop = e["stop"].get<double>();
          l.target = e["target"].get<double>(); l.at = r.value("time", std::string()); l.named = 1;
          lv[key] = l; order.push_back(key);
        } else it->second.named++;
      }
    }
  }
  if(order.size() > 40) order.erase(order.begin(), order.end() - 40);
  std::map<std::string, std::vector<ojson>> bars;   // product -> bars (yesterday's and today's UTC files, and tomorrow's for late ET)
  auto bars_of = [&](const std::string &prod) -> std::vector<ojson> & {
    auto it = bars.find(prod);
    if(it != bars.end()) return it->second;
    std::vector<ojson> &v = bars[prod];
    for(int64_t dd : {d0 - 1, d0, d0 + 1}) {
      std::stringstream ss(slurp(main + "/var/oca_market/candles/FIVE_MINUTE/" + clock::day_string(dd) + "/" + prod + ".jsonl"));
      std::string line;
      while(std::getline(ss, line)) { ojson b = ojson::parse(line, nullptr, false); if(b.is_object() && b.contains("start") && b["start"].is_string()) v.push_back(b); }
    }
    std::sort(v.begin(), v.end(), [](const ojson &a, const ojson &b) { return a["start"].get<std::string>() < b["start"].get<std::string>(); });
    return v;
  };
  ojson out = ojson::array();
  for(auto &k : order) {
    Lvl &l = lv[k];
    // the plan time is US Eastern "YYYY-MM-DDTHH:MM:SS"; the candles are UTC "...Z": compare in UTC
    std::string from_utc;
    { int y, m, dd, h, mi, se;
      if(sscanf(l.at.c_str(), "%d-%d-%dT%d:%d:%d", &y, &m, &dd, &h, &mi, &se) == 6) {
        int64_t local = clock::days_from_civil(y, (unsigned)m, (unsigned)dd) * 86400 + h * 3600 + mi * 60 + se;
        int64_t utc = local;
        for(int off = 4; off <= 5; off++) { int64_t t = local + off * 3600; if(clock::to_et(t).minute_of_day() == h * 60 + mi) { utc = t; break; } }
        time_t tt = (time_t)utc; struct tm g; gmtime_r(&tt, &g); char b[32]; strftime(b, sizeof b, "%Y-%m-%dT%H:%M:%SZ", &g); from_utc = b;
      } }
    bool sh = l.side == "short";
    std::string touched, first;
    double best = sh ? -1e300 : 1e300, last = 0;
    for(auto &b : bars_of(l.product)) {
      if(b["start"].get<std::string>() < from_utc) continue;
      double hi = b.value("high", 0.0), lo = b.value("low", 0.0);
      last = b.value("close", last);
      if(touched.empty()) {
        best = sh ? std::max(best, hi) : std::min(best, lo);
        if(sh ? hi >= l.level : lo <= l.level) touched = b["start"].get<std::string>();
        else continue;
      }
      if(first.empty()) {
        bool stop_hit = sh ? hi >= l.stop : lo <= l.stop, tgt_hit = sh ? lo <= l.target : hi >= l.target;
        if(stop_hit && b["start"].get<std::string>() != touched) first = "stop";
        else if(stop_hit) first = "stop (same bar as the touch)";
        else if(tgt_hit) first = "target";
      }
    }
    ojson x{{"product", l.product}, {"side", l.side}, {"level", l.level}, {"stop", l.stop}, {"target", l.target}, {"first_named", l.at},
            {"plans_naming_it", l.named}};
    if(touched.empty()) {
      x["reached"] = false;
      if(best > -1e299 && best < 1e299 && l.level > 0) x["closest_pct_away"] = std::round(std::fabs(best - l.level) / l.level * 10000) / 100;
    } else {
      x["reached"] = true; x["touched_utc"] = touched; x["then"] = first.empty() ? "neither yet" : first;
    }
    if(last > 0) x["price_now"] = last;
    out.push_back(x);
  }
  return out.dump(1) + "\n";
}

// 12/21: the core's own research log (agent/experiments.jsonl, appended from each plan's "experiments")
inline std::string experiments_path(const std::string &root) { return root + "/agent/experiments.jsonl"; }

// the judgment inputs into agent/<day>/inputs/ (agent.py copy_inputs)
inline std::vector<std::string> copy_inputs(const std::string &root, const std::string &main, const std::string &day, const std::string &fold) {
  std::string d = fold + "/inputs";
  std::filesystem::create_directories(d);
  std::vector<std::string> out;
  auto put = [&](const std::string &name, const std::string &text) {
    if(text.empty()) return;
    std::ofstream f(d + "/" + name, std::ios::binary);
    f << text;
    out.push_back(name);
  };
  put("market_regime.json", slurp(main + "/var/oca_market/regime.json"));
  put("news_breaking.json", slurp(main + "/var/oca_news/breaking.json"));
  put("peak_hours.csv", slurp(root + "/screeners/cip/reports/cip_peak_hours.csv"));
  put("learning.jsonl", tail_lines(root + "/screeners/cip/validation/learning.jsonl", 200));
  std::string sim, line;
  { std::stringstream ss(slurp(root + "/trading/coinbase/virtual/" + day + ".jsonl"));
    while(std::getline(ss, line)) if(line.find("\"similar_setups\"") != std::string::npos) sim += line + "\n"; }
  put("similar_today.jsonl", sim);
  std::string pr, pdir = main + "/var/oca_market/trades/" + day;
  std::error_code ec;
  if(std::filesystem::is_directory(pdir, ec)) {
    std::vector<std::string> names;
    for(auto &e : std::filesystem::directory_iterator(pdir, ec)) names.push_back(e.path().filename().string());
    std::sort(names.begin(), names.end());
    for(auto &n : names) pr += tail_lines(pdir + "/" + n, 1);
  }
  put("prints_today.jsonl", pr);
  put("cone.json", slurp(main + "/var/oca_cone/forecast_model.json"));
  put("patterns.json", slurp(main + "/var/oca_patterns/study.json"));
  put("osa_events.jsonl", osa_bus_jsonl((double)time(nullptr) - 86400.0, 200));   // the OSA event bus, last 24 hours (12/08)
  put("books_scoreboard.json", books_scoreboard(main));                            // 12/21: what every book earned
  put("entry_levels_review.json", entry_levels_review(root, main, day));           // 12/21: what its own levels did
  put("experiments.jsonl", tail_lines(experiments_path(root), 80));                // 12/21: its research log
  put("early_signals.json", early_signals_json(main));                              // order flow, funding, OI, BTC 4h, unlocks (12/08)
  return out;
}

// the inputs of 11/25: the report card, the shared lessons and the news database per product
inline void copy_feedback_inputs(const std::string &root, const std::string &main, const std::string &day, const std::string &fold, const ojson &ctx) {
  std::string d = fold + "/inputs";
  std::filesystem::create_directories(d);
  auto put = [&](const std::string &name, const std::string &text) { std::ofstream f(d + "/" + name, std::ios::binary); f << text; };
  put("feedback.json", feedback_json(root, day, policy_on(root)));      // a policy core: today's trades too
  put("agent_lessons.jsonl", tail_lines(lessons_path(main), 60));
  // 12/21 (personal: "In OSA I suggested a learning database for the AI cores"; OSA 1a6fc9a, 12/07: "each AI core should have
  // its own learning database"): every line of the shared learning file that is this core's own (its lessons, its
  // closed trades with their entry reasons, its hold plans' lessons), the newest 500, as my_learning.jsonl
  put("my_learning.jsonl", own_learning(main, root == main ? std::string("public") : std::filesystem::path(root).filename().string(), 500));
  put("news_by_product.json", news_by_product(main, day, context_products(ctx)));
}

// (status, why, drops): a pick_review/1 for the context's day naming only listed products
inline std::string check(const ojson &d, const ojson &ctx, std::string &why, std::map<std::string, std::string> &drops) {
  drops.clear();
  if(!d.is_object()) { why = "no decision (missing or not JSON)"; return "refused"; }
  if(!d.contains("schema") || d["schema"] != "pick_review/1") { why = "schema is not pick_review/1"; return "refused"; }
  if(!d.contains("day") || d["day"] != ctx["day"]) { why = "day " + (d.contains("day") ? py_repr_ojson(d["day"]) : std::string("None")) + " is not " + ctx["day"].get<std::string>(); return "refused"; }
  std::set<std::string> listed;
  for(auto &p : ctx["picks"]) listed.insert(p["Product"].get<std::string>());
  if(d.contains("drop") && d["drop"].is_array())
    for(auto &x : d["drop"]) {
      if(!x.is_object() || !x.contains("product") || !x["product"].is_string()) { why = "a drop without a product"; drops.clear(); return "refused"; }
      std::string p = x["product"].get<std::string>();
      if(!listed.count(p)) { why = p + " is not on the list"; drops.clear(); return "refused"; }
      std::string r = x.contains("reason") && x["reason"].is_string() ? x["reason"].get<std::string>() : "";
      drops[p] = py_slice(r, 200);
    }
  if(d.contains("keep") && !d["keep"].is_null()) {
    bool bad = !d["keep"].is_array();
    if(!bad) for(auto &k : d["keep"]) if(!k.is_string() || !listed.count(k.get<std::string>())) bad = true;
    if(bad) { why = "keep names a product not on the list"; drops.clear(); return "refused"; }
  }
  why = d.contains("reason") && d["reason"].is_string() ? py_slice(d["reason"].get<std::string>(), 300) : "";
  return "applied";
}

// a boolean key of the context's your_settings (a policy core's trade settings), false when missing
inline bool setting_on(const ojson &ctx, const char *k) {
  return ctx.contains("your_settings") && ctx["your_settings"].is_object() && ctx["your_settings"].contains(k) &&
         ctx["your_settings"][k].is_boolean() && ctx["your_settings"][k].get<bool>();
}

// (status, why, entries, notes): a trade_plan/1 (agent.py check_trade_plan)
inline std::string check_trade_plan(const ojson &d, const ojson &ctx, std::string &why, ojson &entries, ojson &notes) {
  entries = ojson::array(); notes = ojson::array();
  if(!d.is_object()) { why = "no decision (missing or not JSON)"; return "refused"; }
  if(!d.contains("schema") || d["schema"] != "trade_plan/1") { why = "schema is not trade_plan/1"; return "refused"; }
  if(!d.contains("day") || d["day"] != ctx["day"]) { why = "day " + (d.contains("day") ? py_repr_ojson(d["day"]) : std::string("None")) + " is not " + ctx["day"].get<std::string>(); return "refused"; }
  // ai_shorts (12/09): a core whose owner turned shorts on may also plan shorts ("side" long, short or both)
  bool shorts = setting_on(ctx, "ai_shorts");
  if(d.contains("side") && d["side"] != "long" && !(shorts && (d["side"] == "short" || d["side"] == "both"))) {
    why = shorts ? "side must be long, short or both" : "side must be long"; return "refused";
  }
  if(!d.contains("entries") || !d["entries"].is_array()) { why = "entries must be a list"; return "refused"; }
  // ai_no_rules (owner 12/08: "no rules, restrictions, or limits"): any Coinbase product, any number of entries
  bool free_ai = setting_on(ctx, "ai_no_rules");
  std::set<std::string> perps;                   // the coins with a Coinbase perpetual future (shorts only there)
  if(ctx.contains("short_products") && ctx["short_products"].is_array())
    for(auto &x : ctx["short_products"]) if(x.is_string()) perps.insert(x.get<std::string>());
  std::set<std::string> listed, seen;
  for(auto &p : ctx["picks"]) listed.insert(p["Product"].get<std::string>());
  if(ctx.contains("candidates")) for(auto &p : ctx["candidates"]) listed.insert(p["Product"].get<std::string>());
  if(ctx.contains("today_list")) for(auto &p : ctx["today_list"]) if(p.is_string()) listed.insert(p.get<std::string>());
  for(auto &e : d["entries"]) {
    if(!e.is_object() || !e.contains("product") || !e["product"].is_string()) { notes.push_back("an entry without a product left out"); continue; }
    std::string p = upper_strip(e["product"].get<std::string>()), bad;
    std::map<std::string, double> nums;
    bool is_short = e.contains("side") && e["side"] == "short";
    if(e.contains("side") && e["side"] != "long" && !is_short) { notes.push_back(p + " left out: side must be long or short"); continue; }
    if(is_short) {                                // a short (12/09): sell, stop, target with target < sell < stop
      if(!shorts) { notes.push_back(p + " left out: shorts are off for this core (ai_shorts)"); continue; }
      if(!product_ok(p)) bad = "not a product id";
      else if(!perps.count(p)) bad = "no Coinbase perpetual future to short it with";
      bool cover = e.contains("cover") && e["cover"].is_boolean() && e["cover"].get<bool>();
      if(bad.empty() && !cover) {
        for(const char *k : {"sell", "stop", "target"}) {
          if(!e.contains(k) || !e[k].is_number() || e[k].is_boolean() || !(e[k].get<double>() > 0)) { if(bad.empty()) bad = std::string(k) + " must be a price above 0"; }
          else nums[k] = e[k].get<double>();
        }
        if(bad.empty() && !(nums["target"] < nums["sell"] && nums["sell"] < nums["stop"])) bad = "a short needs target < sell < stop";
      }
      if(!bad.empty()) { notes.push_back(p + " short left out: " + bad); continue; }
      if(seen.count(p)) { notes.push_back(p + " listed twice, the first kept"); continue; }
      if(!free_ai && entries.size() >= TRADE_PLAN_MAX) { notes.push_back("more than " + std::to_string(TRADE_PLAN_MAX) + " entries, " + p + " left out"); continue; }
      seen.insert(p);
      ojson o = ojson::object();
      o["product"] = p; o["side"] = "short";
      if(cover) o["cover"] = true;
      else { o["sell"] = nums["sell"]; o["stop"] = nums["stop"]; o["target"] = nums["target"]; }
      o["reason"] = e.contains("reason") && e["reason"].is_string() ? py_slice(e["reason"].get<std::string>(), 200) : std::string();
      if(!cover && e.contains("dollars")) {
        if(e["dollars"].is_number() && !e["dollars"].is_boolean() && e["dollars"].get<double>() > 0) o["dollars"] = e["dollars"].get<double>();
        else notes.push_back(p + ": dollars must be a number above 0, left out (sized by the short book)");
      }
      if(!cover && e.contains("hold_hours")) {
        if(e["hold_hours"].is_number() && !e["hold_hours"].is_boolean() && e["hold_hours"].get<double>() > 0) o["hold_hours"] = e["hold_hours"].get<double>();
        else notes.push_back(p + ": hold_hours must be a number above 0, left out (held to its stop or target)");
      }
      entries.push_back(o);
      continue;
    }
    if(!product_ok(p)) bad = "not a product id";
    else if(!free_ai && !listed.count(p)) bad = ctx.contains("today_list") ? "not on the picks, the candidates or the today list" : "not on the picks or the candidates";
    for(const char *k : {"buy", "stop", "target"}) {
      if(!e.contains(k) || !e[k].is_number() || e[k].is_boolean() || !(e[k].get<double>() > 0)) { if(bad.empty()) bad = std::string(k) + " must be a price above 0"; }
      else nums[k] = e[k].get<double>();
    }
    if(bad.empty() && !(nums["stop"] < nums["buy"] && nums["buy"] < nums["target"])) bad = "needs stop < buy < target";
    if(!bad.empty()) { notes.push_back(p + " left out: " + bad); continue; }
    if(seen.count(p)) { notes.push_back(p + " listed twice, the first kept"); continue; }
    if(!free_ai && entries.size() >= TRADE_PLAN_MAX) { notes.push_back("more than " + std::to_string(TRADE_PLAN_MAX) + " entries, " + p + " left out"); continue; }
    seen.insert(p);
    ojson o = ojson::object();
    o["product"] = p; o["buy"] = nums["buy"]; o["stop"] = nums["stop"]; o["target"] = nums["target"];
    o["reason"] = e.contains("reason") && e["reason"].is_string() ? py_slice(e["reason"].get<std::string>(), 200) : std::string();
    // 11/27: the entry's own size in USD (a policy core; the trader keeps it within the cash and the agent's caps)
    if(e.contains("dollars")) {
      if(e["dollars"].is_number() && !e["dollars"].is_boolean() && e["dollars"].get<double>() > 0) o["dollars"] = e["dollars"].get<double>();
      else notes.push_back(p + ": dollars must be a number above 0, left out (sized by the trader)");
    }
    entries.push_back(o);
  }
  why = d.contains("reason") && d["reason"].is_string() ? py_slice(d["reason"].get<std::string>(), 300) : "";
  return "applied";
}


static const size_t LESSONS_MAX = 5;

// a decision's lessons (11/25): up to 5 {kind lesson|news, product, text}; empty when it has none
inline ojson parse_lessons(const ojson &d, ojson &notes) {
  ojson ls = ojson::array();
  if(!d.is_object() || !d.contains("lessons") || !d["lessons"].is_array()) return ls;
  for(auto &l : d["lessons"]) {
    if(ls.size() >= LESSONS_MAX) { notes.push_back("more than 5 lessons, the rest left out"); break; }
    std::string text = l.is_object() && l.contains("text") && l["text"].is_string() ? trim(l["text"].get<std::string>()) : "";
    if(text.empty()) { notes.push_back("a lesson without text left out"); continue; }
    std::string kind = l.contains("kind") && l["kind"].is_string() ? l["kind"].get<std::string>() : "lesson";
    if(kind != "lesson" && kind != "news") kind = "lesson";
    ojson prod = nullptr;
    if(l.contains("product") && l["product"].is_string() && !l["product"].get<std::string>().empty()) {
      std::string p = list_product(l["product"].get<std::string>());
      if(p.empty()) notes.push_back("a lesson's bad product left out");
      else prod = p;
    }
    ls.push_back(ojson{{"kind", kind}, {"product", prod}, {"text", py_slice(text, 300)}});
  }
  return ls;
}

// the shared lessons: every AI core reads them (inputs/agent_lessons.jsonl, the newest 60)
inline void share_lessons(const std::string &main, const std::string &core, const std::string &point, const ojson &ls, const std::string &time) {
  if(!ls.is_array() || ls.empty()) return;
  std::filesystem::create_directories(main + "/var/oca_agent_learning");
  std::ofstream f(lessons_path(main), std::ios::app | std::ios::binary);
  for(auto &l : ls) {
    ojson r = ojson::object();
    r["time"] = time; r["core"] = core; r["point"] = point; r["kind"] = l["kind"]; r["product"] = l["product"]; r["text"] = l["text"];
    f << r.dump(-1, ' ', false, ojson::error_handler_t::replace) << "\n";
  }
}

// guarded self-tuning (11/25): the settings a nightly review may change and their ranges
inline const std::vector<std::pair<std::string, std::pair<double, double>>> &SELF_TUNE_RANGES() {
  static const std::vector<std::pair<std::string, std::pair<double, double>>> r{
      {"max_risk_per_trade", {25, 100}}, {"max_open_positions", {1, 4}}, {"goal_trades_per_day", {1, 8}},
      {"max_position_dollars", {500, 6000}}, {"min_day_trade_score", {0, 90}}, {"max_spread_pct", {0.2, 1.0}},
      {"min_depth_usd", {10000, 100000}}};
  return r;
}
inline bool self_tune_on(const std::string &root) { struct stat st; return ::stat((root + "/etc/agent_self_tune.on").c_str(), &st) == 0; }
inline std::string regime_state(const std::string &main) {
  ojson r;
  return load(main + "/var/oca_market/regime.json", r) && r.is_object() && r.contains("state") && r["state"].is_string() ? r["state"].get<std::string>() : "";
}
// the file that sets a setting now: the regime overlay in use when it holds the key, else trade_settings.json
inline std::string tune_file(const std::string &root, const std::string &main, const std::string &key) {
  std::string st = regime_state(main), ov = root + "/trading/trade_settings_" + st + ".json";
  ojson o;
  if(!st.empty() && load(ov, o) && o.is_object() && o.contains(key)) return ov;
  return root + "/trading/trade_settings.json";
}
// the current values of the self-tune settings (the overlay in use over the file)
inline ojson tune_settings(const std::string &root, const std::string &main) {
  ojson out = ojson::object();
  for(auto &kv : SELF_TUNE_RANGES()) {
    ojson f;
    out[kv.first] = load(tune_file(root, main, kv.first), f) && f.is_object() && f.contains(kv.first) ? f[kv.first] : ojson(nullptr);
  }
  return out;
}

// (status, why, proposals, notes): a nightly_tune/1
inline bool self_tune_any_on(const std::string &root) { struct stat st; return ::stat((root + "/etc/agent_self_tune_any.on").c_str(), &st) == 0; }
// the {setting, value, reason} proposals of a list (a nightly_tune's proposals, a trade plan's settings): numbers
// only, or (any: etc/agent_self_tune_any.on) a number, true/false, text or a list
inline ojson parse_proposals(const ojson &list, ojson &notes, bool any) {
  ojson out = ojson::array();
  if(!list.is_array()) return out;
  for(auto &p : list) {
    bool val = p.is_object() && p.contains("value") &&
               ((p["value"].is_number() && !p["value"].is_boolean()) || (any && (p["value"].is_boolean() || p["value"].is_string() || p["value"].is_array())));
    if(!p.is_object() || !p.contains("setting") || !p["setting"].is_string() || !val) {
      notes.push_back(any ? "a proposal without a setting and a value left out" : "a proposal without a setting and a number left out"); continue;
    }
    out.push_back(ojson{{"setting", p["setting"]}, {"value", p["value"]},
                        {"reason", p.contains("reason") && p["reason"].is_string() ? py_slice(p["reason"].get<std::string>(), 300) : std::string()}});
  }
  return out;
}
inline std::string check_tune(const ojson &d, const ojson &ctx, std::string &why, ojson &proposals, ojson &notes, bool any = false) {
  proposals = ojson::array(); notes = ojson::array();
  if(!d.is_object()) { why = "no decision (missing or not JSON)"; return "refused"; }
  if(!d.contains("schema") || d["schema"] != "nightly_tune/1") { why = "schema is not nightly_tune/1"; return "refused"; }
  if(!d.contains("day") || d["day"] != ctx["day"]) { why = "day " + (d.contains("day") ? py_repr_ojson(d["day"]) : std::string("None")) + " is not " + ctx["day"].get<std::string>(); return "refused"; }
  if(d.contains("proposals")) proposals = parse_proposals(d["proposals"], notes, any);
  why = d.contains("reason") && d["reason"].is_string() ? py_slice(d["reason"].get<std::string>(), 300) : "";
  return "applied";
}

// applies a nightly review's proposals to the core's own settings: only with etc/agent_self_tune.on on a virtual
// ai_trader dev core, only SELF_TUNE_RANGES' settings inside their ranges; each changed file is backed up first
// (<file>.bak_self_tune_<stamp>) and every change logged in agent/<day>/self_tune.jsonl
// the trader's own check of a settings file with one change (oca_trader settings-check, the program next to this one or
// $OCA_TRADER_BIN): "" when it loads, else why not (11/27: an AI wrote downtrend_gate "on" and every trader cycle failed)
inline std::string trader_refuses(const ojson &file, const std::string &k, const ojson &v, const std::string &root) {
  std::string bin;
  const char *e = getenv("OCA_TRADER_BIN");
  if(e && *e) bin = e;
  else {
    char b[4096];
    ssize_t n = ::readlink("/proc/self/exe", b, sizeof b - 1);
    bin = (std::filesystem::path(n > 0 ? std::string(b, (size_t)n) : std::string(".")).parent_path() / "oca_trader").string();
  }
  struct stat st;
  if(::stat(bin.c_str(), &st) != 0) return "";       // no trader program here (a test): the trader checks at load
  ojson j = file;
  j[k] = v;
  std::string tmp = root + "/agent/.settings_check_" + std::to_string((long long)getpid()) + ".json";
  std::filesystem::create_directories(root + "/agent");
  { std::ofstream f(tmp, std::ios::binary); f << j.dump(1) << "\n"; }
  Child c = run_child({bin, "settings-check", "--settings-file", tmp}, root, 30);
  std::error_code ec;
  std::filesystem::remove(tmp, ec);
  if(c.timed_out) return "the trader's settings check timed out";
  if(c.rc == 0) return "";
  std::string m = c.out;
  while(!m.empty() && (m.back() == '\n' || m.back() == ' ')) m.pop_back();
  return "the trader refuses it: " + py_slice(m, 200);
}
// a setting the any-mode never changes: live_ keys, secret-like keys, the simulated account, fees and fills
inline std::string tune_key_refused(const std::string &k) {
  static const std::regex secret("(key|secret|token|password|account)", std::regex::icase);
  static const std::set<std::string> sim{"paper_cash", "goal_base_capital", "maker_fee_pct", "taker_fee_pct", "slippage_pct", "futures_fee_pct",
                                         "min_order_dollars", "max_api_errors", "peak_overlays"};
  if(k.empty() || k.rfind("live_", 0) == 0 || std::regex_search(k, secret)) return "not a setting it may change";
  if(k == "ai_shorts") return "the owner turns shorts on and off";
  if(k.rfind("virtual_", 0) == 0 || k.rfind("hold_", 0) == 0 || sim.count(k)) return "the simulated account, fees and fills stay as they are";
  return "";
}
inline ojson self_tune(const std::string &root, const std::string &main, const ojson &proposals, const std::string &time, const std::string &fold) {
  ojson res = ojson{{"applied", ojson::array()}, {"ignored", ojson::array()}};
  if(!self_tune_on(root)) return ojson{{"off", "self-tuning is off (etc/agent_self_tune.on)"}};
  bool any = self_tune_any_on(root);
  std::map<std::string, ojson> files;
  for(auto &p : proposals) {
    std::string k = p["setting"].get<std::string>();
    const std::pair<double, double> *rg = nullptr;
    for(auto &kv : SELF_TUNE_RANGES()) if(kv.first == k) rg = &kv.second;
    if(any) {      // etc/agent_self_tune_any.on (owner 11/27): any setting a file holds, its own type, no range
      std::string path = tune_file(root, main, k);
      if(!files.count(path)) { ojson j; if(!load(path, j) || !j.is_object()) j = ojson::object(); files[path] = j; }
      ojson &j = files[path];
      const ojson &v = p["value"];
      std::string why = tune_key_refused(k);
      if(why.empty() && !j.contains(k)) why = "not in the settings file";
      ojson old = j.contains(k) ? j[k] : ojson(nullptr);
      if(why.empty() && old.is_object()) why = "not a setting it may change";
      bool same = old.is_null() || (old.is_number() && v.is_number() && !v.is_boolean() && !old.is_boolean()) || (old.is_boolean() && v.is_boolean()) ||
                  (old.is_string() && v.is_string()) || (old.is_array() && v.is_array());
      if(why.empty() && !same) why = "not the setting's type";
      ojson nv = v;
      if(why.empty() && old.is_number_integer() && v.is_number()) nv = ojson((long long)std::llround(v.get<double>()));
      if(why.empty() && old == nv) why = "already " + nv.dump();
      if(why.empty()) why = trader_refuses(j, k, nv, root);     // a value the trader cannot load never reaches the file
      if(!why.empty()) { res["ignored"].push_back(ojson{{"setting", k}, {"why", why}}); continue; }
      j[k] = nv;
      res["applied"].push_back(ojson{{"setting", k}, {"file", std::filesystem::path(path).filename().string()}, {"old", old}, {"new", nv}, {"reason", p["reason"]}});
      continue;
    }
    if(!rg) { res["ignored"].push_back(ojson{{"setting", k}, {"why", "not a self-tune setting"}}); continue; }
    double x = p["value"].get<double>();
    if(x < rg->first || x > rg->second) {
      res["ignored"].push_back(ojson{{"setting", k}, {"why", "outside " + fmt_g(rg->first) + "-" + fmt_g(rg->second)}}); continue;
    }
    std::string path = tune_file(root, main, k);
    if(!files.count(path)) { ojson j; if(!load(path, j) || !j.is_object()) j = ojson::object(); files[path] = j; }
    ojson &j = files[path];
    ojson old = j.contains(k) ? j[k] : ojson(nullptr);
    bool whole = k == "max_open_positions" || k == "goal_trades_per_day" || k == "min_depth_usd";
    ojson nv = whole ? ojson((long long)std::llround(x)) : ojson(x);
    if(old == nv) { res["ignored"].push_back(ojson{{"setting", k}, {"why", "already " + nv.dump()}}); continue; }
    j[k] = nv;
    res["applied"].push_back(ojson{{"setting", k}, {"file", std::filesystem::path(path).filename().string()}, {"old", old}, {"new", nv}, {"reason", p["reason"]}});
  }
  if(res["applied"].empty()) return res;
  std::string stamp;
  for(char c : time.substr(0, 19)) { if(c == 'T') stamp += '_'; else if(isdigit((unsigned char)c)) stamp += c; }
  ojson backups = ojson::array();
  for(auto &kv : files) {
    bool touched = false;
    for(auto &a : res["applied"]) if(a["file"] == std::filesystem::path(kv.first).filename().string()) touched = true;
    if(!touched) continue;
    std::error_code ec;
    if(std::filesystem::exists(kv.first, ec)) {
      std::filesystem::copy_file(kv.first, kv.first + ".bak_self_tune_" + stamp, std::filesystem::copy_options::overwrite_existing, ec);
      backups.push_back(kv.first + ".bak_self_tune_" + stamp);
    }
    { std::ofstream f(kv.first + ".tmp", std::ios::binary); f << kv.second.dump(1) << "\n"; }
    std::filesystem::rename(kv.first + ".tmp", kv.first, ec);
  }
  std::filesystem::create_directories(fold);
  std::ofstream log(fold + "/self_tune.jsonl", std::ios::app | std::ios::binary);
  log << ojson{{"time", time}, {"applied", res["applied"]}, {"ignored", res["ignored"]}, {"backups", backups}}.dump() << "\n";
  return res;
}

// ---- the agent's own policy (owner 11/27: "the agents must develop their own trading plans, risk strategies and
// trading caps"): with etc/agent_policy.on, agent/policy.json is the agent's, written and revised only by it
// the CIP policy (agent/policy.json), or a hold model's (agent/policy_tam.json, agent/policy_fam.json)
inline std::string policy_path(const std::string &root, const std::string &model = "") {
  return root + "/agent/policy" + (model.empty() ? std::string() : "_" + model) + ".json";
}
// the caps the trader enforces, every one optional (a missing cap: no limit but the account's cash)
inline const std::vector<std::string> &POLICY_CAPS() {
  static const std::vector<std::string> k{"max_position_dollars", "max_risk_per_trade", "max_open_positions", "max_daily_loss",
                                          "max_trades_per_day", "max_losses_per_day", "max_total_exposure"};
  return k;
}
inline const std::vector<std::string> &POLICY_TEXT() {
  static const std::vector<std::string> k{"trading_plan", "risk_strategy", "stop_method", "exit_method", "sizing_method"};
  return k;
}
inline ojson load_policy(const std::string &root, const std::string &model = "") {
  ojson p;
  if(!load(policy_path(root, model), p) || !p.is_object()) p = ojson::object();
  if(!p.contains("caps") || !p["caps"].is_object()) p["caps"] = ojson::object();
  if(!p.contains("history") || !p["history"].is_array()) p["history"] = ojson::array();
  return p;
}
// a decision's "policy" {trading_plan, risk_strategy, stop_method, exit_method, sizing_method (text), caps {name:
// number > 0, or null to drop it}, reason}: merged into agent/policy.json with a dated history line; the record of
// what changed ({} when nothing did)
inline ojson apply_policy(const std::string &root, const ojson &d, const std::string &point, const std::string &time, ojson &notes,
                          const std::string &model = "") {
  if(!policy_on(root) || !d.is_object() || !d.contains("policy") || !d["policy"].is_object()) return ojson::object();
  const ojson &u = d["policy"];
  ojson p = load_policy(root, model), changes = ojson::object();
  for(auto &k : POLICY_TEXT())
    if(u.contains(k)) {
      if(!u[k].is_string()) { notes.push_back("policy " + k + " is not text, left as it was"); continue; }
      std::string v = py_slice(u[k].get<std::string>(), 1500);
      if(!p.contains(k) || p[k] != v) { changes[k] = v; p[k] = v; }
    }
  if(u.contains("caps") && u["caps"].is_object())
    for(auto &kv : u["caps"].items()) {
      const std::string &k = kv.key();
      if(std::find(POLICY_CAPS().begin(), POLICY_CAPS().end(), k) == POLICY_CAPS().end()) { notes.push_back("policy cap " + k + " is not a cap the trader knows"); continue; }
      const ojson &v = kv.value();
      if(v.is_null()) { if(p["caps"].contains(k)) { p["caps"].erase(k); changes["caps." + k] = nullptr; } continue; }
      if(!v.is_number() || v.is_boolean() || !(v.get<double>() > 0)) { notes.push_back("policy cap " + k + " must be a number above 0 or null"); continue; }
      ojson nv = (k == "max_open_positions" || k == "max_trades_per_day" || k == "max_losses_per_day") ? ojson((long long)std::llround(v.get<double>())) : ojson(v.get<double>());
      if(!p["caps"].contains(k) || p["caps"][k] != nv) { p["caps"][k] = nv; changes["caps." + k] = nv; }
    }
  if(changes.empty()) return changes;
  std::string reason = u.contains("reason") && u["reason"].is_string() ? py_slice(u["reason"].get<std::string>(), 300) : "";
  p["updated"] = time;
  p["history"].push_back(ojson{{"time", time}, {"point", point}, {"reason", reason}, {"changes", changes}});
  while(p["history"].size() > 200) p["history"].erase(p["history"].begin());
  std::filesystem::create_directories(root + "/agent");
  std::string path = policy_path(root, model);
  { std::ofstream f(path + ".tmp", std::ios::binary); f << p.dump(1) << "\n"; }
  std::error_code ec;
  std::filesystem::rename(path + ".tmp", path, ec);
  return changes;
}
// the policy as the agent sees it: its newest 20 history lines
inline ojson policy_view(const std::string &root, const std::string &model = "") {
  ojson p = load_policy(root, model);
  ojson h = ojson::array();
  for(size_t i = p["history"].size() > 20 ? p["history"].size() - 20 : 0; i < p["history"].size(); i++) h.push_back(p["history"][i]);
  p["history"] = h;
  return p;
}
// the virtual account the agent trades: its start cash and cash now (trading/coinbase/virtual/account.json)
inline ojson account_view(const std::string &root) {
  ojson a, o = ojson::object();
  if(load(root + "/trading/coinbase/virtual/account.json", a) && a.is_object()) {
    for(const char *k : {"start_cash", "cash"}) o[k] = a.contains(k) ? a[k] : ojson(nullptr);
    o["positions"] = a.contains("positions") ? a["positions"] : ojson::object();
  }
  o["mode"] = "virtual";
  return o;
}
// ---- AI shorts (12/09: the owner's ai_shorts key in the core's trade_settings.json): a policy core's trade plan may
// name shorts {product, side "short", sell, stop, target, dollars, hold_hours} on the coins with a Coinbase perpetual
// future; the core's short book (oca_winter cycle, trading/coinbase/virtual_winter, virtual perps, held past midnight)
// opens them at the sell price, works the stop and target and covers on {side "short", cover true}.
// the coins with a perpetual future in the newest futures day file of the last 4 days (oca_winter perp_roots)
inline std::vector<std::string> perp_products(const std::string &main) {
  std::set<std::string> out;
  int64_t today = clock::oca_day((int64_t)time(nullptr));
  for(int64_t d = today; d >= today - 3 && out.empty(); d--) {
    std::ifstream in(main + "/var/oca_market/futures/" + clock::day_string(d) + ".jsonl");
    std::string line;
    while(std::getline(in, line)) {
      ojson j = ojson::parse(line, nullptr, false);
      if(!j.is_object() || !j.value("perpetual", false) || j.value("trading_disabled", false) || !j.contains("root") || !j["root"].is_string()) continue;
      std::string r = j["root"].get<std::string>();
      if(r.rfind("CDE", 0) != 0) out.insert(r + "-USD");
    }
  }
  return std::vector<std::string>(out.begin(), out.end());
}
inline std::string short_book_dir(const std::string &root) { return root + "/trading/coinbase/virtual_winter"; }
// the short book as the agent sees it: cash, the open AI shorts and the last 20 closed AI shorts
inline ojson short_book_view(const std::string &root) {
  ojson a, o = ojson::object();
  if(!load(short_book_dir(root) + "/account.json", a) || !a.is_object()) a = ojson::object();
  for(const char *k : {"start_cash", "cash"}) o[k] = a.contains(k) ? a[k] : ojson(nullptr);
  ojson pos = ojson::object();
  if(a.contains("positions") && a["positions"].is_object())
    for(auto &kv : a["positions"].items()) if(kv.value().is_object() && kv.value().value("setup", "") == "ai_short") pos[kv.key()] = kv.value();
  o["positions"] = pos;
  ojson closed = ojson::array();
  std::vector<std::string> files;
  std::error_code ec;
  if(std::filesystem::is_directory(short_book_dir(root), ec))
    for(auto &e : std::filesystem::directory_iterator(short_book_dir(root), ec))
      if(e.path().extension() == ".jsonl") files.push_back(e.path().string());
  std::sort(files.begin(), files.end());
  for(size_t i = files.size() > 3 ? files.size() - 3 : 0; i < files.size(); i++) {
    std::ifstream in(files[i]);
    std::string line;
    while(std::getline(in, line)) {
      ojson j = ojson::parse(line, nullptr, false);
      if(j.is_object() && j.value("event", "") == "closed" && j.value("setup", "") == "ai_short") closed.push_back(j);
    }
  }
  ojson last = ojson::array();
  for(size_t i = closed.size() > 20 ? closed.size() - 20 : 0; i < closed.size(); i++) last.push_back(closed[i]);
  o["closed"] = last;
  o["mode"] = "virtual perps";
  return o;
}
// every closed AI short of the core, written once into the shared lessons (kind "outcome"), as record_outcomes
inline long long record_short_outcomes(const std::string &root, const std::string &main, const std::string &core, const std::string &time) {
  ojson seen;
  std::string sp = root + "/agent/short_outcomes_seen.json";
  if(!load(sp, seen) || !seen.is_object()) seen = ojson::object();
  std::vector<std::string> files;
  std::error_code ec;
  if(std::filesystem::is_directory(short_book_dir(root), ec))
    for(auto &e : std::filesystem::directory_iterator(short_book_dir(root), ec))
      if(e.path().extension() == ".jsonl") files.push_back(e.path().string());
  std::sort(files.begin(), files.end());
  long long n = 0;
  for(size_t i = files.size() > 3 ? files.size() - 3 : 0; i < files.size(); i++) {
    std::ifstream in(files[i]);
    std::string line;
    while(std::getline(in, line)) {
      ojson j = ojson::parse(line, nullptr, false);
      if(!j.is_object() || j.value("event", "") != "closed" || j.value("setup", "") != "ai_short") continue;
      std::string key = j.value("time", "") + "|" + j.value("product", "");
      if(seen.contains(key)) continue;
      double net = j.contains("net") && j["net"].is_number() ? j["net"].get<double>() : 0;
      std::string res = net > 0 ? "Win" : "Loss";
      std::string text = j.value("product", "") + " short " + res + ": sold " + fmt_g(j.value("entry", 0.0)) + ", covered " +
                         fmt_g(j.value("price", 0.0)) + ", net " + fmt_2(net) + " (" + j.value("how", "exit") + ")";
      if(!n) std::filesystem::create_directories(std::filesystem::path(lessons_path(main)).parent_path());
      std::ofstream f(lessons_path(main), std::ios::app | std::ios::binary);
      ojson rec{{"time", time}, {"core", core}, {"point", "outcome"}, {"kind", "outcome"}, {"product", j.value("product", "")},
                 {"day", j.value("time", "").substr(0, 10)}, {"side", "short"}, {"result", res}, {"net", std::round(net * 100) / 100},
                 {"text", text}};
      // 12/21: the entry's own reason (its experiment) and times, so the core's learning DB ties each result to its idea
      if(j.contains("reason") && j["reason"].is_string() && !j["reason"].get<std::string>().empty()) rec["entry_reason"] = py_slice(j["reason"].get<std::string>(), 400);
      if(j.contains("opened") && j["opened"].is_string()) rec["opened"] = j["opened"];
      rec["closed"] = j.value("time", "");
      f << rec.dump(-1, ' ', false, ojson::error_handler_t::replace) << "\n";
      seen[key] = time;
      n++;
    }
  }
  if(n) { std::filesystem::create_directories(root + "/agent"); std::ofstream s(sp + ".tmp", std::ios::binary); s << seen.dump(1) << "\n"; s.close(); std::filesystem::rename(sp + ".tmp", sp, ec); }
  return n;
}
// the core's trade settings as they stand (the regime overlay in use over trade_settings.json), without live_ keys
inline ojson settings_view(const std::string &root, const std::string &main) {
  ojson b, o;
  if(!load(root + "/trading/trade_settings.json", b) || !b.is_object()) b = ojson::object();
  std::string st = regime_state(main);
  if(!st.empty() && load(root + "/trading/trade_settings_" + st + ".json", o) && o.is_object()) for(auto &kv : o.items()) b[kv.key()] = kv.value();
  ojson out = ojson::object();
  for(auto &kv : b.items()) if(kv.key().rfind("live_", 0) != 0) out[kv.key()] = kv.value();
  return out;
}

// every closed trade of the core, written once into the shared lessons (kind "outcome") so every AI core reads how
// it ended (screeners/cip/trader/cip_trader_trades.csv; agent/outcomes_seen.json keeps the ones written)
inline long long record_outcomes(const std::string &root, const std::string &main, const std::string &core, const std::string &time) {
  auto rows = scoreboard::csv_rows(slurp(root + "/screeners/cip/trader/cip_trader_trades.csv"));
  if(rows.size() < 2) return 0;
  auto col = [&](const char *k) { for(size_t i = 0; i < rows[0].size(); i++) if(rows[0][i] == k) return (long)i; return -1L; };
  long cd = col("Day"), cp = col("Product"), cr = col("Result"), cn = col("Net"), cb = col("Avg_Buy"), cs = col("Avg_Sell"), ce = col("Exits"), cm = col("Entry");
  auto get = [&](size_t r, long c) { return c >= 0 && (size_t)c < rows[r].size() ? rows[r][c] : std::string(); };
  ojson seen;
  std::string sp = root + "/agent/outcomes_seen.json";
  if(!load(sp, seen) || !seen.is_object()) seen = ojson::object();
  long long n = 0;
  std::filesystem::create_directories(std::filesystem::path(lessons_path(main)).parent_path());
  std::ofstream f(lessons_path(main), std::ios::app | std::ios::binary);
  for(size_t r = 1; r < rows.size(); r++) {
    std::string res = get(r, cr);
    if(res != "Win" && res != "Loss") continue;         // Open: not closed yet
    std::string key = get(r, cd) + "|" + get(r, cp) + "|" + get(r, cm) + "|" + get(r, cb);
    if(seen.contains(key)) continue;
    double net = scoreboard::num_of(get(r, cn));
    std::string text = get(r, cp) + " " + res + ": bought " + get(r, cb) + ", sold " + get(r, cs) + ", net " + fmt_2(net) + " (" +
                       (get(r, ce).empty() ? std::string("exit") : get(r, ce)) + ")";
    f << ojson{{"time", time}, {"core", core}, {"point", "outcome"}, {"kind", "outcome"}, {"product", get(r, cp)}, {"day", get(r, cd)},
               {"result", res}, {"net", std::round(net * 100) / 100}, {"text", text}}.dump(-1, ' ', false, ojson::error_handler_t::replace) << "\n";
    seen[key] = time;
    n++;
  }
  if(n) { std::filesystem::create_directories(root + "/agent"); std::ofstream s(sp + ".tmp", std::ios::binary); s << seen.dump(1) << "\n"; s.close(); std::error_code ec; std::filesystem::rename(sp + ".tmp", sp, ec); }
  return n;
}

// the nightly review's context: the day's results, the self-tune settings now and their ranges
inline ojson tune_context(const std::string &root, const std::string &main, const std::string &et) {
  ojson c = context("nightly_tune", root, main, et);
  c.erase("picks");
  ojson rg = ojson::object();
  for(auto &kv : SELF_TUNE_RANGES()) rg[kv.first] = ojson::array({kv.second.first, kv.second.second});
  c["limits"] = limits(root);
  c["settings"] = tune_settings(root, main);
  c["ranges"] = rg;
  c["self_tune"] = self_tune_on(root);
  return c;
}

// a policy core's context (etc/agent_policy.on): its own policy, the account, its settings as they stand; its own
// caps stand in for the preset limits
inline void policy_context(ojson &c, const std::string &root, const std::string &main) {
  c["policy_mode"] = true;
  c["policy"] = policy_view(root);
  c["account"] = account_view(root);
  c["your_settings"] = settings_view(root, main);
  c["self_tune_any"] = self_tune_any_on(root);
  ojson lim = ojson::object();
  for(auto &k : POLICY_CAPS()) lim[k] = c["policy"]["caps"].contains(k) ? c["policy"]["caps"][k] : ojson(nullptr);
  lim["trade_plan_max"] = (long long)TRADE_PLAN_MAX;
  lim["note"] = "your own policy caps; a missing cap is no limit but the account's cash";
  c["limits"] = lim;
}

// ---- the hold models (TAM swing trades, FAM long holds; personal 11/27 "The new AI settings will apply to the TAM and
// FAM models"): a policy core's agent runs hold_plan at the model's own run times (the core's hold manager: TAM hourly,
// FAM every 4 hours, oca_run.sh tam|fam), reads the production model's picks, candidates and plans, its own hold book
// and its own hold policy (agent/policy_<model>.json), and names what to hold: {product, dollars, stop, target}. Its
// plans go to the core's screeners/<model>/reports/<model>_plans.json, which the core's hold trader follows on its
// virtual_<model> account (hold_trader.h: ai_dollars, the AI's stop and target). Caps enforced here: max_position_dollars,
// max_open_positions, max_total_exposure (from the hold policy).
static const size_t HOLD_PLAN_MAX = 10;
inline std::string hold_plans_path(const std::string &root, const std::string &model) { return root + "/screeners/" + model + "/reports/" + model + "_plans.json"; }
inline std::string hold_dir(const std::string &root, const std::string &model) { return root + "/trading/coinbase/virtual_" + model; }
inline ojson csv_objects(const std::string &path, size_t max_rows) {
  auto rows = scoreboard::csv_rows(slurp(path));
  ojson out = ojson::array();
  for(size_t r = 1; r < rows.size() && out.size() < max_rows; r++) {
    ojson o = ojson::object();
    for(size_t i = 0; i < rows[0].size() && i < rows[r].size(); i++) if(!rows[r][i].empty()) o[rows[0][i]] = rows[r][i];
    out.push_back(o);
  }
  return out;
}
// the hold book (hold_trader.h) as the agent sees it: each plan's coin, held, cost, proceeds, fees, net, open / closed
inline ojson hold_book_view(const std::string &root, const std::string &model) {
  ojson b, out = ojson::object();
  if(!load(hold_dir(root, model) + "/hold_book.json", b) || !b.is_object()) return out;
  for(auto &kv : b.items()) {
    const ojson &e = kv.value();
    if(!e.is_object()) continue;
    auto n = [&](const char *k) { return e.contains(k) && e[k].is_number() ? e[k].get<double>() : 0.0; };
    ojson o = ojson::object();
    for(const char *k : {"product", "held", "bought", "sold", "cost", "proceeds", "fees", "opened", "closed", "ai_dollars", "exit_reason"})
      if(e.contains(k)) o[k] = e[k];
    if(n("bought") > 0) o["net_closed_part"] = std::round((n("proceeds") - (n("sold") > 0 ? n("cost") * n("sold") / n("bought") : 0) - n("fees")) * 100) / 100;
    out[kv.key()] = o;
  }
  return out;
}
inline ojson hold_context(const std::string &root, const std::string &main, const std::string &model, const std::string &et) {
  ojson reg, acc, mp, own;
  if(!load(main + "/var/oca_market/regime.json", reg) || !reg.is_object()) reg = ojson::object();
  ojson c = ojson::object();
  c["point"] = "hold_plan"; c["model"] = model; c["day"] = et.substr(0, 10); c["now"] = et;
  c["model_about"] = model == "tam" ? "OCA TAM: swing trades held days to weeks" : "OCA FAM: long holds of the top coins by market cap, weeks to years";
  c["regime"] = reg;
  c["account"] = load(hold_dir(root, model) + "/account.json", acc) && acc.is_object() ? acc : ojson::object();
  c["account"]["mode"] = "virtual_" + model;
  c["book"] = hold_book_view(root, model);
  c["your_plans"] = load(hold_plans_path(root, model), own) && own.is_object() && own.contains("active") ? own["active"] : ojson::object();
  c["model_top10"] = csv_objects(main + "/screeners/" + model + "/reports/" + model + "_top10.csv", 10);
  c["model_candidates"] = csv_objects(main + "/screeners/" + model + "/reports/" + model + "_candidates.csv", 40);
  ojson mpa = ojson::object();
  if(load(hold_plans_path(main, model), mp) && mp.is_object() && mp.contains("active") && mp["active"].is_object())
    for(auto &kv : mp["active"].items()) {
      ojson o = ojson::object();
      for(const char *k : {"product", "status", "rating", "score", "issued_price", "entry_low", "entry_high", "stop", "targets", "held", "reasons", "warnings", "max_hold"})
        if(kv.value().contains(k)) o[k] = kv.value()[k];
      mpa[kv.key()] = o;
    }
  c["model_plans"] = mpa;
  c["policy_mode"] = true;
  c["policy"] = policy_view(root, model);
  ojson lim = ojson::object();
  for(const char *k : {"max_position_dollars", "max_open_positions", "max_total_exposure"})
    lim[k] = c["policy"]["caps"].contains(k) ? c["policy"]["caps"][k] : ojson(nullptr);
  lim["hold_plan_max"] = (long long)HOLD_PLAN_MAX;
  lim["note"] = "your own hold policy caps; a missing cap is no limit but the account's cash";
  c["limits"] = lim;
  return c;
}
// the coins a hold plan may name: the model's top 10, candidates and plans, and the coins the core holds or plans
inline std::set<std::string> hold_listed(const ojson &ctx) {
  std::set<std::string> l;
  for(const char *k : {"model_top10", "model_candidates"})
    for(auto &r : ctx[k]) if(r.contains("Product") && r["Product"].is_string()) l.insert(r["Product"].get<std::string>());
  for(const char *k : {"model_plans", "your_plans", "book"})
    for(auto &kv : ctx[k].items()) if(kv.value().contains("product") && kv.value()["product"].is_string()) l.insert(kv.value()["product"].get<std::string>());
  return l;
}
// (status, why, holds, notes): a hold_plan/1 {schema, day, model, holds [{product, dollars, stop, target, reason}]};
// the hold policy's caps applied (a hold over max_position_dollars cut to it, holds past max_open_positions or
// max_total_exposure left out)
inline std::string check_hold_plan(const ojson &d, const ojson &ctx, const ojson &caps, std::string &why, ojson &holds, ojson &notes) {
  holds = ojson::array(); notes = ojson::array();
  if(!d.is_object()) { why = "no decision (missing or not JSON)"; return "refused"; }
  if(!d.contains("schema") || d["schema"] != "hold_plan/1") { why = "schema is not hold_plan/1"; return "refused"; }
  if(!d.contains("day") || d["day"] != ctx["day"]) { why = "day is not " + ctx["day"].get<std::string>(); return "refused"; }
  if(d.contains("model") && d["model"] != ctx["model"]) { why = "model is not " + ctx["model"].get<std::string>(); return "refused"; }
  if(!d.contains("holds") || !d["holds"].is_array()) { why = "holds must be a list"; return "refused"; }
  auto cap = [&](const char *k) { return caps.is_object() && caps.contains(k) && caps[k].is_number() ? caps[k].get<double>() : 0.0; };
  std::set<std::string> listed = hold_listed(ctx), seen;
  double total = 0;
  for(auto &e : d["holds"]) {
    if(!e.is_object() || !e.contains("product") || !e["product"].is_string()) { notes.push_back("a hold without a product left out"); continue; }
    std::string p = upper_strip(e["product"].get<std::string>()), bad;
    if(!product_ok(p)) bad = "not a product id";
    else if(!listed.count(p)) bad = "not on the model's lists, plans or your book";
    double dl = e.contains("dollars") && e["dollars"].is_number() && !e["dollars"].is_boolean() ? e["dollars"].get<double>() : 0;
    if(bad.empty() && !(dl > 0)) bad = "dollars must be a number above 0";
    double st = e.contains("stop") && e["stop"].is_number() && !e["stop"].is_boolean() ? e["stop"].get<double>() : 0;
    double tg = e.contains("target") && e["target"].is_number() && !e["target"].is_boolean() ? e["target"].get<double>() : 0;
    if(bad.empty() && st < 0) bad = "stop must be above 0";
    if(bad.empty() && st > 0 && tg > 0 && !(st < tg)) bad = "needs stop < target";
    if(!bad.empty()) { notes.push_back(p + " left out: " + bad); continue; }
    if(seen.count(p)) { notes.push_back(p + " listed twice, the first kept"); continue; }
    if(holds.size() >= HOLD_PLAN_MAX) { notes.push_back("more than " + std::to_string(HOLD_PLAN_MAX) + " holds, " + p + " left out"); continue; }
    if(cap("max_open_positions") > 0 && (double)holds.size() >= cap("max_open_positions")) { notes.push_back(p + " left out: your cap of " + fmt_g(cap("max_open_positions")) + " positions"); continue; }
    if(cap("max_position_dollars") > 0 && dl > cap("max_position_dollars")) { notes.push_back(p + " cut to your cap of " + fmt_2(cap("max_position_dollars")) + " a position"); dl = cap("max_position_dollars"); }
    if(cap("max_total_exposure") > 0 && total + dl > cap("max_total_exposure") + 0.01) { notes.push_back(p + " left out: your exposure cap " + fmt_2(cap("max_total_exposure"))); continue; }
    seen.insert(p);
    total += dl;
    ojson o = ojson{{"product", p}, {"dollars", dl}};
    if(st > 0) o["stop"] = st;
    if(tg > 0) o["target"] = tg;
    o["reason"] = e.contains("reason") && e["reason"].is_string() ? py_slice(e["reason"].get<std::string>(), 300) : std::string();
    holds.push_back(o);
  }
  why = d.contains("reason") && d["reason"].is_string() ? py_slice(d["reason"].get<std::string>(), 300) : "";
  return "applied";
}
// the AI's hold plans into the core's plan book ({active, closed}, hold_trader.h's input): a coin it keeps holding
// keeps its plan id (its dollars, stop and target updated); a new coin, or one whose plan ended (sold at its stop or
// target, or closed), gets a new id; a coin it no longer names is closed (the hold trader sells it)
inline void write_hold_plans(const std::string &root, const std::string &model, const ojson &holds, const std::string &time) {
  ojson cur, book;
  std::string path = hold_plans_path(root, model);
  if(!load(path, cur) || !cur.is_object()) cur = ojson::object();
  if(!cur.contains("active") || !cur["active"].is_object()) cur["active"] = ojson::object();
  if(!cur.contains("closed") || !cur["closed"].is_array()) cur["closed"] = ojson::array();
  if(!load(hold_dir(root, model) + "/hold_book.json", book) || !book.is_object()) book = ojson::object();
  std::string stamp;
  for(char ch : time.substr(0, 19)) if(isdigit((unsigned char)ch)) stamp += ch;
  ojson active = ojson::object();
  std::set<std::string> kept;
  for(auto &h : holds) {
    std::string p = h["product"].get<std::string>(), id;
    for(auto &kv : cur["active"].items()) {
      if(!kv.value().contains("product") || kv.value()["product"] != p) continue;
      const ojson *be = book.contains(kv.key()) ? &book[kv.key()] : nullptr;
      bool ended = be && ((be->contains("exit_reason") && (*be)["exit_reason"].is_string()) || (be->contains("closed") && (*be)["closed"].is_string()));
      if(!ended) id = kv.key();
    }
    ojson pl = id.empty() ? ojson::object() : cur["active"][id];
    if(id.empty()) { id = "ai-" + model + "-" + p + "-" + stamp; pl["id"] = id; pl["issued"] = time; pl["model"] = model; pl["product"] = p; }
    pl["status"] = "OPEN"; pl["held"] = 1.0; pl["ai_dollars"] = h["dollars"]; pl["plan_time"] = time;
    pl["stop"] = h.contains("stop") ? h["stop"] : ojson(nullptr);
    pl["target"] = h.contains("target") ? h["target"] : ojson(nullptr);
    pl["reason"] = h["reason"];
    active[id] = pl;
    kept.insert(id);
  }
  for(auto &kv : cur["active"].items())
    if(!kept.count(kv.key())) { ojson c = kv.value(); c["status"] = "CLOSED"; c["held"] = 0.0; c["closed"] = time; c["close_reason"] = "not in the AI's newest hold plan"; cur["closed"].push_back(c); }
  while(cur["closed"].size() > 300) cur["closed"].erase(cur["closed"].begin());
  cur["active"] = active;
  cur["updated"] = time;
  std::filesystem::create_directories(std::filesystem::path(path).parent_path());
  { std::ofstream f(path + ".tmp", std::ios::binary); f << cur.dump(1) << "\n"; }
  std::error_code ec;
  std::filesystem::rename(path + ".tmp", path, ec);
}
// every closed hold of the core written once into the shared lessons as an outcome (agent/outcomes_seen.json)
inline long long record_hold_outcomes(const std::string &root, const std::string &main, const std::string &core, const std::string &model, const std::string &time) {
  ojson b, seen;
  if(!load(hold_dir(root, model) + "/hold_book.json", b) || !b.is_object()) return 0;
  std::string sp = root + "/agent/outcomes_seen.json";
  if(!load(sp, seen) || !seen.is_object()) seen = ojson::object();
  long long n = 0;
  std::filesystem::create_directories(std::filesystem::path(lessons_path(main)).parent_path());
  std::ofstream f(lessons_path(main), std::ios::app | std::ios::binary);
  for(auto &kv : b.items()) {
    const ojson &e = kv.value();
    auto num = [&](const char *k) { return e.contains(k) && e[k].is_number() ? e[k].get<double>() : 0.0; };
    if(!e.is_object() || !e.contains("closed") || !e["closed"].is_string() || !(num("bought") > 0)) continue;
    std::string key = "hold|" + model + "|" + kv.key();
    if(seen.contains(key)) continue;
    double net = num("proceeds") - num("cost") - num("fees");
    std::string prod = e.contains("product") && e["product"].is_string() ? e["product"].get<std::string>() : "";
    std::string res = net > 0 ? "Win" : "Loss";
    std::string text = std::string(model == "tam" ? "TAM" : "FAM") + " hold " + prod + " " + res + ": cost " + fmt_2(num("cost")) + ", proceeds " +
                       fmt_2(num("proceeds")) + ", net " + fmt_2(net) + " (" + (e.contains("exit_reason") && e["exit_reason"].is_string() ? e["exit_reason"].get<std::string>() : std::string("closed")) + ")";
    f << ojson{{"time", time}, {"core", core}, {"point", "outcome"}, {"kind", "outcome"}, {"model", model}, {"product", prod},
               {"result", res}, {"net", std::round(net * 100) / 100}, {"text", text}}.dump(-1, ' ', false, ojson::error_handler_t::replace) << "\n";
    seen[key] = time;
    n++;
  }
  if(n) { std::filesystem::create_directories(root + "/agent"); std::ofstream s(sp + ".tmp", std::ios::binary); s << seen.dump(1) << "\n"; s.close(); std::error_code ec; std::filesystem::rename(sp + ".tmp", sp, ec); }
  return n;
}

inline std::vector<ojson> decision_lines(const std::string &root, const std::string &day) {
  std::vector<ojson> out;
  std::ifstream in(folder(root, day) + "/decisions.jsonl");
  std::string line;
  while(std::getline(in, line)) { try { out.push_back(ojson::parse(line)); } catch(...) {} }
  return out;
}

// the time text of the point's newest run today ("" without one)
inline std::string last_run(const std::string &root, const std::string &day, const std::string &point) {
  auto lines = decision_lines(root, day);
  for(size_t i = lines.size(); i-- > 0;)
    if(lines[i].is_object() && lines[i].contains("point") && lines[i]["point"] == point && lines[i].contains("time") && lines[i]["time"].is_string())
      return lines[i]["time"].get<std::string>();
  return "";
}

inline int64_t et_seconds(const std::string &t) {     // "YYYY-MM-DDTHH:MM:SS" as a plain count of seconds
  int y, mo, d, h, mi, s;
  if(sscanf(t.c_str(), "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &s) != 6) return 0;
  return clock::days_from_civil(y, (unsigned)mo, (unsigned)d) * 86400 + h * 3600 + mi * 60 + s;
}

inline std::string et_now() {
  time_t t = time(nullptr);
  char b[32];
  struct tm tmv;
  setenv("TZ", "America/New_York", 1); tzset();
  localtime_r(&t, &tmv);
  strftime(b, sizeof b, "%Y-%m-%dT%H:%M:%S", &tmv);
  return b;
}

inline std::string prompts_dir() {
  const char *e = getenv("OCA_AGENT_PROMPTS");
  if(e && *e) return e;
  char b[4096];
  ssize_t n = ::readlink("/proc/self/exe", b, sizeof b - 1);
  std::string self = n > 0 ? std::string(b, (size_t)n) : ".";
  return (std::filesystem::path(self).parent_path() / ".." / "oca_cores" / "prompts").lexically_normal().string();
}

// hold_plan (a policy core's TAM / FAM agent, at the model's own run times: no windows, the day's cost cap)
inline ojson run_hold(const Core &core, const Config &cfg, const std::string &et_in, const std::string &rec_time, const std::string &model) {
  ojson rec = ojson::object();
  if(model != "tam" && model != "fam") { rec["status"] = "refused"; rec["why"] = "hold_plan needs --model tam or fam"; return rec; }
  if(!cfg.own_trades || !policy_on(core.root)) { rec["status"] = "skipped"; rec["why"] = "core " + core.name + " is not an AI policy core (own_trades, etc/agent_policy.on)"; return rec; }
  std::string et = (et_in.empty() ? et_now() : et_in).substr(0, 19);
  std::string day = et.substr(0, 10), fold = folder(core.root, day);
  std::string why = killed(core.root);
  if(why.empty()) why = cost_cap(cfg, fold);
  if(!why.empty()) { rec["status"] = "skipped"; rec["why"] = why; return rec; }
  record_hold_outcomes(core.root, core.main, core.name, model, et);
  record_outcomes(core.root, core.main, core.name, et);
  ojson ctx = hold_context(core.root, core.main, model, et);
  std::string dir = std::filesystem::absolute(fold).lexically_normal().string();
  std::filesystem::create_directories(dir);
  std::string stem = "hold_plan_" + model + "_" + et.substr(11, 2) + et.substr(14, 2);
  ctx["decision_file"] = stem + ".json"; ctx["context_file"] = stem + ".context.json";
  { std::ofstream f(dir + "/" + stem + ".context.json", std::ios::binary); f << ctx.dump(1) << "\n"; }
  {
    std::string d = dir + "/inputs";
    std::filesystem::create_directories(d);
    auto put = [&](const std::string &n, const std::string &t) { std::ofstream f(d + "/" + n, std::ios::binary); f << t; };
    put("agent_lessons.jsonl", tail_lines(lessons_path(core.main), 80));
    ojson fb = ojson{{"model", model}, {"book", ctx["book"]}, {"account", ctx["account"]},
                     {"note", "your own holds: what each cost, what it brought back, what is still held"}};
    put("feedback_" + model + ".json", fb.dump(1) + "\n");
    std::vector<std::string> prods;
    for(auto &x : hold_listed(ctx)) prods.push_back(x);
    put("news_by_product.json", news_by_product(core.main, day, prods));
  }
  std::string prompt = slurp(prompts_dir() + "/hold_plan_policy.md");
  std::string stamp = rec_time.empty() ? et : rec_time;
  std::string cpath = dir + "/" + stem + ".context.json", dpath = dir + "/" + stem + ".json";
  RunResult res;
  res.backend = cfg.backend;
  try { res = cfg.backend == "api" ? run_api(cfg, prompt, cpath, dpath) : run_cli(cfg, prompt, cpath, dpath, stamp); }
  catch(const std::exception &e) { res.ok = false; res.why = (cfg.backend == "api" ? "api: " : "") + py_slice(e.what(), 200); }
  record_cost(fold, "hold_plan", res.backend, res.have_cost, res.cost, stamp);
  rec["time"] = et; rec["point"] = "hold_plan"; rec["model"] = model; rec["decision"] = stem + ".json";
  ojson d;
  if(!load(dpath, d)) d = nullptr;
  ojson holds = ojson::array(), notes = ojson::array();
  std::string status = res.ok ? check_hold_plan(d, ctx, ctx["policy"]["caps"], why, holds, notes) : "refused";
  if(!res.ok) why = !res.why.empty() ? res.why : "rc " + std::to_string(res.rc);
  rec["status"] = status; rec["why"] = why; rec["holds"] = holds; rec["notes"] = notes;
  if(status == "applied") {
    ojson pn = ojson::array(), pc = apply_policy(core.root, d, "hold_plan_" + model, et, pn, model);
    if(!pc.empty()) rec["policy"] = pc;
    for(auto &n : pn) rec["notes"].push_back(n);
    // the caps the AI just wrote apply to this plan's holds too
    if(!pc.empty()) { ojson h2, n2; std::string w2; check_hold_plan(d, ctx, load_policy(core.root, model)["caps"], w2, h2, n2); holds = h2; rec["holds"] = h2; for(auto &n : n2) rec["notes"].push_back(n); }
    write_hold_plans(core.root, model, holds, et);
    ojson lnotes = ojson::array(), ls = parse_lessons(d, lnotes);
    for(auto &n : lnotes) rec["notes"].push_back(n);
    if(!ls.empty()) { rec["lessons"] = ls; share_lessons(core.main, core.name, "hold_plan_" + model, ls, et); }
  }
  if(res.have_cost) rec["cost_usd"] = res.cost;
  { std::ofstream f(fold + "/decisions.jsonl", std::ios::app | std::ios::binary); f << rec.dump(-1, ' ', false, ojson::error_handler_t::replace) << "\n"; }
  return rec;
}

// run: one decision point of the core; returns the decisions.jsonl record (status off / refused / skipped / applied)
inline ojson run(const std::string &name, const std::string &et_in = "", const std::string &rec_time = "", std::string point = "", bool due = false,
                 const std::string &model = "", bool event = false) {
  Core core = resolve(name);
  Config cfg = agent_config(core.manifest);
  ojson rec = ojson::object();
  if(point.empty()) point = cfg.own_trades ? "trade_plan" : "pick_review";
  if(!cfg.enabled) { rec["status"] = "off"; rec["why"] = "core " + core.name + " has no agent (core.json agent.enabled)"; return rec; }
  if((core.production() || core.manifest["run_mode"] != "virtual") && !cfg.live_ok) {
    rec["status"] = "refused"; rec["why"] = "the agent runs only on a dev core in virtual mode (live_ok: the owner only)"; return rec;
  }
  if(point == "hold_plan") return run_hold(core, cfg, et_in, rec_time, model);
  if(point != "pick_review" && point != "trade_plan" && point != "nightly_tune") { rec["status"] = "refused"; rec["why"] = "unknown point " + point; return rec; }
  if((point != "pick_review") != cfg.own_trades) {
    rec["status"] = "skipped"; rec["why"] = "core " + core.name + " runs " + (cfg.own_trades ? "trade_plan" : "pick_review"); return rec;
  }
  std::string et = (et_in.empty() ? et_now() : et_in).substr(0, 19);
  std::string day = et.substr(0, 10), fold = folder(core.root, day);
  std::string why = killed(core.root);
  if(why.empty() && point != "nightly_tune") why = outside_windows(cfg, et.substr(11, 5));   // the nightly review runs after the day
  if(why.empty()) why = cost_cap(cfg, fold);
  if(why.empty() && due && point == "trade_plan") {
    std::string last = last_run(core.root, day, point);
    long long every = every_at(cfg, et.substr(11, 5));
    if(!last.empty() && et_seconds(et) - et_seconds(last) < every * 60 - DUE_SLACK_SEC) why = "not due (every " + std::to_string(every) + " min, last " + last.substr(11, 5) + ")";
  }
  if(why.empty() && due && point == "nightly_tune") {
    std::string last = last_run(core.root, day, point);
    if(!last.empty()) why = "not due (once a day, done at " + last.substr(11, 5) + ")";
  }
  if(!why.empty()) { rec["status"] = "skipped"; rec["why"] = why; return rec; }
  bool pol = point != "pick_review" && policy_on(core.root);
  if(pol) record_outcomes(core.root, core.main, core.name, et);     // every closed trade into the shared lessons first
  ojson ctx = point == "nightly_tune" ? tune_context(core.root, core.main, et) : context(point, core.root, core.main, et);
  if(pol) policy_context(ctx, core.root, core.main);
  if(pol && point == "trade_plan" && setting_on(ctx, "ai_shorts")) {     // 12/09: the owner turned shorts on for this core
    record_short_outcomes(core.root, core.main, core.name, et);
    ctx["short_products"] = perp_products(core.main);
    ctx["short_book"] = short_book_view(core.root);
  }
  if(point == "trade_plan") {                     // the core's today list (etc/today_list.json), when it has one
    struct stat tst;
    if(::stat((core.root + "/etc/today_list.json").c_str(), &tst) == 0) ctx["today_list"] = today_list(core.root);
  }
  if(point == "pick_review" && ctx["picks"].empty()) { rec["status"] = "skipped"; rec["why"] = "no picks"; return rec; }
  std::string dir = std::filesystem::absolute(fold).lexically_normal().string();
  std::filesystem::create_directories(dir);
  std::string stem = point + "_" + et.substr(11, 2) + et.substr(14, 2);
  // an OSA bus event woke this run (12/08, the managers' event_wake job): the new events since the last trade plan
  if(event && point == "trade_plan") {
    std::string last = last_run(core.root, day, point);
    double after = (double)time(nullptr) - 3600.0;
    if(!last.empty()) after = std::max(after, (double)time(nullptr) - (double)(et_seconds(et) - et_seconds(last)));
    ojson evs = ojson::array();
    for(auto &e : osa_bus_events(after, 30)) evs.push_back(e);
    if(cfg.event_crypto_only) {                 // 12/08: stock-only events do not pay for a model run
      bool any = false;
      for(auto &e : evs) if(crypto_event(e)) { any = true; break; }
      if(!any) { rec["time"] = et; rec["point"] = point; rec["trigger"] = "osa_event_bus"; rec["status"] = "skipped";
                 rec["why"] = "no crypto or macro item in the " + std::to_string(evs.size()) + " new OSA events (event_crypto_only)"; return rec; }
    }
    ctx["trigger"] = ojson{{"kind", "osa_event_bus"}, {"events", evs},
                           {"note", "this run was started by new OSA event bus events, not by the timer"}};
    stem += "_" + et.substr(17, 2) + "ev";
  }
  ctx["decision_file"] = stem + ".json"; ctx["context_file"] = stem + ".context.json";
  { std::ofstream f(dir + "/" + stem + ".context.json", std::ios::binary); f << ctx.dump(1) << "\n"; }
  if(point != "pick_review") { copy_inputs(core.root, core.main, day, dir); copy_feedback_inputs(core.root, core.main, day, dir, ctx); }
  std::string prompt = slurp(prompts_dir() + "/" + point + (pol ? "_policy" : "") + ".md");
  std::string stamp = rec_time.empty() ? et : rec_time;
  std::string cpath = dir + "/" + stem + ".context.json", dpath = dir + "/" + stem + ".json";
  RunResult res;
  res.backend = cfg.backend;
  try { res = cfg.backend == "api" ? run_api(cfg, prompt, cpath, dpath) : run_cli(cfg, prompt, cpath, dpath, stamp); }
  catch(const std::exception &e) { res.ok = false; res.why = (cfg.backend == "api" ? "api: " : "") + py_slice(e.what(), 200); }
  record_cost(fold, point, res.backend, res.have_cost, res.cost, stamp);
  rec["time"] = et; rec["point"] = point; rec["decision"] = stem + ".json";
  if(event && point == "trade_plan") rec["trigger"] = "osa_event_bus";
  std::string fail = !res.why.empty() ? res.why : "rc " + std::to_string(res.rc);
  ojson d;
  if(!load(dpath, d)) d = nullptr;
  if(point == "trade_plan") {
    ojson entries = ojson::array(), notes = ojson::array();
    std::string status = res.ok ? check_trade_plan(d, ctx, why, entries, notes) : "refused";
    if(!res.ok) why = fail;
    rec["status"] = status; rec["why"] = why; rec["entries"] = entries; rec["notes"] = notes;
    // 11/27: a plan's own settings go through the self-tune at once, and a policy core's plan may revise its policy
    if(status == "applied" && d.is_object() && d.contains("settings") && d["settings"].is_array() && !d["settings"].empty()) {
      ojson sn = ojson::array(), props = parse_proposals(d["settings"], sn, self_tune_any_on(core.root));
      for(auto &n : sn) rec["notes"].push_back(n);
      if(!props.empty()) rec["self_tune"] = self_tune(core.root, core.main, props, et, fold);
    }
    if(status == "applied" && pol) { ojson pn = ojson::array(), pc = apply_policy(core.root, d, point, et, pn); if(!pc.empty()) rec["policy"] = pc; for(auto &n : pn) rec["notes"].push_back(n); }
    // 12/21: the plan's research log entries ({name, hypothesis, how, status, result}, up to 10) into agent/experiments.jsonl
    if(res.ok && d.is_object() && d.contains("experiments") && d["experiments"].is_array()) {
      std::ofstream f(experiments_path(core.root), std::ios::app | std::ios::binary);
      int n = 0;
      for(auto &x : d["experiments"]) {
        if(!x.is_object() || n++ >= 10) continue;
        ojson y = ojson::object();
        y["time"] = et;
        for(const char *k : {"name", "hypothesis", "how", "status", "result"})
          if(x.contains(k) && x[k].is_string()) y[k] = py_slice(x[k].get<std::string>(), 600);
        if(y.size() > 1) f << y.dump(-1, ' ', false, ojson::error_handler_t::replace) << "\n";
      }
      rec["experiments"] = n;
    }
  } else if(point == "nightly_tune") {
    ojson proposals = ojson::array(), notes = ojson::array();
    std::string status = res.ok ? check_tune(d, ctx, why, proposals, notes, self_tune_any_on(core.root)) : "refused";
    if(!res.ok) why = fail;
    rec["status"] = status; rec["why"] = why; rec["proposals"] = proposals; rec["notes"] = notes;
    if(status == "applied") rec["self_tune"] = self_tune(core.root, core.main, proposals, et, fold);
    if(status == "applied" && pol) { ojson pn = ojson::array(), pc = apply_policy(core.root, d, point, et, pn); if(!pc.empty()) rec["policy"] = pc; for(auto &n : pn) rec["notes"].push_back(n); }
  } else {
    std::map<std::string, std::string> drops;
    std::string status = res.ok ? check(d, ctx, why, drops) : "refused";
    if(!res.ok) why = fail;
    ojson dj = ojson::object();
    for(auto &kv : drops) dj[kv.first] = kv.second;
    rec["status"] = status; rec["why"] = why; rec["drops"] = dj;
  }
  if(point != "pick_review" && rec["status"] == "applied") {     // the decision's lessons, shared by every AI core
    ojson lnotes = ojson::array(), ls = parse_lessons(d, lnotes);
    for(auto &n : lnotes) rec["notes"].push_back(n);
    if(!ls.empty()) { rec["lessons"] = ls; share_lessons(core.main, core.name, point, ls, et); }
  }
  if(res.have_cost) rec["cost_usd"] = res.cost;
  { std::ofstream f(fold + "/decisions.jsonl", std::ios::app | std::ios::binary); f << rec.dump(-1, ' ', false, ojson::error_handler_t::replace) << "\n"; }
  return rec;
}

// {product: reason} of the newest applied pick_review of the day when its file is FRESH_MIN or newer, else {}
inline std::map<std::string, std::string> decision_drops(const std::string &root, const std::string &day, int64_t now) {
  std::map<std::string, std::string> out;
  std::string d = folder(root, day);
  auto lines = decision_lines(root, day);
  for(size_t i = lines.size(); i-- > 0;) {
    const ojson &r = lines[i];
    if(!r.is_object() || !r.contains("status") || r["status"] != "applied") continue;
    if(r.contains("point") && r["point"] != "pick_review") continue;
    struct stat st;
    std::string f = d + "/" + (r.contains("decision") && r["decision"].is_string() ? r["decision"].get<std::string>() : std::string());
    if(::stat(f.c_str(), &st) != 0) return out;
    if((double)now - (double)st.st_mtime > FRESH_MIN * 60) return out;
    if(r.contains("drops") && r["drops"].is_object())
      for(auto &kv : r["drops"].items()) out[kv.key()] = kv.value().is_string() ? kv.value().get<std::string>() : kv.value().dump();
    return out;
  }
  return out;
}

// the entries of the newest applied trade_plan of the day (empty without one): it lasts all day
inline ojson plan_entries(const std::string &root, const std::string &day) {
  auto lines = decision_lines(root, day);
  for(size_t i = lines.size(); i-- > 0;) {
    const ojson &r = lines[i];
    if(r.is_object() && r.contains("point") && r["point"] == "trade_plan" && r.contains("status") && r["status"] == "applied") {
      ojson es = r.contains("entries") && r["entries"].is_array() ? r["entries"] : ojson::array();
      for(auto &e : es) if(e.is_object()) e["plan_time"] = r.contains("time") && r["time"].is_string() ? r["time"] : ojson("");
      return es;
    }
  }
  return ojson::array();
}

// an ai_trader core's plan rows: its agent's newest applied trade plan of the day as day trade rows (the CIP row of
// the product as the base when it has one; Model ai_trader, full size). None with the agent off or killed: the core
// never falls back to the CIP list (agent.py plan_rows)
inline std::vector<py::Obj> plan_rows(const std::string &root, const std::string &day, const Config &cfg, const std::vector<py::Obj> &base_rows) {
  using py::Obj;
  std::vector<Obj> out;
  if(!cfg.enabled || !killed(root).empty()) return out;
  std::vector<std::pair<std::string, const Obj *>> base;
  for(auto &r : base_rows) {
    const Obj *pv = r.get("Product");
    std::string p = pv && pv->truthy() ? pv->pystr() : "";
    for(auto &c : p) c = (char)toupper((unsigned char)c);
    bool have = false;
    for(auto &b : base) if(b.first == p) have = true;
    if(!p.empty() && !have) base.push_back({p, &r});
  }
  long long rank = 0;
  for(auto &e : plan_entries(root, day)) {
    rank++;
    if(!e.is_object()) continue;
    if(e.contains("side") && e["side"] == "short") continue;      // shorts go to the short book (oca_winter), not the trader
    if(!e.contains("product") || !e.contains("buy") || !e.contains("stop") || !e.contains("target")) continue;
    if(!e["buy"].is_number() || !e["stop"].is_number() || !e["target"].is_number() || !e["product"].is_string()) continue;
    std::string p = e["product"].get<std::string>();
    double buy = e["buy"].get<double>(), stop = e["stop"].get<double>(), target = e["target"].get<double>();
    if(!(stop < buy && buy < target)) continue;
    Obj row = Obj::new_dict();
    for(auto &b : base) if(b.first == p) row = *b.second;
    std::string note = e.contains("reason") && e["reason"].is_string() ? e["reason"].get<std::string>() : "";
    row.set("Product", Obj::str(p)); row.set("Model", Obj::str("ai_trader")); row.set("DT_Rank", Obj::integer(rank));
    row.set("Trading_Day", Obj::str(day)); row.set("Direction", Obj::str("Bullish")); row.set("Entry_Style", Obj::str("Full size"));
    row.set("Entry_State", Obj::str("AI trade plan")); row.set("Entry_Note", Obj::str(note));
    row.set("Buy_Start", Obj::number(buy)); row.set("Add_Price", Obj::number(buy)); row.set("Average_Entry", Obj::number(buy));
    row.set("Stop_Exit", Obj::number(stop));
    for(const char *k : {"Sell_Target_1", "Sell_Target_2", "Sell_Target_3", "Sell_Target_4"}) row.set(k, Obj::number(target));
    row.set("Reward_Risk", Obj::number(py::round((target - buy) / (buy - stop), 2))); row.set("Size_Factor", Obj::number(1.0));
    if(policy_on(root)) row.set("AI_Plan", Obj::str(e.contains("plan_time") && e["plan_time"].is_string() ? e["plan_time"].get<std::string>() : std::string()));
    if(policy_on(root) && e.contains("dollars") && e["dollars"].is_number() && e["dollars"].get<double>() > 0) row.set("AI_Dollars", Obj::number(e["dollars"].get<double>()));
    if(!row.has("Reference_Price")) row.set("Reference_Price", Obj::number(buy));
    out.push_back(row);
  }
  return out;
}

}  // namespace agent
}  // namespace cores
}  // namespace oca

#endif  // __OCA_CORES_AGENT_H__
