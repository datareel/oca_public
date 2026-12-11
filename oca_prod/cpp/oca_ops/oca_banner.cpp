// ----------------------------------------------------------- //
// C++ Source Code File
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
// oca_banner: news and scheduled maintenance banners on every page of the OCA site (open_crypto's oca_banner.py, the
// same file format: {"version": 1, "updated": UNIX, "banners": [...]}, indent 2). automate/oca_banner.sh runs it on
// $OCA_DATA/all_crypto/oca_banner.json and uploads the file (website/public.updaters, OCA_UPLOAD=1).
//
//   oca_banner --file FILE maintenance START END MESSAGE [--notice-hours 72] [--link URL]
//   oca_banner --file FILE news MESSAGE [--from START] [--until END] [--link URL]
//   oca_banner --file FILE list | remove ID | clear                       [--now UNIX: tests]
//
// Times are US Eastern 'YYYY-MM-DD HH:MM' or 'now'. Messages are plain text up to 300 characters (the site escapes
// them); --link is an https:// address or a site path starting with /. Expired banners are dropped on every change.
// Exit 0 ok, 1 file error, 64 bad arguments.
// ----------------------------------------------------------- //
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "oca_clock.h"
#include "py_fmt.h"
#include "pyobj.h"

using oca::py::Obj;
namespace fs = std::filesystem;

static const size_t MAX_MESSAGE = 300;
struct Usage : std::runtime_error { explicit Usage(const std::string &m) : std::runtime_error(m) {} };

static size_t chars(const std::string &s) { size_t n = 0; for(unsigned char c : s) if((c & 0xC0) != 0x80) n++; return n; }

static int64_t parse_time(const std::string &text, int64_t now) {
  std::string t = text;
  while(!t.empty() && isspace((unsigned char)t.front())) t.erase(0, 1);
  while(!t.empty() && isspace((unsigned char)t.back())) t.pop_back();
  std::string low = t;
  for(auto &c : low) c = (char)tolower((unsigned char)c);
  if(low == "now") return now;
  int y, mo, d, h, mi;
  char extra;
  if(sscanf(t.c_str(), "%4d-%2d-%2d %2d:%2d%c", &y, &mo, &d, &h, &mi, &extra) != 5 || mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59)
    throw Usage("time '" + text + "' must be 'YYYY-MM-DD HH:MM' (US Eastern) or 'now'");
  return oca::clock::et_to_utc(y, (unsigned)mo, (unsigned)d, h, mi, 0);
}

static std::string check_message(const std::string &m) {
  std::istringstream in(m);
  std::string w, out;
  while(in >> w) out += (out.empty() ? "" : " ") + w;
  if(out.empty()) throw Usage("the message is empty");
  if(chars(out) > MAX_MESSAGE) throw Usage("the message is " + std::to_string(chars(out)) + " characters, at most " + std::to_string(MAX_MESSAGE));
  return out;
}

static Obj check_link(const std::string *link) {
  if(!link) return Obj::none();
  const std::string &l = *link;
  bool ok = l.rfind("https://", 0) == 0 || (l.rfind("/", 0) == 0 && l.rfind("//", 0) != 0);
  if(!ok || l.find_first_of(" \"'<>") != std::string::npos) throw Usage("--link must be an https:// address or a site path starting with /");
  return Obj::str(l);
}

static std::string fmt(const Obj *ts) {
  if(!ts || ts->is_none()) return "-";
  static const char *wd[] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
  oca::clock::Local l = oca::clock::to_et((int64_t)ts->num());
  char b[48];
  snprintf(b, sizeof(b), "%s %04d-%02u-%02u %02d:%02d ET", wd[l.weekday], l.year, l.month, l.day, l.hour, l.minute);
  return b;
}

static bool expired(const Obj &b, int64_t now) { const Obj *e = b.get("end"); return e && !e->is_none() && e->num() <= now; }
static std::string showing(const Obj &b, int64_t now) {
  const Obj *sf = b.get("show_from");
  if(expired(b, now) || (sf ? sf->num() : 0) > now) return "";
  if(b.get("kind") && b.get("kind")->pystr() == "maintenance") return b.get("start")->num() <= now ? "now" : "upcoming";
  return "news";
}
static std::string unique_id(const std::string &prefix, int64_t when, const std::vector<Obj> &banners) {
  oca::clock::Local l = oca::clock::to_et(when);
  char b[40];
  snprintf(b, sizeof(b), "%s-%04d%02u%02u-%02d%02d", prefix.c_str(), l.year, l.month, l.day, l.hour, l.minute);
  std::string base = b, out = base;
  int n = 2;
  auto taken = [&](const std::string &id) { for(auto &x : banners) if(x.get("id") && x.get("id")->pystr() == id) return true; return false; };
  while(taken(out)) out = base + "-" + std::to_string(n++);
  return out;
}
static std::string pad(const std::string &s, size_t w) { return s.size() >= w ? s : s + std::string(w - s.size(), ' '); }

int main(int argc, char **argv) {
  std::string file, cmd;
  std::vector<std::string> pos;
  std::string link_v, from_v = "now", until_v;
  bool have_link = false, have_until = false;
  double notice = 72;
  int64_t now = 0;
  try {
    for(int i = 1; i < argc; i++) {
      std::string a = argv[i];
      auto val = [&]() { if(i + 1 >= argc) throw Usage(a + " needs a value"); return std::string(argv[++i]); };
      if(a == "--file") file = val();
      else if(a == "--link") { link_v = val(); have_link = true; }
      else if(a == "--from") from_v = val();
      else if(a == "--until") { until_v = val(); have_until = true; }
      else if(a == "--notice-hours") { std::string v = val(); char *e; notice = strtod(v.c_str(), &e); if(*e || v.empty()) throw Usage("--notice-hours takes a number"); }
      else if(a == "--now") now = std::stoll(val());
      else if(a == "-h" || a == "--help") { std::cout << "usage: oca_banner --file FILE maintenance START END MESSAGE | news MESSAGE | list | remove ID | clear\n"; return 0; }
      else if(cmd.empty()) cmd = a;
      else pos.push_back(a);
    }
    if(file.empty()) throw Usage("--file is required");
    size_t need = cmd == "maintenance" ? 3 : cmd == "news" || cmd == "remove" ? 1 : cmd == "list" || cmd == "clear" ? 0 : 99;
    if(need == 99) throw Usage("the command is maintenance, news, list, remove or clear");
    if(pos.size() != need) throw Usage(cmd + " takes " + std::to_string(need) + " argument(s)");
  } catch(const std::exception &e) { std::cerr << "oca_banner: " << e.what() << "\n"; return 64; }
  if(!now) now = (int64_t)time(nullptr);
  now -= ((now % 60) + 60) % 60;                     // replace(second=0)
  std::vector<Obj> banners;
  try {
    if(fs::exists(file)) {
      std::ifstream in(file);
      std::stringstream ss;
      ss << in.rdbuf();
      std::string t = ss.str();
      Obj d = oca::py::loads(t.empty() ? "{}" : t);
      const Obj *b = d.get("banners");
      if(b && b->kind == Obj::LIST) banners = b->list;
    }
  } catch(const std::exception &e) { std::cerr << "error: cannot read " << file << ": " << e.what() << "\n"; return 1; }
  std::string new_id;
  try {
    if(cmd == "list") {
      if(banners.empty()) std::cout << "No banners.\n";
      for(auto &b : banners) {
        std::string state = showing(b, now);
        if(state.empty()) state = expired(b, now) ? "expired" : "scheduled";
        std::cout << pad(b.get("id")->pystr(), 22) << " " << pad(b.get("kind")->pystr(), 11) << " " << pad(state, 9) << " start " << fmt(b.get("start"))
                  << "  end " << fmt(b.get("end")) << "  shown from " << fmt(b.get("show_from")) << "\n    " << b.get("message")->pystr();
        if(b.get("link") && b.get("link")->truthy()) std::cout << "\n    link " << b.get("link")->pystr();
        std::cout << "\n";
      }
      return 0;
    }
    if(cmd == "clear") banners.clear();
    else if(cmd == "remove") {
      bool any = false;
      std::vector<Obj> keep;
      for(auto &b : banners) { if(b.get("id") && b.get("id")->pystr() == pos[0]) any = true; else keep.push_back(b); }
      if(!any) { std::cerr << "error: no banner '" << pos[0] << "' (see: oca_banner.sh list)\n"; return 64; }
      banners = keep;
    } else if(cmd == "maintenance") {
      int64_t start = parse_time(pos[0], now), end = parse_time(pos[1], now);
      if(end <= start || end <= now) throw Usage("the end must be after the start and in the future");
      if(notice < 0) throw Usage("--notice-hours cannot be negative");
      int64_t show = (int64_t)std::floor((double)start - notice * 3600.0);
      new_id = unique_id("m", start, banners);
      Obj b = Obj::new_dict();
      b.set("id", Obj::str(new_id)); b.set("kind", Obj::str("maintenance")); b.set("message", Obj::str(check_message(pos[2])));
      b.set("start", Obj::integer(start)); b.set("end", Obj::integer(end)); b.set("show_from", Obj::integer(show));
      b.set("link", check_link(have_link ? &link_v : nullptr)); b.set("created", Obj::integer(now));
      banners.push_back(b);
    } else if(cmd == "news") {
      int64_t start = parse_time(from_v, now);
      bool he = have_until;
      int64_t end = he ? parse_time(until_v, now) : 0;
      if(he && (end <= start || end <= now)) throw Usage("--until must be after --from and in the future");
      new_id = unique_id("n", start, banners);
      Obj b = Obj::new_dict();
      b.set("id", Obj::str(new_id)); b.set("kind", Obj::str("news")); b.set("message", Obj::str(check_message(pos[0])));
      b.set("start", Obj::integer(start)); b.set("end", he ? Obj::integer(end) : Obj::none()); b.set("show_from", Obj::integer(start));
      b.set("link", check_link(have_link ? &link_v : nullptr)); b.set("created", Obj::integer(now));
      banners.push_back(b);
    }
  } catch(const Usage &e) { std::cerr << "error: " << e.what() << "\n"; return 64; }
  std::vector<Obj> keep;
  for(auto &b : banners) if(!expired(b, now)) keep.push_back(b);
  std::stable_sort(keep.begin(), keep.end(), [](const Obj &a, const Obj &b) {
    const Obj *sa = a.get("start"), *sb = b.get("start");
    double x = sa && sa->truthy() ? sa->num() : 0, y = sb && sb->truthy() ? sb->num() : 0;
    if(x != y) return x < y;
    return a.get("id")->pystr() < b.get("id")->pystr();
  });
  Obj doc = Obj::new_dict();
  Obj list = Obj::new_list();
  for(auto &b : keep) list.push(b);
  doc.set("version", Obj::integer(1)); doc.set("updated", Obj::integer(now)); doc.set("banners", list);
  try {
    fs::path p(file);
    if(p.has_parent_path()) fs::create_directories(p.parent_path());
    std::string tmp = (p.has_parent_path() ? p.parent_path().string() + "/" : std::string()) + ".oca_banner." + std::to_string(getpid()) + ".tmp";
    { std::ofstream f(tmp, std::ios::binary); f << doc.dumps(2) << "\n"; if(!f) throw std::runtime_error("write failed"); }
    chmod(tmp.c_str(), 0644);
    fs::rename(tmp, file);
  } catch(const std::exception &e) { std::cerr << "error: cannot write " << file << ": " << e.what() << "\n"; return 1; }
  if(cmd == "maintenance" || cmd == "news")
    for(auto &b : keep)
      if(b.get("id")->pystr() == new_id) {
        const Obj *e = b.get("end");
        std::cout << "Added " << new_id << ": shown from " << fmt(b.get("show_from")) << (e && e->truthy() ? " until " + fmt(e) : std::string()) << "\n";
      }
  std::cout << keep.size() << " banner(s) in " << file << "\n";
  return 0;
}
