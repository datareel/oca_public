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
// oca_trader_flow: one trader's day, live, one lane per coin (native wxWidgets, static wx 3.3.4; OSA's
// osa_trader_flow carried over). Read only: it never places, cancels or changes anything.
//
//   oca_trader_flow [--data DIR] [--core NAME] [--mode MODE] [--day YYYY-MM-DD] [--at HH:MM] [--dump]
//
// Header: the account and day, the last trader cycle, the goal (day target, left, entries left, risk per trade),
// the counts. A lane per coin: state (Held, Exiting, Working, Closed, Cancelled, Refused), entry and exit mode, held,
// average buy, the day's net, the last refusal; its 00:00-24:00 ET timeline with the 5 minute price line, the plan
// levels (buy start and add blue, stop red, targets green), buys and sells placed (hollow) and filled (solid),
// cancels (x), refusals (grey ticks), downtrend flags (amber) and the flatten. Click a lane to filter the event log
// to that coin. The slider replays the day up to any minute; Live follows the ledger (every 5 seconds).
// ----------------------------------------------------------- //
#include <wx/wx.h>
#include <wx/dcbuffer.h>
#include <wx/listctrl.h>
#include <wx/slider.h>
#include <wx/splitter.h>

#include <cmath>
#include <iostream>

#include "flow_model.h"
#include "trader_actions.h"
#include "view_common.h"

using namespace ocamon;
namespace fl = ocamon::flow;
namespace ck = ocamon::cockpit;

static const int LANE_H = 92, INFO_W = 300;

static std::string P(double v) {
  if(std::isnan(v)) return "-";
  char b[48];
  if(v >= 100) snprintf(b, sizeof(b), "%.2f", v);
  else if(v >= 1) snprintf(b, sizeof(b), "%.4f", v);
  else if(v <= 0) snprintf(b, sizeof(b), "%g", v);
  else snprintf(b, sizeof(b), "%.*f", std::min(12, 4 + (int)std::ceil(-std::log10(v))), v);
  return b;
}

static std::string Q(double q) {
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

static std::string Today() { return oca::clock::to_et((int64_t)time(nullptr)).date(); }

class LanesPanel : public wxScrolledWindow {
 public:
  explicit LanesPanel(wxWindow *parent) : wxScrolledWindow(parent, wxID_ANY) {
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetScrollRate(0, 20);
    Bind(wxEVT_PAINT, &LanesPanel::OnPaint, this);
    Bind(wxEVT_LEFT_DOWN, &LanesPanel::OnClick, this);
    Bind(wxEVT_MOTION, &LanesPanel::OnMotion, this);
    Bind(wxEVT_RIGHT_DOWN, [this](wxMouseEvent &e) {
      int i = LaneAt(e.GetPosition());
      if(i >= 0 && on_menu) { fl::Lane l = d_->lanes[i]; on_menu(l.product, l.held > 0); }
    });
    Bind(wxEVT_SIZE, [this](wxSizeEvent &e) { Refresh(); e.Skip(); });
  }
  std::function<void(const std::string &)> on_pick;
  std::function<void(const std::string &, bool)> on_menu;      // right click: the coin's trading actions
  void Set(const fl::Day *d, int upto) {
    d_ = d;
    upto_ = upto;
    SetVirtualSize(-1, (int)d->lanes.size() * LANE_H + 30);
    Refresh();
  }
  std::string picked;

 private:
  const fl::Day *d_ = nullptr;
  int upto_ = -1;
  int X(int sec, int w) const { return INFO_W + (int)((double)sec / 86400.0 * (w - INFO_W - 12)); }

  void OnPaint(wxPaintEvent &) {
    wxAutoBufferedPaintDC dc(this);
    DoPrepareDC(dc);
    dc.SetBackground(wxBrush(pal.bg));
    dc.Clear();
    if(!d_) return;
    int W = GetClientSize().GetWidth();
    wxFont small = UiFont(8), mid = UiFont(10, true), body = UiFont(8.5);
    // the hour grid
    for(int h = 0; h <= 24; h += 2) {
      int x = X(h * 3600, W);
      dc.SetPen(wxPen(pal.border, 1));
      dc.DrawLine(x, 18, x, 30 + (int)d_->lanes.size() * LANE_H);
      char b[8];
      snprintf(b, sizeof(b), "%02d:00", h % 24);
      Text(dc, b, x - 14, 2, pal.muted, small);
    }
    if(upto_ >= 0) {
      int x = X(upto_, W);
      dc.SetPen(wxPen(pal.accent, 2));
      dc.DrawLine(x, 18, x, 30 + (int)d_->lanes.size() * LANE_H);
    }
    int y = 22;
    for(auto &l : d_->lanes) {
      bool pick = l.product == picked;
      dc.SetPen(wxPen(pick ? pal.accent : pal.border, pick ? 2 : 1));
      dc.SetBrush(wxBrush(pal.surface));
      dc.DrawRoundedRectangle(4, y, W - 10, LANE_H - 6, 6);
      wxColour sc = l.state == "Held" ? pal.up : l.state == "Exiting" ? pal.warn : l.state == "Working" ? pal.accent : l.state == "Closed" ? pal.text2 : pal.muted;
      Text(dc, l.product, 12, y + 4, pal.text, mid);
      Pill(dc, l.state, 12 + TextWidth(dc, l.product, mid) + 8, y + 4, sc, small);
      std::string a = (l.entry_mode.empty() ? "" : "entry " + l.entry_mode) + (l.exit_mode.empty() ? "" : ", exit " + l.exit_mode);
      std::string b = std::to_string(l.placed) + " placed, " + std::to_string(l.fills) + " filled, " + std::to_string(l.cancels) + " cancelled, " +
                      std::to_string(l.refusals) + " refused";
      std::string c = (l.held > 0 ? "held " + Q(l.held) + ", " : std::string()) + "avg buy " + P(l.avg_buy()) +
                      (std::isnan(l.net) ? "" : ", net " + Money(l.net, true));
      Text(dc, ocamon::Fit(dc, a.empty() ? "no entry mode" : a, INFO_W - 20, body), 12, y + 24, pal.text2, body);
      Text(dc, ocamon::Fit(dc, b, INFO_W - 20, body), 12, y + 39, pal.text2, body);
      Text(dc, ocamon::Fit(dc, c, INFO_W - 20, body), 12, y + 54, std::isnan(l.net) ? pal.text2 : l.net >= 0 ? pal.up : pal.down, body);
      if(!l.last_refusal.empty()) Text(dc, ocamon::Fit(dc, "refused: " + l.last_refusal, INFO_W - 20, small), 12, y + 69, pal.muted, small);
      // the price range of the lane: prices, levels and order prices
      double lo = 1e300, hi = -1e300;
      for(auto &p : l.prices) { lo = std::min(lo, p.second); hi = std::max(hi, p.second); }
      for(auto &m : l.marks) if(!std::isnan(m.price) && m.price > 0) { lo = std::min(lo, m.price); hi = std::max(hi, m.price); }
      const char *lk[] = {"Buy_Start", "Add_Price", "Stop_Exit", "Sell_Target_1", "Sell_Target_2"};
      if(l.levels.is_object()) for(auto k : lk) { double v = ck::num(l.levels, k, NAN); if(!std::isnan(v) && v > 0) { lo = std::min(lo, v); hi = std::max(hi, v); } }
      int top = y + 8, bot = y + LANE_H - 16;
      auto Y = [&](double v) { return hi <= lo ? (top + bot) / 2 : bot - (int)((v - lo) / (hi - lo) * (bot - top)); };
      if(hi > lo) {
        Text(dc, P(hi), W - 80, top - 6, pal.muted, small);
        Text(dc, P(lo), W - 80, bot - 6, pal.muted, small);
      }
      if(l.levels.is_object())
        for(auto k : lk) {
          double v = ck::num(l.levels, k, NAN);
          if(std::isnan(v) || v <= 0) continue;
          std::string ks = k;
          wxColour lc = ks == "Stop_Exit" ? pal.down : ks.rfind("Sell", 0) == 0 ? pal.up : pal.accent;
          dc.SetPen(wxPen(lc, 1, wxPENSTYLE_SHORT_DASH));
          dc.DrawLine(INFO_W, Y(v), W - 12, Y(v));
        }
      if(l.prices.size() > 1) {
        dc.SetPen(wxPen(pal.text2, 1));
        for(size_t i = 1; i < l.prices.size(); i++)
          dc.DrawLine(X(l.prices[i - 1].first, W), Y(l.prices[i - 1].second), X(l.prices[i].first, W), Y(l.prices[i].second));
      }
      for(auto &m : l.marks) {
        int x = X(m.sec, W), my = std::isnan(m.price) ? bot : Y(m.price);
        if(m.kind == "buy_placed" || m.kind == "sell_placed") {
          dc.SetPen(wxPen(m.kind == "buy_placed" ? pal.accent : pal.warn, 2));
          dc.SetBrush(*wxTRANSPARENT_BRUSH);
          dc.DrawCircle(x, my, 4);
        } else if(m.kind == "buy_fill" || m.kind == "sell_fill") {
          wxColour c = m.kind == "buy_fill" ? pal.up : pal.down;
          dc.SetPen(wxPen(c, 1));
          dc.SetBrush(wxBrush(c));
          dc.DrawCircle(x, my, 5);
        } else if(m.kind == "cancel") {
          dc.SetPen(wxPen(pal.muted, 2));
          dc.DrawLine(x - 4, my - 4, x + 4, my + 4);
          dc.DrawLine(x - 4, my + 4, x + 4, my - 4);
        } else if(m.kind == "refused") {
          dc.SetPen(wxPen(pal.muted, 1));
          dc.DrawLine(x, bot + 2, x, bot + 8);
        } else if(m.kind == "gate") {
          dc.SetPen(wxPen(pal.warn, 1));
          dc.SetBrush(wxBrush(pal.warn));
          dc.DrawRectangle(x - 2, top, 4, 6);
        } else if(m.kind == "flatten") {
          dc.SetPen(wxPen(pal.down, 2, wxPENSTYLE_DOT));
          dc.DrawLine(x, top, x, bot);
        } else if(m.kind == "error") {
          Text(dc, "!", x - 2, top, pal.live, mid);
        }
      }
      y += LANE_H;
    }
    if(d_->lanes.empty()) Text(dc, d_->exists ? "No coin traded or refused yet on this day." : "No ledger for this day.", 20, 40, pal.muted, mid);
  }

  int LaneAt(const wxPoint &p) {
    int ux, uy;
    CalcUnscrolledPosition(p.x, p.y, &ux, &uy);
    int i = (uy - 22) / LANE_H;
    return (uy >= 22 && d_ && i >= 0 && i < (int)d_->lanes.size()) ? i : -1;
  }
  void OnClick(wxMouseEvent &e) {
    int i = LaneAt(e.GetPosition());
    picked = i < 0 || d_->lanes[i].product == picked ? "" : d_->lanes[i].product;
    if(on_pick) on_pick(picked);
    Refresh();
  }
  void OnMotion(wxMouseEvent &e) {
    int i = LaneAt(e.GetPosition());
    if(i < 0) { UnsetToolTip(); return; }
    const fl::Lane &l = d_->lanes[i];
    int W = GetClientSize().GetWidth(), ux, uy;
    CalcUnscrolledPosition(e.GetPosition().x, e.GetPosition().y, &ux, &uy);
    std::string tip;
    for(auto &m : l.marks)
      if(std::abs(X(m.sec, W) - ux) <= 6) {
        char b[16];
        snprintf(b, sizeof(b), "%02d:%02d ", m.sec / 3600, (m.sec / 60) % 60);
        tip += b + m.text + (std::isnan(m.price) ? "" : " @ " + P(m.price)) + "\n";
      }
    if(tip.empty() && l.levels.is_object()) tip = "levels: " + l.levels.dump();
    SetToolTip(wxString::FromUTF8(tip));
  }
};

class FlowFrame : public wxFrame {
 public:
  FlowFrame(const std::string &main_root, const std::string &core, const std::string &mode, const std::string &day, int at)
      : wxFrame(nullptr, wxID_ANY, "OCA trader flow"), main_root_(main_root), timer_(this) {
    SetOcaIcons(this);
    AddOcaHelpMenu(this);
    wxPanel *p = new wxPanel(this);
    p->SetBackgroundColour(pal.bg);
    wxBoxSizer *top = new wxBoxSizer(wxVERTICAL);
    wxBoxSizer *bar = new wxBoxSizer(wxHORIZONTAL);
    wxStaticText *title = new wxStaticText(p, wxID_ANY, "OCA trader flow");
    title->SetFont(UiFont(13, true));
    bar->Add(title, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 12);
    roots_ = DataRoots(main_root);
    root_ = RootChoice(p, roots_, core);
    KeepRootsFresh(this, root_, &roots_, main_root);
    mode_ = new wxChoice(p, wxID_ANY);
    day_ = new wxChoice(p, wxID_ANY);
    live_ = new wxCheckBox(p, wxID_ANY, "Live");
    bar->Add(root_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    bar->Add(new wxStaticText(p, wxID_ANY, "Mode"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
    bar->Add(mode_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    bar->Add(new wxStaticText(p, wxID_ANY, "Day"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
    bar->Add(day_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    bar->Add(live_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 12);
    wxButton *ctl = new wxButton(p, wxID_ANY, "Trader controls...");
    ctl->SetToolTip("Pause / resume entries, cancel every buy, trade by hand; right click a lane for the coin's actions");
    ctl->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { DayMenu(this, Target(), [this]() { Reload(); }); });
    bar->Add(ctl, 0, wxALIGN_CENTER_VERTICAL);
    top->Add(bar, 0, wxEXPAND | wxALL, 8);
    head_ = new wxStaticText(p, wxID_ANY, "");
    head_->SetFont(UiFont(10));
    top->Add(head_, 0, wxLEFT | wxRIGHT, 10);
    wxBoxSizer *sl = new wxBoxSizer(wxHORIZONTAL);
    slider_ = new wxSlider(p, wxID_ANY, 1439, 0, 1439);
    at_ = new wxStaticText(p, wxID_ANY, "24:00");
    sl->Add(new wxStaticText(p, wxID_ANY, "Replay to"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    sl->Add(slider_, 1, wxEXPAND);
    sl->Add(at_, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 6);
    top->Add(sl, 0, wxEXPAND | wxLEFT | wxRIGHT, 10);
    wxSplitterWindow *split = new wxSplitterWindow(p, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxSP_LIVE_UPDATE | wxSP_3DSASH);
    lanes_ = new LanesPanel(split);
    log_ = new wxListCtrl(split, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxLC_REPORT | wxLC_SINGLE_SEL);
    log_->InsertColumn(0, "Time", wxLIST_FORMAT_LEFT, 80);
    log_->InsertColumn(1, "Event", wxLIST_FORMAT_LEFT, 130);
    log_->InsertColumn(2, "Coin", wxLIST_FORMAT_LEFT, 110);
    log_->InsertColumn(3, "What", wxLIST_FORMAT_LEFT, 1100);
    split->SplitHorizontally(lanes_, log_, -240);
    split->SetSashGravity(0.75);
    split->SetMinimumPaneSize(120);
    top->Add(split, 1, wxEXPAND | wxALL, 6);
    p->SetSizer(top);

    FillModes(mode);
    FillDays(day);
    if(at >= 0) { slider_->SetValue(at / 60); live_->SetValue(false); }
    else live_->SetValue(DaySel() == Today());
    root_->Bind(wxEVT_CHOICE, [this](wxCommandEvent &) { FillModes(ModeSel()); FillDays(""); Reload(); });
    mode_->Bind(wxEVT_CHOICE, [this](wxCommandEvent &) { FillDays(""); Reload(); });
    day_->Bind(wxEVT_CHOICE, [this](wxCommandEvent &) { live_->SetValue(DaySel() == Today()); slider_->SetValue(1439); Reload(); });
    live_->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent &) { if(live_->GetValue()) slider_->SetValue(1439); Reload(); });
    slider_->Bind(wxEVT_SLIDER, [this](wxCommandEvent &) { live_->SetValue(false); Reload(); });
    lanes_->on_pick = [this](const std::string &) { FillLog(); };
    lanes_->on_menu = [this](const std::string &coin, bool held) { CoinMenu(this, Target(), coin, held, "", [this]() { Reload(); }); };
    Bind(wxEVT_TIMER, [this](wxTimerEvent &) { if(live_->GetValue()) Reload(); });
    timer_.Start(5000);
    OpenSize(this, wxSize(1500, 960));
    Reload();
  }

 private:
  std::string main_root_;
  std::vector<DataRoot> roots_;
  wxChoice *root_, *mode_, *day_;
  wxCheckBox *live_;
  wxSlider *slider_;
  wxStaticText *head_, *at_;
  LanesPanel *lanes_;
  wxListCtrl *log_;
  wxTimer timer_;
  fl::Day day_data_;

  std::string RootDir() { return roots_[std::max(0, root_->GetSelection())].root; }
  TraderTarget Target() {
    const DataRoot &r = roots_[std::max(0, root_->GetSelection())];
    return TraderTarget{r.root, ModeSel(), r.production ? "production" : "dev core " + r.name};
  }
  std::string ModeSel() { return mode_->GetSelection() >= 0 ? mode_->GetStringSelection().utf8_string() : ""; }
  std::string DaySel() { return day_->GetSelection() >= 0 ? day_->GetStringSelection().utf8_string() : Today(); }
  void FillModes(const std::string &want) {
    mode_->Clear();
    for(auto &m : fl::modes(RootDir())) mode_->Append(wxString::FromUTF8(m));
    int i = mode_->FindString(wxString::FromUTF8(want.empty() ? "virtual" : want));
    mode_->SetSelection(i >= 0 ? i : 0);
  }
  void FillDays(const std::string &want) {
    day_->Clear();
    auto ds = fl::days(RootDir(), ModeSel());
    if(std::find(ds.begin(), ds.end(), Today()) == ds.end()) ds.insert(ds.begin(), Today());
    for(auto &d : ds) day_->Append(wxString::FromUTF8(d));
    int i = day_->FindString(wxString::FromUTF8(want.empty() ? Today() : want));
    day_->SetSelection(i >= 0 ? i : 0);
  }
  void Reload() {
    int upto = live_->GetValue() || slider_->GetValue() >= 1439 ? -1 : slider_->GetValue() * 60 + 59;
    day_data_ = fl::load(main_root_, RootDir(), ModeSel(), DaySel(), Today(), upto);
    char b[16];
    snprintf(b, sizeof(b), "%02d:%02d", slider_->GetValue() / 60, slider_->GetValue() % 60);
    at_->SetLabel(upto < 0 ? "all day" : b);
    const json &g = day_data_.goal;
    std::string h = std::string(ModeSel() == "live" ? "LIVE (real money)  " : "") + roots_[std::max(0, root_->GetSelection())].label + ", " + ModeSel() +
                    ", " + DaySel() + ":  " + std::to_string(day_data_.cycles) + " cycles";
    if(day_data_.last_cycle_sec >= 0) {
      snprintf(b, sizeof(b), "%02d:%02d", day_data_.last_cycle_sec / 3600, (day_data_.last_cycle_sec / 60) % 60);
      h += ", last " + std::string(b);
    }
    if(g.is_object())
      h += "   goal: day target " + Money(ck::num(g, "day_target")) + ", today " + Money(ck::num(g, "today_pnl"), true) + ", left " +
           Money(ck::num(g, "remaining")) + ", " + std::to_string((int)ck::num(g, "entries_left")) + " entries left, risk a trade " +
           Money(ck::num(g, "risk_per_trade"));
    std::string kill = ck::read_text(RootDir() + "/trading/KILL");
    if(!kill.empty()) h += "   KILL SWITCH: " + kill.substr(0, 120);
    std::string hc = ControlsLine(Target());
    if(!hc.empty()) h += "   " + hc;
    head_->SetLabel(wxString::FromUTF8(h));
    head_->SetForegroundColour(kill.empty() ? (ModeSel() == "live" ? pal.live : pal.text) : pal.down);
    lanes_->Set(&day_data_, upto);
    FillLog();
    SetTitle(wxString::FromUTF8("OCA trader flow: " + ModeSel() + " " + DaySel()));
  }
  void FillLog() {
    log_->Freeze();
    log_->DeleteAllItems();
    long r = 0;
    for(auto it = day_data_.events.rbegin(); it != day_data_.events.rend() && r < 3000; ++it) {
      if(!lanes_->picked.empty() && it->product != lanes_->picked) continue;
      long i = log_->InsertItem(r++, wxString::FromUTF8(it->time));
      log_->SetItem(i, 1, wxString::FromUTF8(it->event));
      log_->SetItem(i, 2, wxString::FromUTF8(it->product));
      log_->SetItem(i, 3, wxString::FromUTF8(it->text));
      if(it->event == "refused") log_->SetItemTextColour(i, pal.muted);
      else if(it->event == "placed") log_->SetItemTextColour(i, pal.accent);
      else if(it->event == "status") log_->SetItemTextColour(i, pal.up);
      else if(it->event.find("error") != std::string::npos) log_->SetItemTextColour(i, pal.down);
    }
    log_->Thaw();
  }
};

static void Dump(const std::string &main_root, const std::string &core, const std::string &mode, const std::string &day, int at) {
  std::string root = main_root;
  for(auto &d : DataRoots(main_root)) if(d.name == core) root = d.root;
  fl::Day d = fl::load(main_root, root, mode.empty() ? "virtual" : mode, day.empty() ? Today() : day, Today(), at);
  std::cout << "OCA trader flow " << d.path << ": " << d.cycles << " cycles, " << d.lanes.size() << " coins, " << d.events.size() << " events\n";
  if(d.goal.is_object()) std::cout << "goal: day target " << ck::num(d.goal, "day_target") << ", left " << ck::num(d.goal, "remaining") << "\n";
  for(auto &l : d.lanes) {
    std::cout << l.product << " | " << l.state << " | entry " << l.entry_mode << " exit " << l.exit_mode << " | " << l.placed << " placed, " << l.fills
              << " filled, " << l.cancels << " cancelled, " << l.refusals << " refused | held " << l.held << " avg buy " << P(l.avg_buy())
              << " net " << (std::isnan(l.net) ? std::string("-") : Money(l.net, true)) << " | " << l.prices.size() << " prices, " << l.marks.size() << " marks\n";
  }
}

class App : public wxApp {
 public:
  bool OnInit() override {
    std::string data, core, mode, day;
    int at = -1;
    bool dump = false;
    for(int i = 1; i < argc; i++) {
      std::string a = argv[i].utf8_string();
      auto val = [&](const char *name, std::string &out) {
        std::string n = std::string("--") + name;
        if(a == n && i + 1 < argc) { out = argv[++i].utf8_string(); return true; }
        if(a.rfind(n + "=", 0) == 0) { out = a.substr(n.size() + 1); return true; }
        return false;
      };
      std::string t;
      if(val("data", data) || val("core", core) || val("mode", mode) || val("day", day)) continue;
      if(val("at", t)) { int m = oca::clock::parse_hhmm(t); at = m < 0 ? -1 : m * 60 + 59; continue; }
      if(a == "--dump") dump = true;
      else if(a == "--help" || a == "-h") {
        printf("usage: oca_trader_flow [--data DIR] [--core NAME] [--mode MODE] [--day YYYY-MM-DD] [--at HH:MM] [--dump]\n");
        return false;
      }
    }
    if(data.empty()) data = MainRoot();
    pal.Load();
    if(dump) { Dump(data, core, mode, day, at); return false; }
    (new FlowFrame(data, core, mode, day, at))->Show();
    return true;
  }
};

wxIMPLEMENT_APP(App);
