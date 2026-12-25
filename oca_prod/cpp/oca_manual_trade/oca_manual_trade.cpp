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
// oca_manual_trade: the manual trade window (native wxWidgets, static wx 3.3.4; OSA's osa_manual_trade carried
// over): a person enters buys and sells and changes or cancels them; the trader places and works them (manual.h,
// oca_public manual.py) on its next cycle (within a minute).
//
//   oca_manual_trade [--data DIR] [--core NAME] [--mode MODE] [--coin PRODUCT] [--side buy|sell]
//
// Left, the ticket: the coin and its last price, Buy / Sell, Limit or Market, up to 9 tranches (price and size in
// coins, or dollars converted at the price), a stop, up to 9 sell targets (buys), today only or until cancelled, a
// note. The summary under it is the ticket checked as the trader will check it (the same code): every order, the
// cost and average, the gain at each target, the loss at the stop, the problems and the warnings (live money, live
// preview, the kill switch, cash, live_max_order_dollars, prices far from the last). Place... asks to confirm (in
// red for live) and writes the ticket file; nothing else is sent from here.
// Right: the tickets (manual/status.json) with their orders, Change (the form takes the ticket; Place writes a
// change) and Cancel (writes the cancel request); the manual holdings; the coin's 5 minute prices today with the
// ticket's levels.
// ----------------------------------------------------------- //
#include <wx/wx.h>
#include <wx/dcbuffer.h>
#include <wx/grid.h>
#include <wx/listctrl.h>
#include <wx/notebook.h>
#include <wx/splitter.h>

#include <cmath>
#include <filesystem>
#include <random>

#include <pwd.h>
#include <unistd.h>

#include "cockpit_model.h"
#include "manual.h"
#include "view_common.h"

using namespace ocamon;
namespace ck = ocamon::cockpit;
namespace tr = oca::trader;
namespace fs = std::filesystem;
using oca::py::Obj;

static const int ROWS = 9;

static std::string ModeDir(const std::string &root, const std::string &mode) { return root + "/trading/coinbase/" + mode; }

// the coins to pick: today's CIP lists, the manual holdings and the products snapshot (USD and USDC)
static std::vector<std::string> Coins(const std::string &main_root, const std::map<std::string, double> &prices) {
  std::set<std::string> s;
  for(const char *f : {"/screeners/cip/reports/cip_daytrade_top10.csv", "/screeners/cip/reports/cip_candidates.csv"})
    for(auto &r : ck::read_csv(main_root + f)) if(!r["Product"].empty()) s.insert(r["Product"]);
  for(auto &kv : prices) s.insert(kv.first);
  return std::vector<std::string>(s.begin(), s.end());
}

class PriceChart : public wxPanel {
 public:
  explicit PriceChart(wxWindow *p) : wxPanel(p) {
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetMinSize(wxSize(-1, 230));
    Bind(wxEVT_PAINT, &PriceChart::OnPaint, this);
    Bind(wxEVT_SIZE, [this](wxSizeEvent &e) { Refresh(); e.Skip(); });
  }
  struct Lvl { std::string name; double v; wxColour c; };
  void Set(const std::string &coin, const std::vector<std::pair<int, double>> &px, const std::vector<Lvl> &lv) { coin_ = coin; px_ = px; lv_ = lv; Refresh(); }

 private:
  std::string coin_;
  std::vector<std::pair<int, double>> px_;
  std::vector<Lvl> lv_;
  void OnPaint(wxPaintEvent &) {
    wxAutoBufferedPaintDC dc(this);
    dc.SetBackground(wxBrush(pal.surface));
    dc.Clear();
    wxFont small = UiFont(8), mid = UiFont(10, true);
    int W = GetClientSize().GetWidth(), H = GetClientSize().GetHeight();
    Text(dc, coin_.empty() ? "Pick a coin" : coin_ + ": 5 minute prices today (ET) and the ticket's levels", 10, 6, pal.text, mid);
    if(px_.size() < 2) { Text(dc, "No prices for this coin in the market cache today.", 10, 30, pal.muted, small); return; }
    double lo = 1e300, hi = -1e300;
    for(auto &p : px_) { lo = std::min(lo, p.second); hi = std::max(hi, p.second); }
    for(auto &l : lv_) if(l.v > lo * 0.5 && l.v < hi * 2) { lo = std::min(lo, l.v); hi = std::max(hi, l.v); }
    if(hi <= lo) hi = lo * 1.01 + 1e-12;
    int left = 10, right = W - 110, top = 30, bot = H - 22;
    auto X = [&](int sec) { return left + (int)((double)sec / 86400 * (right - left)); };
    auto Y = [&](double v) { return bot - (int)((v - lo) / (hi - lo) * (bot - top)); };
    for(int h = 0; h <= 24; h += 4) {
      dc.SetPen(wxPen(pal.border));
      dc.DrawLine(X(h * 3600), top, X(h * 3600), bot);
      Text(dc, Fmt("%02.0f:00", h % 24), X(h * 3600) - 12, bot + 4, pal.muted, small);
    }
    for(auto &l : lv_) {
      if(l.v < lo || l.v > hi) continue;
      dc.SetPen(wxPen(l.c, 1, wxPENSTYLE_SHORT_DASH));
      dc.DrawLine(left, Y(l.v), right, Y(l.v));
      Text(dc, l.name + " " + Price(l.v), right + 4, Y(l.v) - 6, l.c, small);
    }
    dc.SetPen(wxPen(pal.text, 1));
    for(size_t i = 1; i < px_.size(); i++) dc.DrawLine(X(px_[i - 1].first), Y(px_[i - 1].second), X(px_[i].first), Y(px_[i].second));
    Text(dc, Price(px_.back().second), right + 4, Y(px_.back().second) - 6, pal.text, small);
  }
};

static std::vector<std::pair<int, double>> TodayPrices(const std::string &main_root, const std::string &coin) {
  std::vector<std::pair<int, double>> out;
  std::string day = oca::clock::to_et((int64_t)time(nullptr)).date();
  std::ifstream in(main_root + "/var/oca_market/candles/FIVE_MINUTE/" + day + "/" + coin + ".jsonl");
  std::string l;
  while(std::getline(in, l)) {
    json c;
    try { c = ck::parse_line(l); } catch(...) { continue; }
    std::string st = ck::str(c, "start");
    if(st.size() < 19 || !c.contains("close") || !c["close"].is_number()) continue;
    int64_t d = oca::clock::days_from_civil(std::stoi(st.substr(0, 4)), (unsigned)std::stoi(st.substr(5, 2)), (unsigned)std::stoi(st.substr(8, 2)));
    int64_t t = d * 86400 + std::stoi(st.substr(11, 2)) * 3600 + std::stoi(st.substr(14, 2)) * 60 + 300;
    oca::clock::Local et = oca::clock::to_et(t);
    if(et.date() != day) continue;
    out.push_back({et.hour * 3600 + et.minute * 60, c["close"].get<double>()});
  }
  return out;
}

class ManualFrame : public wxFrame {
 public:
  ManualFrame(const std::string &main_root, const std::string &core, const std::string &mode, const std::string &coin, const std::string &side)
      : wxFrame(nullptr, wxID_ANY, "OCA manual trade"), main_root_(main_root), timer_(this) {
    SetOcaIcons(this);
    AddOcaHelpMenu(this);
    wxPanel *p = new wxPanel(this);
    p->SetBackgroundColour(pal.bg);
    wxBoxSizer *top = new wxBoxSizer(wxVERTICAL);
    wxBoxSizer *bar = new wxBoxSizer(wxHORIZONTAL);
    wxStaticText *title = new wxStaticText(p, wxID_ANY, "OCA manual trade");
    title->SetFont(UiFont(13, true));
    bar->Add(title, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 12);
    roots_ = DataRoots(main_root);
    root_ = RootChoice(p, roots_, core);
    KeepRootsFresh(this, root_, &roots_, main_root);
    mode_ = new wxChoice(p, wxID_ANY);
    bar->Add(root_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    bar->Add(new wxStaticText(p, wxID_ANY, "Account"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
    bar->Add(mode_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 10);
    acct_ = new wxStaticText(p, wxID_ANY, "");
    acct_->SetFont(UiFont(10, true));
    bar->Add(acct_, 1, wxALIGN_CENTER_VERTICAL);
    top->Add(bar, 0, wxEXPAND | wxALL, 8);

    wxSplitterWindow *split = new wxSplitterWindow(p, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxSP_LIVE_UPDATE | wxSP_3DSASH);
    // ---- the ticket ----
    wxScrolledWindow *left = new wxScrolledWindow(split, wxID_ANY);
    left->SetScrollRate(0, 16);
    wxBoxSizer *ls = new wxBoxSizer(wxVERTICAL);
    mode_note_ = new wxStaticText(left, wxID_ANY, "");
    mode_note_->SetFont(UiFont(10, true));
    ls->Add(mode_note_, 0, wxALL, 6);
    wxFlexGridSizer *f = new wxFlexGridSizer(2, 6, 10);
    f->AddGrowableCol(1, 1);
    coin_ = new wxComboBox(left, wxID_ANY, wxString::FromUTF8(coin), wxDefaultPosition, wxSize(220, -1));
    last_ = new wxStaticText(left, wxID_ANY, "");
    wxBoxSizer *cs = new wxBoxSizer(wxHORIZONTAL);
    cs->Add(coin_, 0, wxRIGHT, 8);
    cs->Add(last_, 0, wxALIGN_CENTER_VERTICAL);
    f->Add(new wxStaticText(left, wxID_ANY, "Coin"), 0, wxALIGN_CENTER_VERTICAL);
    f->Add(cs, 1, wxEXPAND);
    wxArrayString sides;
    sides.Add("Buy");
    sides.Add("Sell");
    side_ = new wxRadioBox(left, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, sides, 2);
    side_->SetSelection(side == "sell" ? 1 : 0);
    f->Add(new wxStaticText(left, wxID_ANY, "Side"), 0, wxALIGN_CENTER_VERTICAL);
    f->Add(side_);
    type_ = new wxChoice(left, wxID_ANY);
    type_->Append("Limit");
    type_->Append("Market");
    type_->SetSelection(0);
    units_ = new wxChoice(left, wxID_ANY);
    units_->Append("size in coins");
    units_->Append("size in dollars");
    units_->SetSelection(1);
    wxBoxSizer *ts = new wxBoxSizer(wxHORIZONTAL);
    ts->Add(type_, 0, wxRIGHT, 8);
    ts->Add(units_);
    f->Add(new wxStaticText(left, wxID_ANY, "Order"), 0, wxALIGN_CENTER_VERTICAL);
    f->Add(ts);
    ls->Add(f, 0, wxEXPAND | wxALL, 6);
    wxStaticText *h1 = new wxStaticText(left, wxID_ANY, "Tranches (a ladder: each a limit order)");
    h1->SetFont(UiFont(10, true));
    ls->Add(h1, 0, wxLEFT | wxTOP, 6);
    tr_ = Grid(left, "Price", "Size");
    ls->Add(tr_, 0, wxALL, 6);
    wxFlexGridSizer *f2 = new wxFlexGridSizer(2, 6, 10);
    stop_ = new wxTextCtrl(left, wxID_ANY, "", wxDefaultPosition, wxSize(140, -1));
    f2->Add(new wxStaticText(left, wxID_ANY, "Stop"), 0, wxALIGN_CENTER_VERTICAL);
    f2->Add(stop_);
    ls->Add(f2, 0, wxLEFT, 6);
    tg_label_ = new wxStaticText(left, wxID_ANY, "Sell targets for what fills (with the stop: brackets)");
    tg_label_->SetFont(UiFont(10, true));
    ls->Add(tg_label_, 0, wxLEFT | wxTOP, 6);
    tg_ = Grid(left, "Price", "Size");
    ls->Add(tg_, 0, wxALL, 6);
    wxFlexGridSizer *f3 = new wxFlexGridSizer(2, 6, 10);
    f3->AddGrowableCol(1, 1);
    dur_ = new wxChoice(left, wxID_ANY);
    dur_->Append("until cancelled");
    dur_->Append("today only (ET)");
    dur_->SetSelection(0);
    note_ = new wxTextCtrl(left, wxID_ANY, "", wxDefaultPosition, wxSize(360, -1));
    f3->Add(new wxStaticText(left, wxID_ANY, "Lasts"), 0, wxALIGN_CENTER_VERTICAL);
    f3->Add(dur_);
    f3->Add(new wxStaticText(left, wxID_ANY, "Note"), 0, wxALIGN_CENTER_VERTICAL);
    f3->Add(note_, 1, wxEXPAND);
    ls->Add(f3, 0, wxEXPAND | wxALL, 6);
    wxBoxSizer *bs = new wxBoxSizer(wxHORIZONTAL);
    place_ = new wxButton(left, wxID_ANY, "Place...");
    place_->SetFont(UiFont(11, true));
    clear_ = new wxButton(left, wxID_ANY, "Clear");
    bs->Add(place_, 0, wxRIGHT, 8);
    bs->Add(clear_);
    ls->Add(bs, 0, wxALL, 6);
    summary_ = new wxTextCtrl(left, wxID_ANY, "", wxDefaultPosition, wxSize(-1, 240), wxTE_MULTILINE | wxTE_READONLY | wxTE_WORDWRAP);
    ls->Add(summary_, 0, wxEXPAND | wxALL, 6);
    left->SetSizer(ls);
    // ---- tickets, holdings, chart ----
    wxPanel *right = new wxPanel(split);
    wxBoxSizer *rs = new wxBoxSizer(wxVERTICAL);
    chart_ = new PriceChart(right);
    rs->Add(chart_, 0, wxEXPAND | wxALL, 4);
    wxNotebook *nb = new wxNotebook(right, wxID_ANY);
    wxPanel *tp = new wxPanel(nb);
    wxBoxSizer *tps = new wxBoxSizer(wxVERTICAL);
    tickets_ = new wxListCtrl(tp, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxLC_REPORT | wxLC_SINGLE_SEL);
    const char *cols[] = {"Ticket", "Coin", "Side", "Status", "Plan", "Bought", "Sold", "Working orders", "Note"};
    int widths[] = {150, 100, 50, 80, 280, 90, 90, 260, 200};
    for(int i = 0; i < 9; i++) tickets_->InsertColumn(i, cols[i], wxLIST_FORMAT_LEFT, widths[i]);
    tps->Add(tickets_, 1, wxEXPAND | wxALL, 4);
    wxBoxSizer *tb = new wxBoxSizer(wxHORIZONTAL);
    change_ = new wxButton(tp, wxID_ANY, "Change...");
    cancel_ = new wxButton(tp, wxID_ANY, "Cancel ticket...");
    tb->Add(change_, 0, wxRIGHT, 6);
    tb->Add(cancel_);
    tps->Add(tb, 0, wxALL, 4);
    detail_ = new wxTextCtrl(tp, wxID_ANY, "", wxDefaultPosition, wxSize(-1, 130), wxTE_MULTILINE | wxTE_READONLY);
    detail_->SetFont(wxFont(wxFontInfo(9).Family(wxFONTFAMILY_TELETYPE)));
    tps->Add(detail_, 0, wxEXPAND | wxALL, 4);
    tp->SetSizer(tps);
    holdings_ = new wxListCtrl(nb, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxLC_REPORT | wxLC_SINGLE_SEL);
    const char *hc[] = {"Coin", "Held", "Avg cost", "Last", "Value", "P&L"};
    for(int i = 0; i < 6; i++) holdings_->InsertColumn(i, hc[i], wxLIST_FORMAT_LEFT, 120);
    nb->AddPage(tp, "Manual tickets");
    nb->AddPage(holdings_, "Manual holdings");
    rs->Add(nb, 1, wxEXPAND | wxALL, 4);
    right->SetSizer(rs);
    split->SplitVertically(left, right, 560);
    split->SetMinimumPaneSize(380);
    top->Add(split, 1, wxEXPAND | wxALL, 4);
    p->SetSizer(top);

    FillModes(mode);
    auto edited = [this](wxCommandEvent &) { Recheck(); };
    for(wxWindow *w : std::vector<wxWindow *>{stop_, note_}) w->Bind(wxEVT_TEXT, edited);
    coin_->Bind(wxEVT_TEXT, edited);
    coin_->Bind(wxEVT_COMBOBOX, edited);
    side_->Bind(wxEVT_RADIOBOX, edited);
    type_->Bind(wxEVT_CHOICE, edited);
    units_->Bind(wxEVT_CHOICE, edited);
    dur_->Bind(wxEVT_CHOICE, edited);
    tr_->Bind(wxEVT_GRID_CELL_CHANGED, [this](wxGridEvent &) { Recheck(); });
    tg_->Bind(wxEVT_GRID_CELL_CHANGED, [this](wxGridEvent &) { Recheck(); });
    root_->Bind(wxEVT_CHOICE, [this](wxCommandEvent &) { FillModes(ModeSel()); Reload(); });
    mode_->Bind(wxEVT_CHOICE, [this](wxCommandEvent &) { Reload(); });
    place_->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { OnPlace(); });
    clear_->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { ClearForm(); });
    change_->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { OnChange(); });
    cancel_->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { OnCancel(); });
    tickets_->Bind(wxEVT_LIST_ITEM_SELECTED, [this](wxListEvent &e) { ShowTicket(e.GetIndex()); });
    holdings_->Bind(wxEVT_LIST_ITEM_ACTIVATED, [this](wxListEvent &e) {      // double click: sell it
      ClearForm();
      coin_->SetValue(holdings_->GetItemText(e.GetIndex(), 0));
      side_->SetSelection(1);
      units_->SetSelection(0);
      tr_->SetCellValue(0, 1, holdings_->GetItemText(e.GetIndex(), 1));
      Recheck();
    });
    Bind(wxEVT_TIMER, [this](wxTimerEvent &) { Reload(false); });
    timer_.Start(5000);
    OpenSize(this, wxSize(1500, 960));
    Reload();
  }

 private:
  std::string main_root_;
  std::vector<DataRoot> roots_;
  wxChoice *root_, *mode_, *type_, *units_, *dur_;
  wxStaticText *acct_, *mode_note_, *last_, *tg_label_;
  wxComboBox *coin_;
  wxRadioBox *side_;
  wxGrid *tr_, *tg_;
  wxTextCtrl *stop_, *note_, *summary_, *detail_;
  wxButton *place_, *clear_, *change_, *cancel_;
  wxListCtrl *tickets_, *holdings_;
  PriceChart *chart_;
  wxTimer timer_;
  json status_;
  std::map<std::string, double> prices_;
  std::string changing_;        // the ticket the form changes ("" = a new ticket)
  std::vector<std::string> problems_, warnings_;

  static wxGrid *Grid(wxWindow *parent, const char *a, const char *b) {
    wxGrid *g = new wxGrid(parent, wxID_ANY);
    g->CreateGrid(ROWS, 3);
    g->SetColLabelValue(0, a);
    g->SetColLabelValue(1, b);
    g->SetColLabelValue(2, "Value");
    g->SetColSize(0, 130);
    g->SetColSize(1, 130);
    g->SetColSize(2, 110);
    g->SetRowLabelSize(30);
    for(int r = 0; r < ROWS; r++) g->SetReadOnly(r, 2);
    g->SetMinSize(wxSize(430, 26 * 4 + 30));     // 4 rows shown, the rest scroll
    return g;
  }

  const DataRoot &Root() { return roots_[std::max(0, root_->GetSelection())]; }
  std::string ModeSel() { return mode_->GetSelection() >= 0 ? mode_->GetStringSelection().utf8_string() : "virtual"; }
  std::string Coin() { std::string c = coin_->GetValue().Upper().utf8_string(); while(!c.empty() && isspace((unsigned char)c.back())) c.pop_back(); return c; }
  bool Buy() { return side_->GetSelection() == 0; }
  bool Market() { return type_->GetSelection() == 1; }
  bool Dollars() { return units_->GetSelection() == 1; }
  double LastPrice() { auto it = prices_.find(Coin()); return it == prices_.end() ? NAN : it->second; }

  void FillModes(const std::string &want) {
    mode_->Clear();
    std::error_code ec;
    std::vector<std::string> ms;
    for(auto &e : fs::directory_iterator(Root().root + "/trading/coinbase", ec))
      if(e.is_directory() && e.path().filename() != "virtual_futures") ms.push_back(e.path().filename().string());
    if(Root().production && std::find(ms.begin(), ms.end(), "live") == ms.end()) ms.push_back("live");
    std::sort(ms.begin(), ms.end());
    for(auto &m : ms) mode_->Append(wxString::FromUTF8(m));
    int i = mode_->FindString(wxString::FromUTF8(want.empty() ? "virtual" : want));
    mode_->SetSelection(i >= 0 ? i : 0);
  }

  void Reload(bool full = true) {
    ck::Snapshot snap;
    snap.now = time(nullptr);
    ck::load_prices(main_root_, snap.now, snap);
    prices_ = snap.prices;
    if(full) {
      wxString cur = coin_->GetValue();
      coin_->Clear();
      for(auto &c : Coins(main_root_, prices_)) coin_->Append(wxString::FromUTF8(c));
      coin_->SetValue(cur);
    }
    std::string mode = ModeSel(), dir = ModeDir(Root().root, mode);
    status_ = ck::read_json(dir + "/manual/status.json");
    json acct = ck::read_json(dir + "/account.json");
    std::string kill = ck::read_text(Root().root + "/trading/KILL");
    std::string a = mode == "live" ? "LIVE: real money (Coinbase)" : mode == "live_preview" ? "live preview: Coinbase checks each order, nothing is placed"
                                                                       : mode + " account";
    if(acct.is_object()) a += ": cash " + Money(ck::num(acct, "cash"));
    if(!kill.empty()) a += "   KILL SWITCH: no new buys";
    acct_->SetLabel(wxString::FromUTF8(a));
    acct_->SetForegroundColour(mode == "live" || !kill.empty() ? pal.live : mode == "live_preview" ? pal.warn : pal.text);
    mode_note_->SetLabel(wxString::FromUTF8(mode == "live" ? "LIVE (real money): the live trader works these tickets once live trading is on (your go)"
                                            : mode == "live_preview" ? "Live preview: every order goes to Coinbase's preview, nothing is placed"
                                                                     : "Virtual: the simulated account (Coinbase prices and the fill model)"));
    mode_note_->SetForegroundColour(mode == "live" ? pal.live : mode == "live_preview" ? pal.warn : pal.text2);
    FillTickets();
    FillHoldings();
    Recheck();
  }

  void FillTickets() {
    long sel = tickets_->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED);
    std::string keep = sel >= 0 ? tickets_->GetItemText(sel, 0).utf8_string() : "";
    tickets_->Freeze();
    tickets_->DeleteAllItems();
    if(status_.is_object() && status_.contains("tickets")) {
      long r = 0;
      auto list = status_["tickets"];
      for(auto it = list.rbegin(); it != list.rend(); ++it) {
        const json &t = *it;
        const json &plan = t.value("plan", json::object());
        std::string ps;
        for(auto &x : plan.value("tranches", json::array()))
          ps += (ps.empty() ? "" : ", ") + Qty(ck::num(x, "size")) + (x.value("price", json()).is_number() ? " @ " + Price(ck::num(x, "price")) : " market");
        if(plan.value("stop", json()).is_number()) ps += "; stop " + Price(ck::num(plan, "stop"));
        for(auto &x : plan.value("targets", json::array())) ps += "; sell " + Qty(ck::num(x, "size")) + " @ " + Price(ck::num(x, "price"));
        std::string os;
        for(auto &o : t.value("orders", json::array()))
          if(ck::str(o, "status") == "OPEN" || ck::str(o, "status") == "PLACED" || ck::str(o, "status") == "PENDING")
            os += (os.empty() ? "" : ", ") + ck::str(o, "leg") + " " + ck::str(o, "side") + " " + Qty(ck::num(o, "base_size")) + " @ " +
                  Price(ck::num(o, "limit_price", ck::num(o, "stop_price", NAN)));
        long i = tickets_->InsertItem(r++, wxString::FromUTF8(ck::str(t, "id")));
        tickets_->SetItem(i, 1, wxString::FromUTF8(ck::str(t, "product")));
        tickets_->SetItem(i, 2, wxString::FromUTF8(ck::str(t, "side")));
        tickets_->SetItem(i, 3, wxString::FromUTF8(ck::str(t, "status") + (ck::num(t, "version") > 1 ? " v" + std::to_string((int)ck::num(t, "version")) : "")));
        tickets_->SetItem(i, 4, wxString::FromUTF8(ps));
        tickets_->SetItem(i, 5, wxString::FromUTF8(Qty(ck::num(t, "bought"))));
        tickets_->SetItem(i, 6, wxString::FromUTF8(Qty(ck::num(t, "sold"))));
        tickets_->SetItem(i, 7, wxString::FromUTF8(os));
        tickets_->SetItem(i, 8, wxString::FromUTF8(ck::str(t, "note") + (ck::str(t, "reason").empty() ? "" : "  [" + ck::str(t, "reason") + "]")));
        std::string s = ck::str(t, "status");
        tickets_->SetItemTextColour(i, s == "active" ? pal.accent : s == "refused" ? pal.down : s == "done" ? pal.up : pal.muted);
        if(ck::str(t, "id") == keep) tickets_->SetItemState(i, wxLIST_STATE_SELECTED, wxLIST_STATE_SELECTED);
      }
    }
    tickets_->Thaw();
  }

  void FillHoldings() {
    holdings_->Freeze();
    holdings_->DeleteAllItems();
    if(status_.is_object() && status_.contains("holdings"))
      for(auto &kv : status_["holdings"].items()) {
        double q = ck::num(kv.value(), "qty"), avg = ck::num(kv.value(), "avg_cost");
        auto it = prices_.find(kv.key());
        double last = it != prices_.end() ? it->second : ck::num(kv.value(), "last", NAN);
        long i = holdings_->InsertItem(holdings_->GetItemCount(), wxString::FromUTF8(kv.key()));
        holdings_->SetItem(i, 1, wxString::FromUTF8(Fmt("%.10g", q)));
        holdings_->SetItem(i, 2, wxString::FromUTF8(Price(avg)));
        holdings_->SetItem(i, 3, wxString::FromUTF8(Price(last)));
        holdings_->SetItem(i, 4, wxString::FromUTF8(std::isnan(last) ? "-" : Money(q * last)));
        holdings_->SetItem(i, 5, wxString::FromUTF8(std::isnan(last) ? "-" : Money(q * (last - avg), true)));
      }
    holdings_->Thaw();
  }

  static double Num(const wxString &s) {
    std::string t = s.utf8_string();
    while(!t.empty() && isspace((unsigned char)t.back())) t.pop_back();
    if(t.empty()) return NAN;
    char *end;
    double v = strtod(t.c_str(), &end);
    return *end ? NAN : v;
  }

  // the form as a ticket document (sizes in coins)
  Obj Doc(const std::string &tid) {
    Obj d = Obj::new_dict();
    d.set("id", Obj::str(tid));
    oca::clock::Local et = oca::clock::to_et((int64_t)time(nullptr));
    char c[32];
    snprintf(c, sizeof(c), "%04d-%02u-%02uT%02d:%02d:%02d", et.year, et.month, et.day, et.hour, et.minute, et.second);
    d.set("created", Obj::str(c));
    const char *u = getenv("USER");
    struct passwd *pw = getpwuid(getuid());
    d.set("actor", Obj::str(u && *u ? u : pw ? pw->pw_name : "unknown"));
    d.set("product", Obj::str(Coin()));
    d.set("side", Obj::str(Buy() ? "BUY" : "SELL"));
    d.set("order_type", Obj::str(Market() ? "MARKET" : "LIMIT"));
    double last = LastPrice();
    auto ladder = [&](wxGrid *g, bool tranche) {
      Obj list = Obj::new_list();
      for(int r = 0; r < ROWS; r++) {
        double price = Num(g->GetCellValue(r, 0)), size = Num(g->GetCellValue(r, 1));
        if(std::isnan(price) && std::isnan(size)) { g->SetCellValue(r, 2, ""); continue; }
        double ref = tranche && Market() ? last : price;
        double coins = Dollars() ? (ref > 0 ? size / ref : NAN) : size;
        Obj e = Obj::new_dict();
        e.set("price", tranche && Market() ? Obj::none() : (std::isnan(price) ? Obj::none() : Obj::number(price)));
        e.set("size", std::isnan(coins) ? Obj::none() : Obj::number(tr::round_down(coins, 1e-8)));
        list.push(e);
        g->SetCellValue(r, 2, std::isnan(coins) || !(ref > 0) ? "" : wxString::FromUTF8(Money(coins * ref)));
      }
      return list;
    };
    d.set("tranches", ladder(tr_, true));
    double stop = Num(stop_->GetValue());
    d.set("stop", std::isnan(stop) ? Obj::none() : Obj::number(stop));
    d.set("targets", Buy() ? ladder(tg_, false) : Obj::new_list());
    d.set("duration", Obj::str(dur_->GetSelection() == 1 ? "day" : "gtc"));
    d.set("note", Obj::str(note_->GetValue().utf8_string()));
    return d;
  }

  void Recheck() {
    tg_->Enable(Buy());
    tg_label_->Enable(Buy());
    tr_->EnableEditing(true);
    for(int r = 0; r < ROWS; r++) tr_->SetReadOnly(r, 0, Market());
    double last = LastPrice();
    last_->SetLabel(wxString::FromUTF8(std::isnan(last) ? "no price yet" : "last " + Price(last)));
    Obj d = Doc(changing_.empty() ? "m000000000000" "0000" : changing_);
    Obj plan = tr::m_plan_of(d);
    problems_ = tr::m_problems(d, plan);
    warnings_.clear();
    std::string mode = ModeSel();
    if(mode == "live") warnings_.push_back("LIVE: real money on Coinbase (worked once live trading is on)");
    if(mode == "live_preview") warnings_.push_back("live preview: Coinbase checks the orders, nothing is placed");
    if(!ck::read_text(Root().root + "/trading/KILL").empty() && Buy()) warnings_.push_back("the kill switch is tripped: buys wait until it is cleared");
    // the summary
    std::string s;
    double cost = 0, qty = 0;
    for(auto &t : plan.get("tranches")->list) {
      double sz = t.get("size")->is_none() ? 0 : t.get("size")->num();
      double px = t.get("price")->is_none() ? last : t.get("price")->num();
      s += std::string(Buy() ? "BUY " : "SELL ") + Qty(sz) + " " + Coin() + (t.get("price")->is_none() ? " at market (about " + Price(px) + ")" : " limit " + Price(px)) +
           " = " + (std::isnan(px) ? "-" : Money(sz * px)) + "\n";
      if(!std::isnan(px)) { cost += sz * px; qty += sz; }
      if(!std::isnan(last) && !std::isnan(px) && last > 0 && std::fabs(px / last - 1) > 0.25)
        warnings_.push_back("a price " + Fmt("%.0f%%", 100 * (px / last - 1)) + " from the last price");
      tr::TradeSettings ts = tr::TradeSettings::load(Root().root + "/trading/trade_settings.json");
      if((mode == "live" || mode == "live_preview") && Buy() && !std::isnan(px) && sz * px > ts.live_max_order_dollars)
        warnings_.push_back("an order over live_max_order_dollars " + Money(ts.live_max_order_dollars) + ": Coinbase never gets it");
    }
    if(qty > 0) s += std::string(Buy() ? "Cost " : "Proceeds ") + Money(cost) + ", average " + Price(cost / qty) + "\n";
    const Obj &stop = *plan.get("stop");
    if(Buy() && !stop.is_none() && qty > 0) s += "Stop " + Price(stop.num()) + ": a loss of about " + Money(qty * (cost / qty - stop.num())) + " if everything filled\n";
    double left = qty;
    for(auto &t : plan.get("targets")->list) {
      double sz = t.get("size")->is_none() ? 0 : t.get("size")->num(), px = t.get("price")->is_none() ? 0 : t.get("price")->num();
      double sold = std::min(sz, left);
      left -= sold;
      if(qty > 0) s += "Sell " + Qty(sold) + " at " + Price(px) + ": " + Money(sold * (px - cost / qty), true) + "\n";
    }
    json acct = ck::read_json(ModeDir(Root().root, mode) + "/account.json");
    if(Buy() && acct.is_object() && cost > ck::num(acct, "cash")) warnings_.push_back("the cost is over the account's cash " + Money(ck::num(acct, "cash")));
    if(!Buy()) {
      double held = 0;
      if(status_.is_object() && status_.contains("holdings") && status_["holdings"].contains(Coin())) held = ck::num(status_["holdings"][Coin()], "qty");
      if(qty > held + 1e-9) warnings_.push_back("manual tickets hold " + Qty(held) + " " + Coin() + ": the trader sells only coins manual tickets bought");
    }
    if(!problems_.empty()) { s += "\nCannot be placed:\n"; for(auto &p : problems_) s += "  - " + p + "\n"; }
    if(!warnings_.empty()) { s += "\nWarnings:\n"; for(auto &w : warnings_) s += "  - " + w + "\n"; }
    if(!changing_.empty()) s = "CHANGING ticket " + changing_ + " (what has not filled is placed again)\n\n" + s;
    summary_->ChangeValue(wxString::FromUTF8(s));
    place_->SetLabel(changing_.empty() ? "Place..." : "Change ticket...");
    place_->Enable(problems_.empty());
    // the chart
    std::vector<PriceChart::Lvl> lv;
    for(auto &t : plan.get("tranches")->list) if(!t.get("price")->is_none()) lv.push_back({Buy() ? "buy" : "sell", t.get("price")->num(), Buy() ? pal.accent : pal.up});
    if(!stop.is_none()) lv.push_back({"stop", stop.num(), pal.down});
    for(auto &t : plan.get("targets")->list) if(!t.get("price")->is_none()) lv.push_back({"target", t.get("price")->num(), pal.up});
    chart_->Set(Coin(), Coin().empty() ? std::vector<std::pair<int, double>>() : TodayPrices(main_root_, Coin()), lv);
  }

  void ClearForm() {
    changing_.clear();
    for(wxGrid *g : {tr_, tg_}) for(int r = 0; r < ROWS; r++) for(int c = 0; c < 3; c++) g->SetCellValue(r, c, "");
    stop_->ChangeValue("");
    note_->ChangeValue("");
    type_->SetSelection(0);
    dur_->SetSelection(0);
    Recheck();
  }

  static std::string NewId() {
    oca::clock::Local et = oca::clock::to_et((int64_t)time(nullptr));
    std::random_device rd;
    char b[32];
    snprintf(b, sizeof(b), "m%02d%02u%02u%02d%02d%02d%04x", et.year % 100, et.month, et.day, et.hour, et.minute, et.second, (unsigned)(rd() & 0xffff));
    return b;
  }

  static bool WriteAtomic(const std::string &path, const std::string &text) {
    std::error_code ec;
    fs::create_directories(fs::path(path).parent_path(), ec);
    std::string tmp = path + ".tmp";
    { std::ofstream f(tmp, std::ios::binary); if(!f) return false; f << text; }
    fs::rename(tmp, path, ec);
    return !ec;
  }

  void OnPlace() {
    Recheck();
    if(!problems_.empty()) return;
    std::string mode = ModeSel(), tid = changing_.empty() ? NewId() : changing_;
    Obj d = Doc(tid);
    std::string what = summary_->GetValue().utf8_string();
    wxColour c = mode == "live" ? pal.live : mode == "live_preview" ? pal.warn : wxNullColour;
    std::string head = mode == "live" ? "REAL MONEY (live Coinbase account). " : mode == "live_preview" ? "Live preview (nothing is placed). " : "";
    if(!Ask(this, changing_.empty() ? "Place the ticket" : "Change the ticket",
            wxString::FromUTF8(head + "The trader places these orders on its next cycle (within a minute):\n\n" + what),
            changing_.empty() ? "Place" : "Change", "Cancel", mode == "live" ? MsgKind::warning : MsgKind::info, c))
      return;
    std::string dir = ModeDir(Root().root, mode) + "/manual/tickets/";
    bool ok;
    if(changing_.empty()) ok = WriteAtomic(dir + tid + ".json", d.dumps(1) + "\n");
    else {
      int n = 1;
      while(fs::exists(dir + tid + ".change." + std::to_string(n) + ".json")) n++;
      Obj ch = Obj::new_dict();
      for(const char *k : {"order_type", "tranches", "stop", "targets"}) ch.set(k, *d.get(k));
      ok = WriteAtomic(dir + tid + ".change." + std::to_string(n) + ".json", ch.dumps(1) + "\n");
    }
    if(!ok) { Tell(this, "Not written", wxString::FromUTF8("Could not write in " + dir), MsgKind::error); return; }
    Tell(this, changing_.empty() ? "Ticket placed" : "Change sent",
         wxString::FromUTF8("Ticket " + tid + " is with the trader; its orders show here within a minute."));
    ClearForm();
    Reload();
  }

  json Selected() {
    long i = tickets_->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED);
    if(i < 0 || !status_.is_object()) return json();
    std::string id = tickets_->GetItemText(i, 0).utf8_string();
    for(auto &t : status_.value("tickets", json::array())) if(ck::str(t, "id") == id) return t;
    return json();
  }

  void ShowTicket(long) {
    json t = Selected();
    detail_->ChangeValue(t.is_null() ? "" : wxString::FromUTF8(t.dump(1)));
    if(!t.is_null() && changing_.empty()) { coin_->SetValue(wxString::FromUTF8(ck::str(t, "product"))); Recheck(); }
  }

  void OnChange() {
    json t = Selected();
    if(t.is_null()) { Tell(this, "Change", "Pick an active ticket first."); return; }
    if(ck::str(t, "status") != "active") { Tell(this, "Change", "Only an active ticket can change (this one is " + ck::str(t, "status") + ")."); return; }
    ClearForm();
    changing_ = ck::str(t, "id");
    coin_->SetValue(wxString::FromUTF8(ck::str(t, "product")));
    side_->SetSelection(ck::str(t, "side") == "SELL" ? 1 : 0);
    const json &plan = t.value("plan", json::object());
    type_->SetSelection(ck::str(plan, "order_type") == "MARKET" ? 1 : 0);
    units_->SetSelection(0);
    int r = 0;
    for(auto &x : plan.value("tranches", json::array())) {
      if(r >= ROWS) break;
      if(x.value("price", json()).is_number()) tr_->SetCellValue(r, 0, wxString::FromUTF8(Fmt("%.10g", ck::num(x, "price"))));
      tr_->SetCellValue(r++, 1, wxString::FromUTF8(Fmt("%.10g", ck::num(x, "size"))));
    }
    r = 0;
    for(auto &x : plan.value("targets", json::array())) {
      if(r >= ROWS) break;
      tg_->SetCellValue(r, 0, wxString::FromUTF8(Fmt("%.10g", ck::num(x, "price"))));
      tg_->SetCellValue(r++, 1, wxString::FromUTF8(Fmt("%.10g", ck::num(x, "size"))));
    }
    if(plan.value("stop", json()).is_number()) stop_->ChangeValue(wxString::FromUTF8(Fmt("%.10g", ck::num(plan, "stop"))));
    Recheck();
  }

  void OnCancel() {
    json t = Selected();
    if(t.is_null() || ck::str(t, "status") != "active") { Tell(this, "Cancel", "Pick an active ticket first."); return; }
    std::string id = ck::str(t, "id");
    if(!Ask(this, "Cancel the ticket", wxString::FromUTF8("Cancel ticket " + id + " (" + ck::str(t, "side") + " " + ck::str(t, "product") +
                                                         ")? Its working orders are cancelled on the trader's next cycle; coins it bought stay held (sell them with a sell ticket)."),
            "Cancel the ticket", "Keep it"))
      return;
    if(!WriteAtomic(ModeDir(Root().root, ModeSel()) + "/manual/tickets/" + id + ".cancel", ""))
      Tell(this, "Not written", "Could not write the cancel request.", MsgKind::error);
    Reload();
  }
};

class App : public wxApp {
 public:
  bool OnInit() override {
    std::string data, core, mode, coin, side;
    for(int i = 1; i < argc; i++) {
      std::string a = argv[i].utf8_string();
      auto val = [&](const char *name, std::string &out) {
        std::string n = std::string("--") + name;
        if(a == n && i + 1 < argc) { out = argv[++i].utf8_string(); return true; }
        if(a.rfind(n + "=", 0) == 0) { out = a.substr(n.size() + 1); return true; }
        return false;
      };
      if(val("data", data) || val("core", core) || val("mode", mode) || val("coin", coin) || val("side", side)) continue;
      if(a == "--help" || a == "-h") {
        printf("usage: oca_manual_trade [--data DIR] [--core NAME] [--mode MODE] [--coin PRODUCT] [--side buy|sell]\n");
        return false;
      }
    }
    pal.Load();
    (new ManualFrame(data.empty() ? MainRoot() : data, core, mode, coin, side))->Show();
    return true;
  }
};

wxIMPLEMENT_APP(App);
