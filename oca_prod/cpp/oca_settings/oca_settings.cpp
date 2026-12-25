// ----------------------------------------------------------- //
// C++ Source Code File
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
// oca_settings: the OCA settings window (native wxWidgets, static wx 3.3.4): view and change every setting that
// can change while OCA runs, with no restart (OSA's settings GUI carried over; oca_public's Tk window has the same
// tabs, files and records).
//
//   oca_settings [--core NAME] [--data DIR]
//
// Tabs:
//   Trader          trading/trade_settings.json by group (the trader reads it every cycle). The Live group holds the
//                   real money limits (live and live_preview use only these, never the paper ones); a change there
//                   asks for a confirmation on production.
//   Models          etc/oca_cip.json, oca_tam.json, oca_fam.json (read at the start of every run)
//   Managers        the process managers' files (cadences, schedules, timeouts, the trader cycle): each manager
//                   reloads its file within seconds
//   Change history  every saved change of every file: who, when, the note, old and new values; restore any of them
// A changed value is yellow, a bad one red; the panel on the right says what the edited settings do next to the
// saved ones. Nothing is written until Save: the checks, a note, a backup of the old file and a change record
// (ocamon/settings_store.h). Data root: production, or a dev core (--core or the picker).
// ----------------------------------------------------------- //
#include <wx/wx.h>
#include <wx/listctrl.h>
#include <wx/notebook.h>
#include <wx/scrolwin.h>
#include <wx/splitter.h>

#include <map>
#include <memory>

#include "settings_store.h"
#include "view_common.h"

using namespace ocamon;
using json = nlohmann::json;
namespace st = ocamon::store;

// ---- what the settings mean, in plain lines (oca_public settings_store.impact / settings_files.impact) ----
static std::string N0(double v) { std::string m = Money(v); return m.substr(0, m.size() - 3); }   // $1,234
static std::string G(double v) { char b[32]; snprintf(b, sizeof(b), "%g", v); return b; }
static std::string JoinList(const json &a, const char *sep) {
  std::string out;
  for(auto &x : a) out += (out.empty() ? "" : sep) + (x.is_string() ? x.get<std::string>() : x.dump());
  return out;
}

static std::vector<std::string> Impact(const st::Spec &sp, const json &e) {
  std::vector<std::string> L;
  auto D = [&](const char *k) { return e.value(k, json(0)).is_number() ? e[k].get<double>() : 0.0; };
  auto S = [&](const char *k) { return e.value(k, json("")).is_string() ? e[k].get<std::string>() : std::string(); };
  auto B = [&](const char *k) { return e.value(k, json(false)).is_boolean() && e[k].get<bool>(); };
  if(sp.kind == "trade") {
    L.push_back("One full position costs at most " + N0(D("max_position_dollars")) + "; a stop with every chunk filled loses at most " +
                N0(D("max_risk_per_trade")) + ".");
    L.push_back("At most " + std::to_string((long long)D("max_open_positions")) + " coins at once and " +
                N0(std::min(D("max_total_exposure"), D("max_open_positions") * D("max_position_dollars"))) +
                " in use; the day stops (kill switch) at a " + N0(D("max_daily_loss")) + " loss.");
    L.push_back("New entries " + S("entry_start") + "-" + S("entry_end") + " ET, orders managed until " + S("manage_end") +
                ", everything sold at " + S("flatten_at") + ".");
    L.push_back(std::string("Weekends: ") + (B("weekend_trading") && B("use_plan_size_factor") ? "traded at the plan's size factor"
                                             : B("weekend_trading") ? "traded at full size" : "no trading") + ".");
    std::string g = S("downtrend_gate");
    L.push_back("Downtrend gate: " + std::string(g == "record" ? "records only, entries go ahead" : g == "block" ? "BLOCKS buys in a downtrend" : "off") + ".");
    auto per = [](const std::string &p) { return p == "daily" ? "day" : p == "weekly" ? "week" : p == "monthly" ? "month" : p == "yearly" ? "year" : p; };
    if(B("goal_enabled"))
      L.push_back("AGBRF: " + N0(D("goal_amount")) + " a " + per(S("goal_period")) + " on " + N0(D("goal_base_capital")) + " of capital, " +
                  std::to_string((long long)D("goal_trades_per_day")) + " entries a day, risk " + G(D("goal_max_risk_pct")) +
                  "% of capital at most.");
    double rt = D("maker_fee_pct") + D("taker_fee_pct");
    char b[200];
    snprintf(b, sizeof(b), "Fees: a maker buy and taker stop cost %.2f%% round trip, so a trade must move over %.2f%% to break even.",
             rt, rt + D("slippage_pct"));
    L.push_back(b);
    L.push_back("LIVE (real money): " + N0(D("live_max_total_exposure")) + " in use at most, " + N0(D("live_max_position_dollars")) +
                " a position, " + std::to_string((long long)D("live_max_open_positions")) + " at once, one order at most " +
                N0(D("live_max_order_dollars")) + ", risk " + N0(D("live_max_risk_per_trade")) + " a trade, kill switch at a " +
                N0(D("live_max_daily_loss")) + " loss, " + std::to_string((long long)D("live_max_orders_per_day")) + " orders a day, goal " +
                N0(D("live_goal_amount")) + " a " + per(S("live_goal_period")) + " on " + N0(D("live_goal_base_capital")) + " (" +
                S("live_quote") + ").");
    return L;
  }
  const std::string &n = sp.name;
  if(n == "oca_cip") {
    std::string q = JoinList(e["quotes"], "/"), al = JoinList(e["always"], ", ");
    L.push_back("Screens " + q + " coins with at least " + N0(D("min_quote_volume")) + " of 24 h volume" +
                (D("min_price") ? " and a price over " + G(D("min_price")) : "") + "; the best " +
                std::to_string((long long)D("candidates")) + " get the full analysis (plus " + (al.empty() ? "nothing always" : al) + ").");
    L.push_back("LONG / SHORT WATCH at a CIP score of " + G(D("min_score")) + "; day trade top " + std::to_string((long long)D("daytrade_top")) +
                " at a Day_Trade_Score of " + G(D("daytrade_min_score")) + ".");
    L.push_back("Liquidity warning past a " + G(D("max_spread_pct")) + "% spread or under " + N0(D("min_depth_usd")) + " of depth; order books " +
                (B("book") ? "fetched" : "not fetched") + ".");
    L.push_back("Plans run to " + S("flatten_time") + " ET; weekends at " + G(D("weekend_size")) + " of normal size.");
  } else if(n == "oca_tam" || n == "oca_fam") {
    L.push_back("Looks at the " + std::to_string((long long)D("pool")) + (n == "oca_tam" ? " most traded" : " largest") +
                " coins with at least " + N0(D("min_quote_volume")) + " of 24 h volume" +
                (n == "oca_fam" ? " and a " + N0(D("min_market_cap")) + " market cap" : "") + ".");
    L.push_back("Top " + std::to_string((long long)D("top")) + " at a score of " + G(D("min_score")) + "; a plan lasts at most " +
                std::to_string((long long)D("max_hold_days")) + " days, then " + std::to_string((long long)D("cooldown_days")) + " days of cooldown.");
    if(n == "oca_tam") L.push_back("Stops at most " + G(100 * D("max_stop_pct")) + "% under the entry.");
  } else if(n == "oca_cip_manager") {
    long long c = std::max(1LL, (long long)D("cadence_min"));
    std::string daily;
    for(auto &d : e["daily"]) daily += (daily.empty() ? "" : "; ") + d.value("at", std::string()) + " " + JoinList(d.value("jobs", json::array()), ", ");
    L.push_back("CIP runs every " + std::to_string((long long)D("cadence_min")) + " minutes (" + std::to_string(1440 / c) + " a day)" +
                (B("shorts_enabled") ? " with the shorts scan" : "") + "; market_follow every " +
                (D("follow_every_min") ? std::to_string((long long)D("follow_every_min")) : std::string("never")) + " minutes.");
    L.push_back("Daily: " + daily);
  } else if(n.rfind("oca_hold_manager/", 0) == 0) {
    std::string m = n.substr(17);
    for(auto &ch : m) ch = (char)toupper((unsigned char)ch);
    L.push_back(m + " runs every " + std::to_string((long long)D("every_min")) + " minutes at offset " + std::to_string((long long)D("offset_min")) +
                " (" + std::to_string(1440 / std::max(1LL, (long long)D("every_min"))) + " a day).");
  } else if(n == "oca_news_manager") {
    std::string t;
    for(auto &x : e["tasks"]) t += (t.empty() ? "" : "; ") + JoinList(x.value("jobs", json::array()), ", ") + " every " + std::to_string(x.value("every_min", 0)) + " minutes";
    L.push_back(t);
  } else if(n == "oca_trader_manager") {
    L.push_back("The " + S("mode") + " trader cycles every " + std::to_string((long long)D("cycle_sec")) + " seconds" +
                (B("shorts_enabled") ? " with the short trader" : "") + " and flattens at " + S("flatten_at") + " ET.");
  }
  return L;
}

// ---- one file's edits (oca_public settings_gui Model / FileModel) ----
struct FileState {
  std::unique_ptr<st::Store> store;
  st::Loaded loaded;
  json saved, edits = json::object();
  std::map<std::string, std::string> bad;
  void Reload() { loaded = store->read(); saved = store->effective(loaded.overrides); edits = json::object(); bad.clear(); }
  json Value(const std::string &k) const { return edits.contains(k) ? edits[k] : saved[k]; }
  json Values() const { json v = saved; for(auto &kv : edits.items()) v[kv.key()] = kv.value(); return v; }
  std::string SetText(const st::Setting &s, const std::string &text) {
    json v;
    try { v = st::from_text(s, text); } catch(const std::exception &e) { bad[s.key] = e.what(); return e.what(); }
    bad.erase(s.key);
    if(v == saved[s.key]) edits.erase(s.key); else edits[s.key] = v;
    return "";
  }
  std::vector<std::string> Problems(bool confirm_block) const {
    std::vector<std::string> out;
    for(auto &kv : bad) out.push_back(kv.first + ": " + kv.second);
    if(!out.empty()) return out;
    return store->check(json::parse(store->compact(Values()).dump()), confirm_block);
  }
};

class SettingsFrame;

// ---- a tab of settings files: picker(s), the form, the impact panel ----
class FilePage : public wxPanel {
 public:
  FilePage(wxWindow *parent, SettingsFrame *frame, const std::vector<const st::Spec *> &specs, bool groups, const std::string &label);
  void SetRoot(const std::string &root, bool production);
  int Unsaved() const { int n = 0; for(auto &f : files_) n += (int)f->edits.size(); return n; }
  void ShowFile();

 private:
  SettingsFrame *frame_;
  std::vector<const st::Spec *> specs_;
  std::vector<std::unique_ptr<FileState>> files_;
  bool groups_, production_ = true;
  wxChoice *file_pick_ = nullptr, *group_pick_ = nullptr;
  wxStaticText *status_, *path_;
  wxScrolledWindow *form_;
  wxTextCtrl *impact_;
  std::map<std::string, wxWindow *> ctrls_;

  FileState &Cur() { return *files_[file_pick_ ? std::max(0, file_pick_->GetSelection()) : 0]; }
  const st::Spec &Spec() { return *specs_[file_pick_ ? std::max(0, file_pick_->GetSelection()) : 0]; }
  void FillGroups();
  void Edited(const st::Setting &s);
  void Colour(const std::string &key);
  void Refresh();
  void OnSave();
  void OnReload();
  void OnUndo();
};

class SettingsFrame : public wxFrame {
 public:
  SettingsFrame(const std::string &main_root, const std::string &core);
  void FillHistory();

 private:
  std::string main_root_;
  std::vector<DataRoot> roots_;
  wxChoice *root_pick_;
  FilePage *trader_, *models_, *managers_;
  wxListCtrl *hist_;
  wxTextCtrl *detail_;
  std::vector<json> records_;
  std::string root_;
  bool production_ = true;
  void SetRoot();
  void OnRestore();
  void OnClose(wxCloseEvent &ev);
};

FilePage::FilePage(wxWindow *parent, SettingsFrame *frame, const std::vector<const st::Spec *> &specs, bool groups, const std::string &label)
    : wxPanel(parent), frame_(frame), specs_(specs), groups_(groups) {
  wxBoxSizer *top = new wxBoxSizer(wxVERTICAL);
  wxBoxSizer *bar = new wxBoxSizer(wxHORIZONTAL);
  if(specs.size() > 1) {
    bar->Add(new wxStaticText(this, wxID_ANY, wxString::FromUTF8(label)), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    file_pick_ = new wxChoice(this, wxID_ANY);
    for(auto *s : specs) file_pick_->Append(wxString::FromUTF8(s->title));
    file_pick_->SetSelection(0);
    file_pick_->Bind(wxEVT_CHOICE, [this](wxCommandEvent &) { FillGroups(); ShowFile(); });
    bar->Add(file_pick_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 12);
  }
  if(groups) {
    bar->Add(new wxStaticText(this, wxID_ANY, "Group"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    group_pick_ = new wxChoice(this, wxID_ANY);
    group_pick_->Bind(wxEVT_CHOICE, [this](wxCommandEvent &) { ShowFile(); });
    bar->Add(group_pick_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 12);
  }
  status_ = new wxStaticText(this, wxID_ANY, "");
  bar->Add(status_, 1, wxALIGN_CENTER_VERTICAL | wxLEFT, 6);
  wxButton *undo = new wxButton(this, wxID_ANY, "Undo edits"), *reload = new wxButton(this, wxID_ANY, "Reload"),
           *save = new wxButton(this, wxID_ANY, "Save...");
  undo->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { OnUndo(); });
  reload->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { OnReload(); });
  save->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { OnSave(); });
  bar->Add(undo, 0, wxLEFT, 4);
  bar->Add(reload, 0, wxLEFT, 4);
  bar->Add(save, 0, wxLEFT, 4);
  top->Add(bar, 0, wxEXPAND | wxALL, 8);
  path_ = new wxStaticText(this, wxID_ANY, "");
  path_->SetForegroundColour(pal.muted);
  top->Add(path_, 0, wxLEFT | wxRIGHT, 10);
  wxSplitterWindow *split = new wxSplitterWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxSP_LIVE_UPDATE | wxSP_3DSASH);
  form_ = new wxScrolledWindow(split, wxID_ANY);
  form_->SetScrollRate(0, 16);
  wxPanel *right = new wxPanel(split);
  wxBoxSizer *rs = new wxBoxSizer(wxVERTICAL);
  wxStaticText *rt = new wxStaticText(right, wxID_ANY, "What these settings do (edited, then saved when different)");
  rt->SetFont(UiFont(10, true));
  rs->Add(rt, 0, wxALL, 6);
  impact_ = new wxTextCtrl(right, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxTE_MULTILINE | wxTE_READONLY | wxTE_WORDWRAP);
  rs->Add(impact_, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 6);
  right->SetSizer(rs);
  split->SplitVertically(form_, right, -420);
  split->SetSashGravity(0.65);
  split->SetMinimumPaneSize(240);
  top->Add(split, 1, wxEXPAND | wxALL, 6);
  SetSizer(top);
}

void FilePage::SetRoot(const std::string &root, bool production) {
  production_ = production;
  files_.clear();
  for(auto *s : specs_) {
    auto f = std::make_unique<FileState>();
    f->store = std::make_unique<st::Store>(*s, root);
    f->Reload();
    files_.push_back(std::move(f));
  }
  FillGroups();
  ShowFile();
}

void FilePage::FillGroups() {
  if(!group_pick_) return;
  std::string cur = group_pick_->GetSelection() >= 0 ? group_pick_->GetStringSelection().utf8_string() : "";
  group_pick_->Clear();
  std::vector<std::string> gs;
  for(auto &s : Spec().settings)
    if(std::find(gs.begin(), gs.end(), s.group) == gs.end()) gs.push_back(s.group);
  for(auto &g : gs) group_pick_->Append(wxString::FromUTF8(g == "Live" ? "Live (real money limits)" : g));
  int sel = group_pick_->FindString(wxString::FromUTF8(cur));
  group_pick_->SetSelection(sel >= 0 ? sel : 0);
}

void FilePage::ShowFile() {
  form_->Freeze();
  form_->DestroyChildren();
  ctrls_.clear();
  FileState &f = Cur();
  const st::Spec &sp = Spec();
  path_->SetLabel(wxString::FromUTF8(f.store->path + (f.loaded.exists ? "  (saved file)" : "  (no file yet: the defaults)")));
  std::string group = group_pick_ ? group_pick_->GetStringSelection().utf8_string() : "";
  if(group == "Live (real money limits)") group = "Live";
  wxFlexGridSizer *grid = new wxFlexGridSizer(2, 4, 10);
  grid->AddGrowableCol(1, 1);
  wxBoxSizer *outer = new wxBoxSizer(wxVERTICAL);
  std::string last_group;
  for(auto &s : sp.settings) {
    if(group_pick_ && s.group != group) continue;
    if(!group_pick_ && sp.kind == "model" && s.group != last_group) {
      last_group = s.group;
      wxStaticText *h = new wxStaticText(form_, wxID_ANY, wxString::FromUTF8(s.group));
      h->SetFont(UiFont(11, true));
      grid->Add(h, 0, wxTOP, 10);
      grid->AddSpacer(0);
    }
    wxStaticText *name = new wxStaticText(form_, wxID_ANY, wxString::FromUTF8(s.key + (s.live_only ? "  (LIVE)" : "")));
    name->SetFont(UiFont(10, true));
    if(s.live_only) name->SetForegroundColour(pal.live);
    grid->Add(name, 0, wxALIGN_CENTER_VERTICAL | wxTOP, 6);
    wxWindow *ctl;
    std::string text = st::to_text(s, f.Value(s.key));
    auto it = st::catalog().choices.find(s.key);
    if(s.kind == "bool" || s.kind == "choice") {
      wxChoice *c = new wxChoice(form_, wxID_ANY);
      if(s.kind == "bool") { c->Append("true"); c->Append("false"); }
      else if(it != st::catalog().choices.end()) for(auto &x : it->second) c->Append(wxString::FromUTF8(x));
      c->SetStringSelection(wxString::FromUTF8(text));
      const st::Setting *sptr = &s;
      c->Bind(wxEVT_CHOICE, [this, sptr](wxCommandEvent &) { Edited(*sptr); });
      ctl = c;
    } else {
      long style = s.kind == "json" ? wxTE_MULTILINE : 0;
      wxTextCtrl *t = new wxTextCtrl(form_, wxID_ANY, wxString::FromUTF8(text), wxDefaultPosition,
                                     wxSize(s.kind == "json" ? 520 : 280, s.kind == "json" ? 70 : -1), style);
      const st::Setting *sptr = &s;
      t->Bind(wxEVT_TEXT, [this, sptr](wxCommandEvent &) { Edited(*sptr); });
      ctl = t;
    }
    ctrls_[s.key] = ctl;
    grid->Add(ctl, 0, wxTOP | (s.kind == "json" ? wxEXPAND : 0), 6);
    grid->AddSpacer(0);
    wxStaticText *help = new wxStaticText(form_, wxID_ANY, wxString::FromUTF8(s.help + "  [default " + st::to_text(s, s.def) + "]"));
    help->SetForegroundColour(pal.text2);
    help->Wrap(620);
    grid->Add(help, 0, wxBOTTOM, 2);
    Colour(s.key);
  }
  outer->Add(grid, 0, wxEXPAND | wxALL, 10);
  form_->SetSizer(outer);
  form_->FitInside();
  form_->Scroll(0, 0);
  form_->Thaw();
  Refresh();
}

void FilePage::Edited(const st::Setting &s) {
  wxWindow *w = ctrls_[s.key];
  std::string text = dynamic_cast<wxChoice *>(w) ? ((wxChoice *)w)->GetStringSelection().utf8_string() : ((wxTextCtrl *)w)->GetValue().utf8_string();
  Cur().SetText(s, text);
  Colour(s.key);
  Refresh();
}

void FilePage::Colour(const std::string &key) {
  wxTextCtrl *t = dynamic_cast<wxTextCtrl *>(ctrls_[key]);
  if(!t) return;
  FileState &f = Cur();
  t->SetBackgroundColour(f.bad.count(key) ? pal.bad : f.edits.contains(key) ? pal.changed : wxNullColour);
  t->Refresh();
}

void FilePage::Refresh() {
  FileState &f = Cur();
  auto probs = f.Problems(true);
  int n = (int)f.edits.size();
  status_->SetLabel(wxString::FromUTF8(std::to_string(n) + " unsaved change" + (n == 1 ? "" : "s") + (probs.empty() ? "" : "; " + probs[0])));
  status_->SetForegroundColour(probs.empty() ? pal.text2 : pal.down);
  auto now = Impact(Spec(), f.store->effective(f.Values())), was = Impact(Spec(), f.saved);
  std::string text;
  for(size_t i = 0; i < now.size(); i++) {
    text += now[i] + "\n";
    if(i < was.size() && was[i] != now[i]) text += "   saved: " + was[i] + "\n";
    text += "\n";
  }
  impact_->ChangeValue(wxString::FromUTF8(text));
}

void FilePage::OnUndo() {
  Cur().edits = json::object();
  Cur().bad.clear();
  ShowFile();
}

void FilePage::OnReload() {
  if(Unsaved() && !Ask(this, "Reload", "Drop the unsaved changes?", "Drop them")) return;
  for(auto &f : files_) f->Reload();
  ShowFile();
}

void FilePage::OnSave() {
  FileState &f = Cur();
  const st::Spec &sp = Spec();
  bool confirm = false;
  if(sp.kind == "trade") {
    std::string was = f.saved.value("downtrend_gate", ""), now = f.Value("downtrend_gate").get<std::string>();
    if(now == "block" && was != "block") {
      std::string typed = AskText(this, "Block buys in a downtrend",
                                  "This makes the downtrend gate REFUSE entries. The owner's rule: only with the owner's OK.\n\nType BLOCK to go ahead.", "Go ahead");
      if(typed != "BLOCK") return;
    }
    confirm = now == "block";
  }
  auto probs = f.Problems(confirm);
  if(!probs.empty()) {
    std::string m;
    for(auto &p : probs) m += p + "\n";
    Tell(this, "Not saved", wxString::FromUTF8(m), MsgKind::error);
    return;
  }
  if(f.edits.empty()) { Tell(this, "Nothing to save", "No setting was changed."); return; }
  std::string changes;
  bool live = false;
  for(auto &s : sp.settings)
    if(f.edits.contains(s.key)) {
      changes += s.key + ": " + st::to_text(s, f.saved[s.key]) + " -> " + st::to_text(s, f.edits[s.key]) + "\n";
      if(s.live_only) live = true;
    }
  if(live && production_ &&
     !Ask(this, "Change the LIVE limits", wxString::FromUTF8("These are the real money limits of the live Coinbase trader:\n\n" + changes +
                                                             "\nThe trader uses them on its next cycle."),
          "Change the live limits", "Cancel", MsgKind::warning, pal.live))
    return;
  std::string note = AskText(this, "Save " + wxString::FromUTF8(sp.file), wxString::FromUTF8("Why? (a note for the change history)\n\n" + changes));
  if(note.empty()) return;
  try {
    f.store->save(f.Values(), f.loaded, note, "", confirm);
  } catch(const std::exception &e) {
    Tell(this, "Not saved", wxString::FromUTF8(e.what()), MsgKind::error);
    return;
  }
  f.Reload();
  ShowFile();
  frame_->FillHistory();
  Tell(this, "Saved", sp.kind == "trade" ? "Saved. The trader reads it on its next cycle."
                      : sp.kind == "model" ? "Saved. The next run reads it."
                                           : "Saved. The manager reloads it within a few seconds.");
}

SettingsFrame::SettingsFrame(const std::string &main_root, const std::string &core)
    : wxFrame(nullptr, wxID_ANY, "OCA settings"), main_root_(main_root) {
  SetOcaIcons(this);
  AddOcaHelpMenu(this);
  wxPanel *p = new wxPanel(this);
  wxBoxSizer *top = new wxBoxSizer(wxVERTICAL);
  wxBoxSizer *bar = new wxBoxSizer(wxHORIZONTAL);
  wxStaticText *title = new wxStaticText(p, wxID_ANY, "OCA settings");
  title->SetFont(UiFont(13, true));
  bar->Add(title, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 16);
  bar->Add(new wxStaticText(p, wxID_ANY, "Data"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
  roots_ = DataRoots(main_root);
  root_pick_ = RootChoice(p, roots_, core);
  KeepRootsFresh(this, root_pick_, &roots_, main_root);
  root_pick_->Bind(wxEVT_CHOICE, [this](wxCommandEvent &) {
    if(trader_->Unsaved() + models_->Unsaved() + managers_->Unsaved() &&
       !Ask(this, "Switch", "Drop the unsaved changes?", "Drop them")) return;
    SetRoot();
  });
  bar->Add(root_pick_, 0, wxALIGN_CENTER_VERTICAL);
  wxStaticText *note = new wxStaticText(p, wxID_ANY, "  Every change applies without a restart.");
  note->SetForegroundColour(pal.muted);
  bar->Add(note, 0, wxALIGN_CENTER_VERTICAL);
  top->Add(bar, 0, wxEXPAND | wxALL, 8);
  wxNotebook *nb = new wxNotebook(p, wxID_ANY);
  std::vector<const st::Spec *> trade, models, managers;
  for(auto &s : st::catalog().specs) (s.kind == "trade" ? trade : s.kind == "model" ? models : managers).push_back(&s);
  trader_ = new FilePage(nb, this, trade, true, "");
  models_ = new FilePage(nb, this, models, false, "Model");
  managers_ = new FilePage(nb, this, managers, false, "Manager");
  nb->AddPage(trader_, "Trader");
  nb->AddPage(models_, "Models");
  nb->AddPage(managers_, "Managers");
  wxPanel *hp = new wxPanel(nb);
  wxBoxSizer *hs = new wxBoxSizer(wxVERTICAL);
  hist_ = new wxListCtrl(hp, wxID_ANY, wxDefaultPosition, wxSize(-1, 280), wxLC_REPORT | wxLC_SINGLE_SEL);
  const char *cols[] = {"Time", "File", "Who", "Note", "Changes"};
  int widths[] = {190, 230, 90, 280, 600};
  for(int i = 0; i < 5; i++) hist_->InsertColumn(i, cols[i], wxLIST_FORMAT_LEFT, widths[i]);
  hist_->Bind(wxEVT_LIST_ITEM_SELECTED, [this](wxListEvent &e) {
    long i = e.GetIndex();
    if(i >= 0 && i < (long)records_.size()) detail_->ChangeValue(wxString::FromUTF8(records_[i].dump(2)));
  });
  hs->Add(hist_, 0, wxEXPAND | wxALL, 8);
  wxButton *restore = new wxButton(hp, wxID_ANY, "Restore the settings from before this change...");
  restore->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { OnRestore(); });
  hs->Add(restore, 0, wxLEFT, 8);
  detail_ = new wxTextCtrl(hp, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxTE_MULTILINE | wxTE_READONLY);
  detail_->SetFont(wxFont(wxFontInfo(9).Family(wxFONTFAMILY_TELETYPE)));
  hs->Add(detail_, 1, wxEXPAND | wxALL, 8);
  hp->SetSizer(hs);
  nb->AddPage(hp, "Change history");
  top->Add(nb, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 6);
  p->SetSizer(top);
  Bind(wxEVT_CLOSE_WINDOW, &SettingsFrame::OnClose, this);
  SetRoot();
  OpenSize(this, wxSize(1300, 860));
}

void SettingsFrame::SetRoot() {
  int i = std::max(0, root_pick_->GetSelection());
  root_ = roots_[i].root;
  production_ = roots_[i].production;
  SetTitle(wxString::FromUTF8("OCA settings: " + roots_[i].label));
  trader_->SetRoot(root_, production_);
  models_->SetRoot(root_, production_);
  managers_->SetRoot(root_, production_);
  FillHistory();
}

void SettingsFrame::FillHistory() {
  auto h = st::history(root_);
  records_.assign(h.rbegin(), h.rend());
  hist_->DeleteAllItems();
  for(size_t i = 0; i < records_.size(); i++) {
    const json &r = records_[i];
    std::string ch;
    for(auto &c : r.value("changes", json::array()))
      ch += (ch.empty() ? "" : ", ") + c.value("key", std::string()) + " " + c.value("old", json()).dump() + "->" + c.value("new", json()).dump();
    long row = hist_->InsertItem((long)i, wxString::FromUTF8(r.value("time", "")));
    hist_->SetItem(row, 1, wxString::FromUTF8(r.value("file", "trade_settings.json")));
    hist_->SetItem(row, 2, wxString::FromUTF8(r.value("actor", "")));
    hist_->SetItem(row, 3, wxString::FromUTF8(r.value("note", "")));
    hist_->SetItem(row, 4, wxString::FromUTF8(ch));
  }
  detail_->ChangeValue("");
}

void SettingsFrame::OnRestore() {
  long i = hist_->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED);
  if(i < 0 || i >= (long)records_.size()) { Tell(this, "Restore", "Pick a change in the list first."); return; }
  const json &r = records_[i];
  std::string file = r.value("file", "trade_settings.json");
  const st::Spec *sp = st::catalog().find(file);
  if(!sp) { Tell(this, "Not restored", wxString::FromUTF8(file + " is not a file this window edits"), MsgKind::error); return; }
  std::string note = AskText(this, "Restore", wxString::FromUTF8("Why? (puts " + file + " back as it was before " + r.value("time", "") + ")"), "Restore");
  if(note.empty()) return;
  try {
    st::Store s(*sp, root_);
    json before = r.value("before", json::object());
    s.restore(r, note, "", before.is_object() && before.value("downtrend_gate", "") == "block");
  } catch(const std::exception &e) {
    Tell(this, "Not restored", wxString::FromUTF8(e.what()), MsgKind::error);
    return;
  }
  SetRoot();
}

void SettingsFrame::OnClose(wxCloseEvent &ev) {
  int n = trader_->Unsaved() + models_->Unsaved() + managers_->Unsaved();
  if(n && ev.CanVeto() && !Ask(this, "Quit", wxString::Format("Quit without saving %d change%s?", n, n == 1 ? "" : "s"), "Quit")) {
    ev.Veto();
    return;
  }
  Destroy();
}

class App : public wxApp {
 public:
  bool OnInit() override {
    std::string core, data;
    for(int i = 1; i < argc; i++) {
      std::string a = argv[i].utf8_string();
      if(a == "--core" && i + 1 < argc) core = argv[++i].utf8_string();
      else if(a.rfind("--core=", 0) == 0) core = a.substr(7);
      else if(a == "--data" && i + 1 < argc) data = argv[++i].utf8_string();
      else if(a.rfind("--data=", 0) == 0) data = a.substr(7);
      else if(a == "--help" || a == "-h") {
        printf("usage: oca_settings [--core NAME] [--data DIR]\n");
        return false;
      }
    }
    pal.Load();
    SettingsFrame *f = new SettingsFrame(data.empty() ? MainRoot() : data, core);
    f->Show();
    return true;
  }
};

wxIMPLEMENT_APP(App);
