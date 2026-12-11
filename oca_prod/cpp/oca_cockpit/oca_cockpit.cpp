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
// oca_cockpit: one window that shows where every OCA account stands and what every trader is doing, in real time
// (native wxWidgets, static wx 3.3.4; OSA's osa_cockpit carried over). Read only: it never places, cancels or
// changes anything.
//
//   oca_cockpit [--data DIR] [--every SEC] [--dump]
//
// On top: the clock (ET) and how fresh each source is (CIP list, prices, process check), "Are we making money?"
// (the live account's P&L, else NOT TRADING LIVE YET), a red line when a kill switch is tripped, a settings file
// was refused or a manager is not running, then one card per account (production live, live preview, virtual,
// virtual futures, each dev core's): cash or P&L today and to date, wins and losses, today's goal, the trader's
// pulse. Tabs: Positions now, Working orders, Today (the ledgers: orders, fills, cancels, refusals), Refusals,
// Round trips, Days, Health (process check, managers, regime). Refreshes every 10 seconds (--every).
// --dump prints the same as text and exits (headless checks).
// ----------------------------------------------------------- //
#include <wx/wx.h>
#include <wx/dcbuffer.h>
#include <wx/listctrl.h>
#include <wx/notebook.h>

#include <cmath>
#include <iostream>
#include <numeric>
#include <set>

#include "cockpit_model.h"
#include "trader_actions.h"
#include "view_common.h"

using namespace ocamon;
namespace ck = ocamon::cockpit;

static std::vector<ck::Root> RootsOf(const std::string &main_root) {
  std::vector<ck::Root> out;
  for(auto &d : DataRoots(main_root)) out.push_back({d.name, d.root, d.production});
  return out;
}

static std::string M(double v, bool sign = false) { return std::isnan(v) ? "-" : Money(v, sign); }
static std::string P(double v) {      // a price: 4 significant digits at least, never an exponent
  if(std::isnan(v)) return "-";
  char b[48];
  if(v >= 100) snprintf(b, sizeof(b), "%.2f", v);
  else if(v >= 1) snprintf(b, sizeof(b), "%.4f", v);
  else if(v <= 0) snprintf(b, sizeof(b), "%g", v);
  else {
    int d = 4 + (int)std::ceil(-std::log10(v));
    snprintf(b, sizeof(b), "%.*f", std::min(d, 12), v);
  }
  return b;
}
static std::string Q(double q) {      // a quantity: whole coins grouped, else up to 6 decimals
  if(q >= 1000) {
    char d[48];
    snprintf(d, sizeof(d), "%.0f", std::round(q));
    std::string w = d, out;
    for(size_t i = 0; i < w.size(); i++) { out += w[i]; size_t left = w.size() - i - 1; if(left && left % 3 == 0) out += ','; }
    return out;
  }
  char b[48];
  snprintf(b, sizeof(b), "%.6g", q);
  return b;
}

// the red lines over everything
static std::vector<std::string> Alarms(const ck::Snapshot &s) {
  std::vector<std::string> out;
  std::set<std::string> kills;
  for(auto &a : s.accounts) if(!a.kill.empty()) kills.insert((a.production ? std::string("production") : "dev " + a.root_name) + ": " + a.kill);
  for(auto &k : kills) out.push_back("KILL SWITCH " + k);
  if(s.settings_problems.is_object())
    for(auto &kv : s.settings_problems.items()) out.push_back("SETTINGS " + kv.key() + ".json refused (defaults in use): " + ck::str(kv.value(), "error"));
  for(auto &m : s.managers) if(m.state == "NOT RUNNING") out.push_back("MANAGER " + m.name + " not running (heartbeat " + ck::age_text(m.heartbeat_age) + ")");
  for(auto &a : s.accounts) if(a.errors) out.push_back(a.label() + ": " + std::to_string(a.errors) + " broker errors today");
  return out;
}

static std::vector<std::string> CardLines(const ck::Account &a, std::string &value, wxColour &colour, long long now) {
  std::vector<std::string> L;
  colour = pal.text;
  if(a.has_summary) {
    value = "today " + M(a.today_net, true);
    colour = a.today_net > 0 ? pal.up : a.today_net < 0 ? pal.down : pal.text;
    L.push_back("to date " + M(a.to_date_net, true) + ", " + std::to_string(a.wins) + " won / " + std::to_string(a.losses) + " lost");
  } else if(a.preview()) {
    value = std::to_string(a.previews) + " orders checked";
    L.push_back("live preview: Coinbase checks each order, none is placed");
  } else if(a.has_account) {
    value = "cash " + M(a.cash);
    L.push_back("start " + M(a.start_cash));
  } else value = "no account yet";
  if(a.has_account) {
    double open = a.open_value(), pnl = a.open_pnl();
    L.push_back(std::to_string(a.positions.size()) + " open " + M(open) + (pnl != 0 ? " (" + M(pnl, true) + " est.)" : "") + ", " +
                std::to_string(a.working.size()) + " orders working");
  }
  if(a.goal.is_object())
    L.push_back("goal today " + M(ck::num(a.goal, "day_target")) + ", left " + M(ck::num(a.goal, "remaining")) + ", " +
                std::to_string((int)ck::num(a.goal, "entries_left")) + " entries left");
  std::string pulse = a.cycle_age < 0 ? "no trader cycle yet" : "trader cycle " + ck::age_text(a.cycle_age) +
                      (a.ledger_age < 0 ? ", no ledger today" : ", ledger " + ck::age_text(a.ledger_age));
  if(a.cycle_age > 300) pulse = "STALE: " + pulse;
  if(!a.kill.empty()) pulse = "KILLED: " + a.kill;
  L.push_back(pulse);
  L.push_back(std::to_string(a.placed) + " placed, " + std::to_string(a.fills) + " filled, " + std::to_string(a.cancels) + " cancelled, " +
              std::to_string(a.refusals.empty() ? 0 : (int)std::accumulate(a.refusals.begin(), a.refusals.end(), 0, [](int t, auto &kv) { return t + kv.second; })) +
              " refused today");
  (void)now;
  return L;
}

// ---- the painted top: clock bar, verdict, alarms, cards ----
class TopPanel : public wxPanel {
 public:
  explicit TopPanel(wxWindow *parent) : wxPanel(parent, wxID_ANY) {
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    Bind(wxEVT_PAINT, &TopPanel::OnPaint, this);
    Bind(wxEVT_SIZE, [this](wxSizeEvent &e) { Refresh(); e.Skip(); });
    Bind(wxEVT_RIGHT_DOWN, [this](wxMouseEvent &e) {
      for(size_t i = 0; i < cards_.size(); i++)
        if(cards_[i].Contains(e.GetPosition()) && on_card_menu) { on_card_menu(i); return; }
    });
  }
  std::function<void(size_t)> on_card_menu;
  void Set(const ck::Snapshot *s) {
    s_ = s;
    int cols = std::max(1, (GetClientSize().GetWidth() - 16) / 330);
    int rows = ((int)s->accounts.size() + cols - 1) / cols;
    int h = 96 + (int)Alarms(*s).size() * 20 + rows * 152;
    SetMinSize(wxSize(-1, h));
    GetParent()->Layout();
    Refresh();
  }

 private:
  const ck::Snapshot *s_ = nullptr;
  std::vector<wxRect> cards_;
  void OnPaint(wxPaintEvent &) {
    wxAutoBufferedPaintDC dc(this);
    dc.SetBackground(wxBrush(pal.bg));
    dc.Clear();
    if(!s_) return;
    const ck::Snapshot &s = *s_;
    int W = GetClientSize().GetWidth();
    wxFont big = UiFont(14, true), mid = UiFont(10.5, true), small = UiFont(9);
    Text(dc, "OCA cockpit", 12, 8, pal.text, big);
    std::string clock = s.et_clock + "   CIP list " + ck::age_text(s.cip_age) + "   prices " + ck::age_text(s.prices_age) +
                        "   process check " + ck::age_text(s.check_age);
    if(s.regime.is_object())
      clock += "   regime " + ck::str(s.regime, "computed_state") + " (BTC " + Fmt("%.1f", ck::num(s.regime, "drawdown_pct")) + "% under its high, fear & greed " +
               std::to_string((int)ck::num(s.regime, "fear_greed")) + ")";
    Text(dc, ocamon::Fit(dc, clock, W - 180, small), 160, 14, pal.text2, small);
    std::string v = ck::verdict(s);
    bool notyet = v.find("NOT TRADING") != std::string::npos;
    Text(dc, "Are we making money?  " + v, 12, 40, notyet ? pal.warn : pal.text, mid);
    // the best non-live account to date
    std::string best;
    double bn = -1e18;
    for(auto &a : s.accounts) if(a.has_summary && !std::isnan(a.to_date_net) && a.to_date_net > bn) { bn = a.to_date_net; best = a.label(); }
    if(!best.empty()) Text(dc, "Best account to date: " + best + " " + M(bn, true), 12, 62, bn >= 0 ? pal.up : pal.down, small);
    int y = 84;
    for(auto &al : Alarms(s)) {
      Text(dc, ocamon::Fit(dc, al, W - 24, mid), 12, y, pal.live, mid);
      y += 20;
    }
    int cols = std::max(1, (W - 16) / 330), cw = (W - 16 - (cols - 1) * 10) / cols, i = 0;
    for(auto &a : s.accounts) {
      int x = 8 + (i % cols) * (cw + 10), yy = y + 4 + (i / cols) * 152;
      std::string value;
      wxColour colour;
      auto lines = CardLines(a, value, colour, s.now);
      wxColour frame = a.live() ? pal.live : a.preview() ? pal.warn : !a.kill.empty() ? pal.down : pal.border;
      std::string hc = ControlsLine(TraderTarget{a.root, a.mode, ""});
      if(!hc.empty()) lines.insert(lines.begin(), hc);
      Card(dc, x, yy, cw, 144, (a.live() ? "REAL MONEY  " : "") + a.label(), value, colour, lines, frame);
      if(cards_.size() <= (size_t)i) cards_.resize(i + 1);
      cards_[i] = wxRect(x, yy, cw, 144);
      i++;
    }
  }
};

class List : public wxListCtrl {
 public:
  List(wxWindow *parent, const std::vector<std::pair<std::string, int>> &cols)
      : wxListCtrl(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxLC_REPORT | wxLC_SINGLE_SEL) {
    for(size_t i = 0; i < cols.size(); i++) InsertColumn((long)i, wxString::FromUTF8(cols[i].first), wxLIST_FORMAT_LEFT, cols[i].second);
  }
  void Fill(const std::vector<std::vector<std::string>> &rows, const std::vector<wxColour> &colours = {}) {
    Freeze();
    long top = GetTopItem();
    DeleteAllItems();
    for(size_t r = 0; r < rows.size(); r++) {
      long i = InsertItem((long)r, wxString::FromUTF8(rows[r].empty() ? "" : rows[r][0]));
      for(size_t c = 1; c < rows[r].size(); c++) SetItem(i, (long)c, wxString::FromUTF8(rows[r][c]));
      if(r < colours.size() && colours[r].IsOk()) SetItemTextColour(i, colours[r]);
    }
    if(top > 0 && top < GetItemCount()) EnsureVisible(std::min<long>(GetItemCount() - 1, top + GetCountPerPage() - 1));
    Thaw();
  }
};

static std::string F(const std::map<std::string, std::string> &r, const char *k) {
  auto it = r.find(k);
  return it == r.end() ? std::string() : it->second;
}

// ---- the tables (also the --dump text) ----
struct RowRef { TraderTarget t; std::string coin, order; bool held = false; };

struct Tables {
  std::vector<std::vector<std::string>> positions, orders, today, refusals, trips, days, health;
  std::vector<wxColour> pos_c, today_c, trips_c, health_c;
  std::vector<RowRef> pos_ref, ord_ref;       // the account and coin of each row (the right-click actions)
};

static Tables MakeTables(const ck::Snapshot &s, bool colours) {
  Tables t;
  for(auto &a : s.accounts) {
    TraderTarget tt{a.root, a.mode, a.production ? "production" : "dev core " + a.root_name};
    for(auto &p : a.positions) {
      t.pos_ref.push_back({tt, p.product, "", true});
      t.positions.push_back({a.label(), p.product, Q(p.qty), P(p.price), M(p.value()), P(p.avg_buy), M(p.pnl(), true)});
      if(colours) t.pos_c.push_back(std::isnan(p.pnl()) ? wxNullColour : p.pnl() >= 0 ? pal.up : pal.down);
    }
    for(auto &o : a.working) {
      t.ord_ref.push_back({tt, o.product, o.purpose == "entry" ? o.client_id : "", false});
      t.orders.push_back({a.label(), o.product, o.side, o.type, o.leg, o.purpose, Q(o.size), P(o.limit), P(o.stop),
                          M(o.size * (std::isnan(o.limit) ? (std::isnan(o.stop) ? 0 : o.stop) : o.limit)), o.placed_at, o.status});
    }
  }
  std::vector<std::pair<std::string, std::vector<std::string>>> evs;
  for(auto &a : s.accounts)
    for(auto &e : a.events) evs.push_back({e.time, {e.time, a.label(), e.event, e.product, e.text}});
  std::stable_sort(evs.begin(), evs.end(), [](auto &x, auto &y) { return x.first > y.first; });
  for(auto &e : evs) {
    t.today.push_back(e.second);
    if(colours) {
      const std::string &ev = e.second[2];
      t.today_c.push_back(ev == "refused" ? pal.muted : ev == "placed" ? pal.accent : ev == "status" ? pal.up : ev == "flattened" ? pal.warn
                          : ev.find("error") != std::string::npos ? pal.down : wxNullColour);
    }
  }
  for(auto &a : s.accounts) {
    std::vector<std::pair<int, std::string>> rs;
    for(auto &kv : a.refusals) rs.push_back({kv.second, kv.first});
    std::sort(rs.rbegin(), rs.rend());
    for(auto &r : rs) {
      std::string prods;
      for(auto &p : a.refused_products.at(r.second)) prods += (prods.empty() ? "" : ", ") + p;
      t.refusals.push_back({a.label(), std::to_string(r.first), r.second, prods});
    }
  }
  for(auto &a : s.accounts) {
    for(auto it = a.trades.rbegin(); it != a.trades.rend(); ++it) {
      auto &r = *it;
      t.trips.push_back({a.label(), F(r, "Day"), F(r, "Product"), F(r, "Entry"), F(r, "Exit_Mode"), F(r, "Result"), M(ck::fnum(F(r, "Net")), true),
                         Fmt("%.2f%%", 100 * ck::fnum(F(r, "Net_Pct"))), M(ck::fnum(F(r, "Fees"))), M(ck::fnum(F(r, "Cost"))), F(r, "Exits")});
      if(colours) t.trips_c.push_back(ck::fnum(F(r, "Net")) >= 0 ? pal.up : pal.down);
    }
    for(auto it = a.days.rbegin(); it != a.days.rend(); ++it) {
      auto &r = *it;
      t.days.push_back({a.label(), F(r, "Day"), F(r, "Trades"), F(r, "Wins"), Fmt("%.0f%%", 100 * ck::fnum(F(r, "Win_Rate"))), M(ck::fnum(F(r, "Net")), true),
                        M(ck::fnum(F(r, "Fees"))), M(ck::fnum(F(r, "Cumulative")), true), F(r, "Note")});
    }
  }
  auto health = [&](const std::string &lv, const std::string &area, const std::string &text) {
    t.health.push_back({lv, area, text});
    if(colours) t.health_c.push_back(lv == "FAIL" ? pal.down : lv == "WARN" ? pal.warn : lv == "PASS" ? pal.up : pal.text2);
  };
  if(s.check.is_object() && s.check.contains("checks"))
    for(auto &c : s.check["checks"]) health(ck::str(c, "level"), ck::str(c, "area"), ck::str(c, "text"));
  for(auto &m : s.managers)
    health(m.state == "running" ? "PASS" : m.state == "stopped" || m.state == "paused" ? "INFO" : "FAIL", "manager " + m.name,
           m.state + ", heartbeat " + ck::age_text(m.heartbeat_age) + (m.last_job.empty() ? "" : ", last " + m.last_job + " rc " + std::to_string(m.last_rc)) +
           (m.why.empty() ? "" : " (" + m.why + ")"));
  if(s.regime.is_object())
    health("INFO", "regime", ck::str(s.regime, "computed_state") + ": BTC " + Fmt("%.1f", ck::num(s.regime, "drawdown_pct")) + "% under its " +
           std::to_string((int)ck::num(s.regime, "high_days")) + " day high, 24 h " + Fmt("%+.1f%%", 100 * ck::num(s.regime, "btc_change_24h")) +
           ", fear & greed " + std::to_string((int)ck::num(s.regime, "fear_greed")) + " " + ck::str(s.regime, "fear_greed_label") +
           ", trader mode " + (s.regime.contains("config") ? ck::str(s.regime["config"], "trader_mode") : ""));
  return t;
}

static const std::vector<std::pair<std::string, int>> POS_COLS = {{"Account", 220}, {"Coin", 120}, {"Qty", 120}, {"Price now", 100}, {"Value", 110}, {"Avg buy (est.)", 110}, {"P&L (est.)", 110}};
static const std::vector<std::pair<std::string, int>> ORD_COLS = {{"Account", 220}, {"Coin", 110}, {"Side", 60}, {"Type", 80}, {"Leg", 50}, {"Purpose", 80}, {"Size", 100}, {"Limit", 90}, {"Stop", 90}, {"Value", 100}, {"Placed", 150}, {"Status", 80}};
static const std::vector<std::pair<std::string, int>> TODAY_COLS = {{"Time", 80}, {"Account", 200}, {"Event", 120}, {"Coin", 110}, {"What", 760}};
static const std::vector<std::pair<std::string, int>> REF_COLS = {{"Account", 220}, {"Times", 60}, {"Reason", 420}, {"Coins", 600}};
static const std::vector<std::pair<std::string, int>> TRIP_COLS = {{"Account", 200}, {"Day", 95}, {"Coin", 110}, {"Entry", 90}, {"Exit mode", 90}, {"Result", 60}, {"Net", 90}, {"Net %", 70}, {"Fees", 80}, {"Cost", 100}, {"Exits", 200}};
static const std::vector<std::pair<std::string, int>> DAY_COLS = {{"Account", 220}, {"Day", 95}, {"Trades", 60}, {"Wins", 50}, {"Win rate", 70}, {"Net", 100}, {"Fees", 90}, {"Cumulative", 100}, {"Note", 300}};
static const std::vector<std::pair<std::string, int>> HEALTH_COLS = {{"Level", 60}, {"Area", 260}, {"What", 900}};

class CockpitFrame : public wxFrame {
 public:
  CockpitFrame(const std::string &main_root, int every) : wxFrame(nullptr, wxID_ANY, "OCA cockpit"), main_root_(main_root), timer_(this) {
    SetOcaIcons(this);
    AddOcaHelpMenu(this);
    SetBackgroundColour(pal.bg);
    wxBoxSizer *top = new wxBoxSizer(wxVERTICAL);
    top_ = new TopPanel(this);
    top->Add(top_, 0, wxEXPAND);
    nb_ = new wxNotebook(this, wxID_ANY);
    pos_ = new List(nb_, POS_COLS); ord_ = new List(nb_, ORD_COLS); today_ = new List(nb_, TODAY_COLS); ref_ = new List(nb_, REF_COLS);
    trips_ = new List(nb_, TRIP_COLS); days_ = new List(nb_, DAY_COLS); health_ = new List(nb_, HEALTH_COLS);
    nb_->AddPage(pos_, "Positions now"); nb_->AddPage(ord_, "Working orders"); nb_->AddPage(today_, "Today");
    nb_->AddPage(ref_, "Refusals"); nb_->AddPage(trips_, "Round trips"); nb_->AddPage(days_, "Days"); nb_->AddPage(health_, "Health");
    top->Add(nb_, 1, wxEXPAND | wxALL, 6);
    wxStaticText *hint = new wxStaticText(this, wxID_ANY, "Right click a position or a working order for its trading actions; right click an account card for the day's.");
    hint->SetForegroundColour(pal.muted);
    wxBoxSizer *bar = new wxBoxSizer(wxHORIZONTAL);
    // HALT (12/10/2026 safeguards): every live switch off at once, no confirmation (turning off never needs one)
    wxButton *halt = new wxButton(this, wxID_ANY, "HALT live trading");
    halt->SetBackgroundColour(wxColour(200, 30, 30));
    halt->SetForegroundColour(*wxWHITE);
    halt->SetToolTip("Turn the live switch off and trip the live kill switch now: nothing reaches Coinbase with the trade key "
                     "until the switch is turned up again with its typed confirm (oca_trader live-switch).");
    halt->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) {
      std::string err = HaltLive(main_root_, "cockpit HALT button");
      wxMessageBox(err.empty() ? "HALT: the live switch is off and the live kill switch is tripped." : "HALT failed: " + err,
                   "OCA HALT", wxOK | (err.empty() ? wxICON_INFORMATION : wxICON_ERROR), this);
      Reload();
    });
    bar->Add(halt, 0, wxRIGHT, 12);
    bar->Add(hint, 1, wxALIGN_CENTER_VERTICAL);
    top->Add(bar, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);
    SetSizer(top);
    pos_->Bind(wxEVT_LIST_ITEM_RIGHT_CLICK, [this](wxListEvent &e) {
      long i = e.GetIndex();
      if(i >= 0 && i < (long)tables_.pos_ref.size()) { RowRef r = tables_.pos_ref[i]; CoinMenu(this, r.t, r.coin, true, "", [this]() { Reload(); }); }
    });
    ord_->Bind(wxEVT_LIST_ITEM_RIGHT_CLICK, [this](wxListEvent &e) {
      long i = e.GetIndex();
      if(i >= 0 && i < (long)tables_.ord_ref.size()) {
        RowRef r = tables_.ord_ref[i];
        bool held = false;
        for(auto &p : tables_.pos_ref) if(p.coin == r.coin && p.t.root == r.t.root && p.t.mode == r.t.mode) held = true;
        CoinMenu(this, r.t, r.coin, held, r.order, [this]() { Reload(); });
      }
    });
    top_->on_card_menu = [this](size_t i) {
      if(i >= snap_.accounts.size()) return;
      ck::Account a = snap_.accounts[i];
      DayMenu(this, TraderTarget{a.root, a.mode, a.production ? "production" : "dev core " + a.root_name}, [this]() { Reload(); });
    };
    Bind(wxEVT_TIMER, [this](wxTimerEvent &) { Reload(); });
    OpenSize(this, wxSize(1500, 980));
    Reload();
    timer_.Start(std::max(2, every) * 1000);
  }

 private:
  std::string main_root_;
  wxTimer timer_;
  TopPanel *top_;
  wxNotebook *nb_;
  List *pos_, *ord_, *today_, *ref_, *trips_, *days_, *health_;
  ck::Snapshot snap_;
  Tables tables_;

  void Reload() {
    snap_ = ck::load(RootsOf(main_root_));
    tables_ = MakeTables(snap_, true);
    Tables &t = tables_;
    pos_->Fill(t.positions, t.pos_c);
    ord_->Fill(t.orders);
    today_->Fill(t.today, t.today_c);
    ref_->Fill(t.refusals);
    trips_->Fill(t.trips, t.trips_c);
    days_->Fill(t.days);
    health_->Fill(t.health, t.health_c);
    nb_->SetPageText(0, wxString::Format("Positions now (%zu)", t.positions.size()));
    nb_->SetPageText(1, wxString::Format("Working orders (%zu)", t.orders.size()));
    nb_->SetPageText(2, wxString::Format("Today (%zu)", t.today.size()));
    size_t warn = 0;
    for(auto &h : t.health) if(h[0] == "WARN" || h[0] == "FAIL") warn++;
    nb_->SetPageText(6, warn ? wxString::Format("Health (%zu need a look)", warn) : wxString("Health"));
    SetTitle(wxString::FromUTF8("OCA cockpit " + snap_.et_clock));
    top_->Set(&snap_);
  }
};

static void Dump(const std::string &main_root) {
  pal.Load();
  ck::Snapshot s = ck::load(RootsOf(main_root));
  std::cout << "OCA cockpit " << s.et_day << " " << s.et_clock << "; CIP list " << ck::age_text(s.cip_age) << ", prices "
            << ck::age_text(s.prices_age) << " (" << s.prices.size() << " coins), process check " << ck::age_text(s.check_age) << "\n";
  std::cout << "Are we making money? " << ck::verdict(s) << "\n";
  for(auto &a : Alarms(s)) std::cout << "!! " << a << "\n";
  for(auto &a : s.accounts) {
    std::string v;
    wxColour c;
    auto lines = CardLines(a, v, c, s.now);
    std::cout << "\n[" << a.label() << "] " << v << "\n";
    for(auto &l : lines) std::cout << "   " << l << "\n";
  }
  Tables t = MakeTables(s, false);
  auto table = [](const char *name, const std::vector<std::pair<std::string, int>> &cols, const std::vector<std::vector<std::string>> &rows, size_t most) {
    std::cout << "\n== " << name << " (" << rows.size() << ")\n";
    std::string h;
    for(auto &c : cols) h += c.first + " | ";
    std::cout << h << "\n";
    for(size_t i = 0; i < rows.size() && i < most; i++) {
      std::string l;
      for(auto &f : rows[i]) l += f + " | ";
      std::cout << l << "\n";
    }
  };
  table("Positions now", POS_COLS, t.positions, 50);
  table("Working orders", ORD_COLS, t.orders, 50);
  table("Today", TODAY_COLS, t.today, 25);
  table("Refusals", REF_COLS, t.refusals, 25);
  table("Round trips", TRIP_COLS, t.trips, 15);
  table("Days", DAY_COLS, t.days, 15);
  table("Health", HEALTH_COLS, t.health, 80);
}

class App : public wxApp {
 public:
  bool OnInit() override {
    std::string data;
    int every = 10;
    bool dump = false;
    for(int i = 1; i < argc; i++) {
      std::string a = argv[i].utf8_string();
      if(a == "--data" && i + 1 < argc) data = argv[++i].utf8_string();
      else if(a.rfind("--data=", 0) == 0) data = a.substr(7);
      else if(a == "--every" && i + 1 < argc) every = atoi(argv[++i].utf8_string().c_str());
      else if(a.rfind("--every=", 0) == 0) every = atoi(a.substr(8).c_str());
      else if(a == "--dump") dump = true;
      else if(a == "--help" || a == "-h") { printf("usage: oca_cockpit [--data DIR] [--every SEC] [--dump]\n"); return false; }
    }
    if(data.empty()) data = MainRoot();
    if(dump) { Dump(data); return false; }
    pal.Load();
    (new CockpitFrame(data, every))->Show();
    return true;
  }
};

wxIMPLEMENT_APP(App);
