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
// oca_trades: one trader's positions and results (native wxWidgets, static wx 3.3.4; OSA's osa_trades carried over).
// Read only.
//
//   oca_trades [--data DIR] [--core NAME] [--mode MODE] [--dump]
//
// Cards: today (closed + open), open positions (value and estimated P&L), working orders, this week, all days (trades,
// win rate, fees). Charts: net by day (bars) with the running total (line). Tables: open positions, every round trip
// (screeners/cip/trader/cip_trader_trades.csv), the days, and what works: trades, wins, net and average by entry
// style, by exit mode and by how the trade ended. Refreshes every 10 seconds.
// ----------------------------------------------------------- //
#include <wx/wx.h>
#include <wx/dcbuffer.h>
#include <wx/listctrl.h>
#include <wx/notebook.h>

#include <cmath>
#include <iostream>
#include <map>

#include "cockpit_model.h"
#include "trader_actions.h"
#include "view_common.h"

using namespace ocamon;
namespace ck = ocamon::cockpit;

using Row = std::map<std::string, std::string>;
static std::string F(const Row &r, const char *k) { auto it = r.find(k); return it == r.end() ? "" : it->second; }

struct Results {
  ck::Account acct;
  std::vector<Row> trades, days;
  struct Group { int n = 0, wins = 0; double net = 0, fees = 0; };
  std::map<std::string, std::map<std::string, Group>> by;     // "Entry style" / "Exit mode" / "How it ended" -> key -> group
  double week = 0, fees = 0;
  int wins = 0, closed = 0;
};

static Results Load(const std::string &main_root, const std::string &root, const std::string &root_name, bool production, const std::string &mode) {
  Results r;
  ck::Snapshot s = ck::load({{root_name, main_root, true}});     // prices of the main root
  s.accounts.clear();
  ck::Account a;
  a.root_name = root_name; a.root = root; a.mode = mode; a.production = production; a.dir = root + "/trading/coinbase/" + mode;
  ck::load_account(a, s);
  r.acct = a;
  r.trades = a.trades;
  r.days = a.days;
  oca::clock::Local et = oca::clock::to_et(s.now);
  int64_t week_start = et.days - et.weekday;
  for(auto &t : r.trades) {
    std::string res = F(t, "Result");
    double net = ck::fnum(F(t, "Net")), fee = ck::fnum(F(t, "Fees"));
    r.fees += fee;
    std::string d = F(t, "Day");
    if(d.size() == 10) {
      int64_t dd = oca::clock::days_from_civil(std::stoi(d.substr(0, 4)), (unsigned)std::stoi(d.substr(5, 2)), (unsigned)std::stoi(d.substr(8, 2)));
      if(dd >= week_start) r.week += net;
    }
    if(res != "Win" && res != "Loss") continue;
    r.closed++;
    if(res == "Win") r.wins++;
    for(auto &kv : std::vector<std::pair<std::string, std::string>>{{"Entry style", F(t, "Entry")}, {"Exit mode", F(t, "Exit_Mode")},
                                                                      {"How it ended", F(t, "Exits").empty() ? "-" : F(t, "Exits")}}) {
      auto &g = r.by[kv.first][kv.second.empty() ? "-" : kv.second];
      g.n++; g.wins += res == "Win"; g.net += net; g.fees += fee;
    }
  }
  return r;
}

class ChartPanel : public wxPanel {
 public:
  explicit ChartPanel(wxWindow *parent) : wxPanel(parent) {
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetMinSize(wxSize(-1, 330));
    Bind(wxEVT_PAINT, &ChartPanel::OnPaint, this);
    Bind(wxEVT_SIZE, [this](wxSizeEvent &e) { Refresh(); e.Skip(); });
  }
  void Set(const Results *r) { r_ = r; Refresh(); }

 private:
  const Results *r_ = nullptr;
  void OnPaint(wxPaintEvent &) {
    wxAutoBufferedPaintDC dc(this);
    dc.SetBackground(wxBrush(pal.bg));
    dc.Clear();
    if(!r_) return;
    int W = GetClientSize().GetWidth();
    const ck::Account &a = r_->acct;
    wxFont small = UiFont(8.5), mid = UiFont(10, true);
    // cards
    int cw = (W - 16 - 4 * 10) / 5, y = 6;
    double open_pnl = a.open_pnl();
    std::string today = Money(std::isnan(a.today_net) ? 0 : a.today_net, true);
    Card(dc, 8, y, cw, 96, "Today (the trader's report)", today, a.today_net > 0 ? pal.up : a.today_net < 0 ? pal.down : pal.text,
         {std::to_string(a.today_trades) + " trades, " + std::to_string(a.today_wins) + " won"}, a.live() ? pal.live : pal.border);
    Card(dc, 8 + (cw + 10), y, cw, 96, "Open positions", Money(a.open_value()), pal.text,
         {std::to_string(a.positions.size()) + " coins, " + Money(open_pnl, true) + " est."}, pal.border);
    Card(dc, 8 + 2 * (cw + 10), y, cw, 96, "Working orders", std::to_string(a.working.size()), pal.text,
         {a.has_account ? "cash " + Money(a.cash) : "no account"}, pal.border);
    Card(dc, 8 + 3 * (cw + 10), y, cw, 96, "This week", Money(r_->week, true), r_->week >= 0 ? pal.up : pal.down, {"Monday to now"}, pal.border);
    char b[96];
    snprintf(b, sizeof(b), "%d closed, %d won (%.0f%%)", r_->closed, r_->wins, r_->closed ? 100.0 * r_->wins / r_->closed : 0.0);
    Card(dc, 8 + 4 * (cw + 10), y, cw, 96, "All days", Money(std::isnan(a.to_date_net) ? 0 : a.to_date_net, true),
         a.to_date_net >= 0 ? pal.up : pal.down, {b, "fees " + Money(r_->fees)}, pal.border);
    // net by day + the running total
    int top = 120, bot = GetClientSize().GetHeight() - 24, left = 70, right = W - 20;
    Text(dc, "Net by day (bars) and the running total (line)", 12, 104, pal.text, mid);
    const auto &days = r_->days;
    if(days.empty()) { Text(dc, "No trading days yet.", left, top + 20, pal.muted, mid); return; }
    std::vector<double> net, cum;
    for(auto &d : days) { net.push_back(ck::fnum(F(d, "Net"))); cum.push_back(ck::fnum(F(d, "Cumulative"))); }
    double lo = 0, hi = 0;
    for(size_t i = 0; i < net.size(); i++) { lo = std::min({lo, net[i], cum[i]}); hi = std::max({hi, net[i], cum[i]}); }
    if(hi - lo < 1) hi = lo + 1;
    auto Y = [&](double v) { return bot - (int)((v - lo) / (hi - lo) * (bot - top - 10)); };
    dc.SetPen(wxPen(pal.border, 1));
    dc.DrawLine(left, Y(0), right, Y(0));
    Text(dc, Money(hi), 4, Y(hi) - 6, pal.muted, small);
    Text(dc, Money(lo), 4, Y(lo) - 6, pal.muted, small);
    int n = (int)days.size(), bw = std::max(4, std::min(40, (right - left) / std::max(1, n) - 6));
    auto X = [&](int i) { return left + (int)((i + 0.5) * (right - left) / std::max(1, n)); };
    for(int i = 0; i < n; i++) {
      wxColour c = net[i] >= 0 ? pal.up : pal.down;
      dc.SetPen(wxPen(c));
      dc.SetBrush(wxBrush(c));
      int y0 = Y(0), y1 = Y(net[i]);
      dc.DrawRectangle(X(i) - bw / 2, std::min(y0, y1), bw, std::max(1, std::abs(y1 - y0)));
      if(n <= 31) Text(dc, F(days[i], "Day").substr(5), X(i) - 14, bot + 4, pal.muted, small);
    }
    dc.SetPen(wxPen(pal.accent, 2));
    for(int i = 1; i < n; i++) dc.DrawLine(X(i - 1), Y(cum[i - 1]), X(i), Y(cum[i]));
    dc.SetBrush(wxBrush(pal.accent));
    for(int i = 0; i < n; i++) dc.DrawCircle(X(i), Y(cum[i]), 3);
  }
};

static wxListCtrl *MakeList(wxWindow *p, const std::vector<std::pair<std::string, int>> &cols) {
  wxListCtrl *l = new wxListCtrl(p, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxLC_REPORT | wxLC_SINGLE_SEL);
  for(size_t i = 0; i < cols.size(); i++) l->InsertColumn((long)i, wxString::FromUTF8(cols[i].first), wxLIST_FORMAT_LEFT, cols[i].second);
  return l;
}
static void Fill(wxListCtrl *l, const std::vector<std::vector<std::string>> &rows, const std::vector<wxColour> &c = {}) {
  l->Freeze();
  l->DeleteAllItems();
  for(size_t r = 0; r < rows.size(); r++) {
    long i = l->InsertItem((long)r, wxString::FromUTF8(rows[r][0]));
    for(size_t k = 1; k < rows[r].size(); k++) l->SetItem(i, (long)k, wxString::FromUTF8(rows[r][k]));
    if(r < c.size() && c[r].IsOk()) l->SetItemTextColour(i, c[r]);
  }
  l->Thaw();
}

static std::vector<std::vector<std::string>> TradeRows(const Results &r, std::vector<wxColour> *c) {
  std::vector<std::vector<std::string>> rows;
  for(auto it = r.trades.rbegin(); it != r.trades.rend(); ++it) {
    const Row &t = *it;
    double net = ck::fnum(F(t, "Net"));
    rows.push_back({F(t, "Day"), F(t, "Product"), F(t, "Entry"), F(t, "Exit_Mode"), F(t, "Result"), Money(net, true),
                    Fmt("%.2f%%", 100 * ck::fnum(F(t, "Net_Pct"))), Money(ck::fnum(F(t, "Fees"))), Money(ck::fnum(F(t, "Cost"))),
                    F(t, "Avg_Buy").empty() ? "" : Price(ck::fnum(F(t, "Avg_Buy"))), F(t, "Avg_Sell").empty() ? "" : Price(ck::fnum(F(t, "Avg_Sell"))), F(t, "Exits")});
    if(c) c->push_back(net >= 0 ? pal.up : pal.down);
  }
  return rows;
}

static std::vector<std::vector<std::string>> WorkRows(const Results &r) {
  std::vector<std::vector<std::string>> rows;
  for(auto &kv : r.by)
    for(auto &g : kv.second)
      rows.push_back({kv.first, g.first, std::to_string(g.second.n), std::to_string(g.second.wins),
                      Fmt("%.0f%%", g.second.n ? 100.0 * g.second.wins / g.second.n : 0.0), Money(g.second.net, true),
                      Money(g.second.n ? g.second.net / g.second.n : 0, true), Money(g.second.fees)});
  return rows;
}

class TradesFrame : public wxFrame {
 public:
  TradesFrame(const std::string &main_root, const std::string &core, const std::string &mode)
      : wxFrame(nullptr, wxID_ANY, "OCA trades"), main_root_(main_root), timer_(this) {
    SetOcaIcons(this);
    AddOcaHelpMenu(this);
    wxPanel *p = new wxPanel(this);
    p->SetBackgroundColour(pal.bg);
    wxBoxSizer *top = new wxBoxSizer(wxVERTICAL);
    wxBoxSizer *bar = new wxBoxSizer(wxHORIZONTAL);
    wxStaticText *title = new wxStaticText(p, wxID_ANY, "OCA trades");
    title->SetFont(UiFont(13, true));
    bar->Add(title, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 12);
    roots_ = DataRoots(main_root);
    root_ = RootChoice(p, roots_, core);
    KeepRootsFresh(this, root_, &roots_, main_root);
    mode_ = new wxChoice(p, wxID_ANY);
    bar->Add(root_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    bar->Add(new wxStaticText(p, wxID_ANY, "Mode"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
    bar->Add(mode_, 0, wxALIGN_CENTER_VERTICAL);
    top->Add(bar, 0, wxEXPAND | wxALL, 8);
    chart_ = new ChartPanel(p);
    top->Add(chart_, 0, wxEXPAND);
    wxNotebook *nb = new wxNotebook(p, wxID_ANY);
    open_ = MakeList(nb, {{"Coin", 120}, {"Qty", 140}, {"Price now", 110}, {"Value", 110}, {"Avg buy (est.)", 120}, {"P&L (est.)", 110}});
    work_ = MakeList(nb, {{"Coin", 110}, {"Side", 60}, {"Type", 80}, {"Leg", 50}, {"Purpose", 80}, {"Size", 120}, {"Limit", 100}, {"Stop", 100}, {"Placed", 160}});
    trades_ = MakeList(nb, {{"Day", 95}, {"Coin", 110}, {"Entry", 90}, {"Exit mode", 90}, {"Result", 60}, {"Net", 90}, {"Net %", 70}, {"Fees", 80}, {"Cost", 100}, {"Avg buy", 100}, {"Avg sell", 100}, {"Exits", 200}});
    days_ = MakeList(nb, {{"Day", 100}, {"Trades", 60}, {"Wins", 50}, {"Win rate", 70}, {"Net", 100}, {"Fees", 90}, {"Cumulative", 110}, {"Note", 400}});
    works_ = MakeList(nb, {{"By", 120}, {"Which", 200}, {"Trades", 70}, {"Wins", 60}, {"Win rate", 80}, {"Net", 110}, {"Per trade", 110}, {"Fees", 100}});
    nb->AddPage(open_, "Open positions");
    nb->AddPage(work_, "Working orders");
    nb->AddPage(trades_, "Round trips");
    nb->AddPage(days_, "Days");
    nb->AddPage(works_, "What works");
    top->Add(nb, 1, wxEXPAND | wxALL, 6);
    wxBoxSizer *hb = new wxBoxSizer(wxHORIZONTAL);
    wxButton *ctl = new wxButton(p, wxID_ANY, "Trader controls...");
    ctl->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { DayMenu(this, Target(), [this]() { Reload(); }); });
    hb->Add(ctl, 0, wxRIGHT, 10);
    controls_ = new wxStaticText(p, wxID_ANY, "Right click an open position or a working order for its trading actions.");
    controls_->SetForegroundColour(pal.muted);
    hb->Add(controls_, 1, wxALIGN_CENTER_VERTICAL);
    top->Add(hb, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);
    p->SetSizer(top);
    open_->Bind(wxEVT_LIST_ITEM_RIGHT_CLICK, [this](wxListEvent &e) {
      long i = e.GetIndex();
      if(i >= 0 && i < (long)res_.acct.positions.size()) { std::string c = res_.acct.positions[i].product; CoinMenu(this, Target(), c, true, "", [this]() { Reload(); }); }
    });
    work_->Bind(wxEVT_LIST_ITEM_RIGHT_CLICK, [this](wxListEvent &e) {
      long i = e.GetIndex();
      if(i < 0 || i >= (long)res_.acct.working.size()) return;
      ck::Order o = res_.acct.working[i];
      bool held = false;
      for(auto &q : res_.acct.positions) if(q.product == o.product) held = true;
      CoinMenu(this, Target(), o.product, held, o.purpose == "entry" ? o.client_id : "", [this]() { Reload(); });
    });
    FillModes(mode);
    root_->Bind(wxEVT_CHOICE, [this](wxCommandEvent &) { FillModes(ModeSel()); Reload(); });
    mode_->Bind(wxEVT_CHOICE, [this](wxCommandEvent &) { Reload(); });
    Bind(wxEVT_TIMER, [this](wxTimerEvent &) { Reload(); });
    timer_.Start(10000);
    OpenSize(this, wxSize(1400, 940));
    Reload();
  }

 private:
  std::string main_root_;
  std::vector<DataRoot> roots_;
  wxChoice *root_, *mode_;
  ChartPanel *chart_;
  wxListCtrl *open_, *work_, *trades_, *days_, *works_;
  wxStaticText *controls_;
  wxTimer timer_;
  Results res_;

  const DataRoot &Root() { return roots_[std::max(0, root_->GetSelection())]; }
  TraderTarget Target() { return TraderTarget{Root().root, ModeSel(), Root().production ? "production" : "dev core " + Root().name}; }
  std::string ModeSel() { return mode_->GetSelection() >= 0 ? mode_->GetStringSelection().utf8_string() : "virtual"; }
  void FillModes(const std::string &want) {
    mode_->Clear();
    std::error_code ec;
    std::vector<std::string> ms;
    for(auto &e : std::filesystem::directory_iterator(Root().root + "/trading/coinbase", ec)) if(e.is_directory()) ms.push_back(e.path().filename().string());
    std::sort(ms.begin(), ms.end());
    for(auto &m : ms) mode_->Append(wxString::FromUTF8(m));
    int i = mode_->FindString(wxString::FromUTF8(want.empty() ? "virtual" : want));
    mode_->SetSelection(i >= 0 ? i : 0);
  }
  void Reload() {
    res_ = Load(main_root_, Root().root, Root().name, Root().production, ModeSel());
    chart_->Set(&res_);
    std::vector<std::vector<std::string>> rows;
    std::vector<wxColour> c;
    for(auto &q : res_.acct.positions) {
      rows.push_back({q.product, Qty(q.qty), Price(q.price), Money(q.value()), Price(q.avg_buy), Money(q.pnl(), true)});
      c.push_back(std::isnan(q.pnl()) ? wxNullColour : q.pnl() >= 0 ? pal.up : pal.down);
    }
    Fill(open_, rows, c);
    rows.clear();
    for(auto &o : res_.acct.working) rows.push_back({o.product, o.side, o.type, o.leg, o.purpose, Qty(o.size), Price(o.limit), Price(o.stop), o.placed_at});
    Fill(work_, rows);
    c.clear();
    Fill(trades_, TradeRows(res_, &c), c);
    rows.clear();
    for(auto it = res_.days.rbegin(); it != res_.days.rend(); ++it)
      rows.push_back({F(*it, "Day"), F(*it, "Trades"), F(*it, "Wins"), Fmt("%.0f%%", 100 * ck::fnum(F(*it, "Win_Rate"))), Money(ck::fnum(F(*it, "Net")), true),
                      Money(ck::fnum(F(*it, "Fees"))), Money(ck::fnum(F(*it, "Cumulative")), true), F(*it, "Note")});
    Fill(days_, rows);
    Fill(works_, WorkRows(res_));
    SetTitle(wxString::FromUTF8("OCA trades: " + Root().label + " " + ModeSel()));
    std::string hc = ControlsLine(Target());
    controls_->SetLabel(wxString::FromUTF8(hc.empty() ? "Right click an open position or a working order for its trading actions." : hc));
    controls_->SetForegroundColour(hc.empty() ? pal.muted : pal.warn);
  }
};

class App : public wxApp {
 public:
  bool OnInit() override {
    std::string data, core, mode = "virtual";
    bool dump = false;
    for(int i = 1; i < argc; i++) {
      std::string a = argv[i].utf8_string();
      auto val = [&](const char *name, std::string &out) {
        std::string n = std::string("--") + name;
        if(a == n && i + 1 < argc) { out = argv[++i].utf8_string(); return true; }
        if(a.rfind(n + "=", 0) == 0) { out = a.substr(n.size() + 1); return true; }
        return false;
      };
      if(val("data", data) || val("core", core) || val("mode", mode)) continue;
      if(a == "--dump") dump = true;
      else if(a == "--help" || a == "-h") { printf("usage: oca_trades [--data DIR] [--core NAME] [--mode MODE] [--dump]\n"); return false; }
    }
    if(data.empty()) data = MainRoot();
    pal.Load();
    if(dump) {
      std::string root = data, name = "public";
      bool prod = true;
      for(auto &d : DataRoots(data)) if(d.name == core || (core.empty() && d.production)) { root = d.root; name = d.name; prod = d.production; }
      Results r = Load(data, root, name, prod, mode);
      std::cout << "OCA trades " << root << " " << mode << ": today " << r.acct.today_net << ", week " << r.week << ", to date " << r.acct.to_date_net
                << ", " << r.closed << " closed, " << r.wins << " won, fees " << r.fees << "\n";
      for(auto &row : WorkRows(r)) { for(auto &f : row) std::cout << f << " | "; std::cout << "\n"; }
      for(auto &row : TradeRows(r, nullptr)) { for(auto &f : row) std::cout << f << " | "; std::cout << "\n"; }
      return false;
    }
    (new TradesFrame(data, core, mode))->Show();
    return true;
  }
};

wxIMPLEMENT_APP(App);
