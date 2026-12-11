// ----------------------------------------------------------- //
// C++ Header File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/20/2026
// Date Last Modified: 11/20/2026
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
// trader_actions.h: the trading changes the OCA view windows can make (cockpit, trader flow, trades; OSA's human
// controls panel carried over). Every one writes a file the trader reads on its next cycle (human.h / human.py,
// manual.h) after a confirmation, and is recorded in <root>/db/monitor/human_actions.jsonl:
//
//   a coin    Block today / Unblock, Size factor..., Cancel its buys, Sell now, Raise the stop..., Trade by hand
//             (the manual trade window with the coin filled in)
//   an order  Cancel this buy
//   the day   Pause entries / Resume, Cancel every buy
//   HALT      the live switch off + the live kill switch (HaltLive; the cockpit's red button), no confirmation
// Nothing here buys, raises a size or loosens a limit (a manual ticket is the person's own, in its window).
// ----------------------------------------------------------- //
#ifndef __OCAMON_TRADER_ACTIONS_H__
#define __OCAMON_TRADER_ACTIONS_H__

#include <wx/wx.h>
#include <wx/numdlg.h>
#include <wx/stdpaths.h>
#include <wx/filename.h>

#include <filesystem>
#include <fstream>
#include <random>
#include <string>

#include "nlohmann/json.hpp"
#include "oca_clock.h"
#include "view_common.h"

namespace ocamon {

struct TraderTarget {
  std::string root, mode, label;          // the data root and trading mode (trading/coinbase/<mode>)
  std::string mode_dir() const { return root + "/trading/coinbase/" + mode; }
};

inline std::string EtNow() {
  oca::clock::Local et = oca::clock::to_et((int64_t)time(nullptr));
  char b[32];
  snprintf(b, sizeof(b), "%04d-%02u-%02uT%02d:%02d:%02d", et.year, et.month, et.day, et.hour, et.minute, et.second);
  return b;
}

inline bool WriteFileAtomic(const std::string &path, const std::string &text) {
  std::error_code ec;
  std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
  std::string tmp = path + ".tmp";
  { std::ofstream f(tmp, std::ios::binary); if(!f) return false; f << text; }
  std::filesystem::rename(tmp, path, ec);
  return !ec;
}

inline void RecordAction(const TraderTarget &t, const json &what) {
  json r = what;
  r["time"] = EtNow();
  r["root"] = t.root;
  r["mode"] = t.mode;
  const char *u = getenv("USER");
  r["actor"] = u ? u : "";
  std::error_code ec;
  std::filesystem::create_directories(t.root + "/db/monitor", ec);
  std::ofstream(t.root + "/db/monitor/human_actions.jsonl", std::ios::app) << r.dump() << "\n";
}

// today's controls file (an empty one for today when missing or another day's)
inline json LoadControls(const TraderTarget &t) {
  json d = ReadJson(t.mode_dir() + "/human/controls.json");
  std::string today = oca::clock::to_et((int64_t)time(nullptr)).date();
  if(!d.is_object() || d.value("day", "") != today) d = json{{"day", today}, {"pause_entries", {{"all", false}, {"reason", ""}}}, {"coins", json::object()}};
  if(!d.contains("coins") || !d["coins"].is_object()) d["coins"] = json::object();
  return d;
}

inline bool SaveControls(const TraderTarget &t, const json &d) { return WriteFileAtomic(t.mode_dir() + "/human/controls.json", d.dump(1) + "\n"); }

inline bool WriteCommand(const TraderTarget &t, json cmd) {
  oca::clock::Local et = oca::clock::to_et((int64_t)time(nullptr));
  std::random_device rd;
  char id[40];
  snprintf(id, sizeof(id), "h%02d%02u%02u%02d%02d%02d%04x", et.year % 100, et.month, et.day, et.hour, et.minute, et.second, (unsigned)(rd() & 0xffff));
  cmd["id"] = id;
  cmd["time"] = EtNow();
  return WriteFileAtomic(t.mode_dir() + "/human/commands/" + id + ".json", cmd.dump(1) + "\n");
}

// a confirmation with the reason typed (empty = cancelled)
inline std::string ConfirmReason(wxWindow *parent, const TraderTarget &t, const std::string &title, const std::string &what) {
  std::string head = t.mode == "live" ? "LIVE (real money). " : t.mode == "live_preview" ? "Live preview. " : "";
  return AskText(parent, wxString::FromUTF8(title),
                 wxString::FromUTF8(head + what + "\n\nThe trader (" + t.label + ", " + t.mode +
                                    ") does it on its next cycle. Why? (recorded in its ledger)"), "Do it");
}

// the manual trade window next to this program, with the coin filled in
inline void OpenManualTrade(const TraderTarget &t, const std::string &coin, const std::string &side) {
  std::string dir = wxFileName(wxStandardPaths::Get().GetExecutablePath()).GetPath().utf8_string();
  std::string exe = dir + "/oca_manual_trade";
  if(!std::filesystem::exists(exe)) { Tell(nullptr, "Trade by hand", "oca_manual_trade is not built next to this program."); return; }
  std::vector<std::string> a = {exe, "--data=" + t.root, "--mode=" + t.mode, "--coin=" + coin, "--side=" + side};
  std::vector<const char *> argv;
  for(auto &s : a) argv.push_back(s.c_str());
  argv.push_back(nullptr);
  wxExecute(argv.data(), wxEXEC_ASYNC);
}

// The menu of one coin (pass order = a working entry buy's client order id to add "Cancel this buy")
inline void CoinMenu(wxWindow *parent, const TraderTarget &t, const std::string &coin, bool held, const std::string &order = "",
                     std::function<void()> after = nullptr) {
  json c = LoadControls(t);
  json cc = c["coins"].value(coin, json::object());
  bool blocked = cc.value("block", false);
  wxMenu m;
  m.SetTitle(wxString::FromUTF8(coin + " (" + t.mode + ")"));
  enum { BLOCK = 1, SIZE, CANCEL_BUYS, CANCEL_ORDER, SELL, STOP, BUY_HAND, SELL_HAND };
  m.Append(BLOCK, blocked ? "Unblock (allow new entries today)" : "Block today (no new entries)");
  m.Append(SIZE, wxString::Format("Size factor... (now %g)", cc.value("size_factor", 1.0)));
  m.AppendSeparator();
  if(!order.empty()) m.Append(CANCEL_ORDER, "Cancel this buy");
  m.Append(CANCEL_BUYS, "Cancel its working buys");
  if(held) {
    m.Append(STOP, "Raise the stop...");
    m.Append(SELL, "Sell now (market)");
  }
  m.AppendSeparator();
  m.Append(BUY_HAND, "Buy by hand (manual ticket)...");
  m.Append(SELL_HAND, "Sell by hand (manual ticket, manual coins only)...");
  int id = parent->GetPopupMenuSelectionFromUser(m);
  if(id == wxID_NONE) return;
  if(id == BUY_HAND || id == SELL_HAND) { OpenManualTrade(t, coin, id == BUY_HAND ? "buy" : "sell"); return; }
  std::string reason;
  bool ok = false;
  json rec = {{"coin", coin}};
  if(id == BLOCK) {
    reason = ConfirmReason(parent, t, blocked ? "Unblock " + coin : "Block " + coin,
                           blocked ? "Allow new entries in " + coin + " again today." : "No new entries in " + coin + " for the rest of today (held coins and exits stay).");
    if(reason.empty()) return;
    json &e = c["coins"][coin];
    if(!e.is_object()) e = json::object();
    e["block"] = !blocked;
    e["reason"] = reason;
    ok = SaveControls(t, c);
    rec["action"] = blocked ? "unblock" : "block";
  } else if(id == SIZE) {
    std::string v = AskText(parent, "Size factor " + wxString::FromUTF8(coin),
                            "New entries in this coin at this fraction of their size today: 0.1 to 1 (never larger).", "Next");
    if(v.empty()) return;
    double f = atof(v.c_str());
    if(!(f >= 0.1 && f <= 1.0)) { Tell(parent, "Size factor", "A number from 0.1 to 1.", MsgKind::error); return; }
    reason = ConfirmReason(parent, t, "Size factor " + coin, "New entries in " + coin + " at " + Fmt("%g", f) + " of their size today.");
    if(reason.empty()) return;
    json &e = c["coins"][coin];
    if(!e.is_object()) e = json::object();
    e["size_factor"] = f;
    e["reason"] = reason;
    ok = SaveControls(t, c);
    rec["action"] = "size_factor";
    rec["size_factor"] = f;
  } else if(id == CANCEL_ORDER || id == CANCEL_BUYS) {
    reason = ConfirmReason(parent, t, "Cancel buys", id == CANCEL_ORDER ? "Cancel the working buy " + order + "." : "Cancel every working entry buy in " + coin + ".");
    if(reason.empty()) return;
    json cmd = {{"coin", coin}, {"action", id == CANCEL_ORDER ? "cancel_order" : "cancel_buys"}, {"reason", reason}};
    if(id == CANCEL_ORDER) cmd["order"] = order;
    ok = WriteCommand(t, cmd);
    rec["action"] = cmd["action"];
  } else if(id == SELL) {
    reason = ConfirmReason(parent, t, "Sell " + coin + " now", "Cancel the trader's orders in " + coin + " and sell everything the trader holds in it at market.");
    if(reason.empty()) return;
    ok = WriteCommand(t, {{"coin", coin}, {"action", "sell_now"}, {"reason", reason}});
    rec["action"] = "sell_now";
  } else if(id == STOP) {
    std::string v = AskText(parent, "Raise the stop " + wxString::FromUTF8(coin),
                            "The new stop: over the current stop and under the last price (never lower).", "Next");
    if(v.empty()) return;
    double p = atof(v.c_str());
    if(!(p > 0)) { Tell(parent, "Raise the stop", "A price above 0.", MsgKind::error); return; }
    reason = ConfirmReason(parent, t, "Raise the stop " + coin, "The stop of " + coin + " to " + Price(p) + "; the exits are placed again at it.");
    if(reason.empty()) return;
    ok = WriteCommand(t, {{"coin", coin}, {"action", "raise_stop"}, {"price", p}, {"reason", reason}});
    rec["action"] = "raise_stop";
    rec["price"] = p;
  }
  rec["reason"] = reason;
  if(!ok) { Tell(parent, "Not written", "Could not write the trader's file.", MsgKind::error); return; }
  RecordAction(t, rec);
  if(after) after();
}

// The day's menu: pause / resume entries, cancel every buy
// HALT (12/10/2026 safeguards): the live switch off and the live kill switch tripped for a data root, at once and with
// no confirmation (turning things off never needs one; oca_trader halt / automate/kill_all_oca.sh do the same). Returns
// "" when done, else what failed.
inline std::string HaltLive(const std::string &root, const std::string &why) {
  std::string tr = root + "/trading";
  std::error_code ec;
  std::filesystem::create_directories(tr, ec);
  long long now = (long long)time(nullptr);
  if(!WriteFileAtomic(tr + "/live_switch.json", json({{"level", "off"}, {"set_at", now}, {"why", "halt: " + why}}).dump(1) + "\n"))
    return "cannot write " + tr + "/live_switch.json";
  std::ofstream(tr + "/live_switch.log", std::ios::app) << json({{"at", now}, {"level", "off"}, {"why", "halt: " + why}}).dump() << "\n";
  if(!std::filesystem::exists(tr + "/KILL_live") &&
     !WriteFileAtomic(tr + "/KILL_live", json({{"reason", "halt: " + why}, {"time", EtNow()}}).dump() + "\n"))
    return "cannot write " + tr + "/KILL_live";
  RecordAction(TraderTarget{root, "live", "production"}, {{"action", "halt"}, {"why", why}});
  return "";
}

inline void DayMenu(wxWindow *parent, const TraderTarget &t, std::function<void()> after = nullptr) {
  json c = LoadControls(t);
  bool paused = c["pause_entries"].value("all", false);
  wxMenu m;
  enum { PAUSE = 1, CANCEL_ALL, BUY_HAND };
  m.Append(PAUSE, paused ? "Resume entries" : "Pause entries (no new buys today)");
  m.Append(CANCEL_ALL, "Cancel every working buy");
  m.AppendSeparator();
  m.Append(BUY_HAND, "Trade by hand (manual ticket)...");
  int id = parent->GetPopupMenuSelectionFromUser(m);
  if(id == wxID_NONE) return;
  if(id == BUY_HAND) { OpenManualTrade(t, "", "buy"); return; }
  std::string reason;
  bool ok;
  json rec;
  if(id == PAUSE) {
    reason = ConfirmReason(parent, t, paused ? "Resume entries" : "Pause entries",
                           paused ? "New entries go ahead again." : "No new entries for the rest of today; held coins, exits and working buys stay.");
    if(reason.empty()) return;
    c["pause_entries"] = {{"all", !paused}, {"reason", reason}};
    ok = SaveControls(t, c);
    rec = {{"action", paused ? "resume" : "pause"}};
  } else {
    reason = ConfirmReason(parent, t, "Cancel every buy", "Cancel every working entry buy of the trader.");
    if(reason.empty()) return;
    ok = WriteCommand(t, {{"coin", "*"}, {"action", "cancel_buys"}, {"reason", reason}});
    rec = {{"action", "cancel_buys"}, {"coin", "*"}};
  }
  rec["reason"] = reason;
  if(!ok) { Tell(parent, "Not written", "Could not write the trader's file.", MsgKind::error); return; }
  RecordAction(t, rec);
  if(after) after();
}

// One line of today's controls for a header
inline std::string ControlsLine(const TraderTarget &t) {
  json c = ReadJson(t.mode_dir() + "/human/controls.json");
  if(!c.is_object() || c.value("day", "") != oca::clock::to_et((int64_t)time(nullptr)).date()) return "";
  std::string s;
  if(c.contains("pause_entries") && c["pause_entries"].value("all", false)) s += "ENTRIES PAUSED (" + c["pause_entries"].value("reason", std::string()) + ")";
  if(c.contains("coins") && c["coins"].is_object())
    for(auto &kv : c["coins"].items()) {
      std::string e;
      if(kv.value().value("block", false)) e += "blocked";
      double f = kv.value().value("size_factor", 1.0);
      if(f < 1.0) e += (e.empty() ? "" : ", ") + std::string("size ") + Fmt("%g", f);
      if(!e.empty()) s += (s.empty() ? "" : "; ") + kv.key() + " " + e;
    }
  return s.empty() ? "" : "Human controls: " + s;
}

}  // namespace ocamon

#endif  // __OCAMON_TRADER_ACTIONS_H__
