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
// htmlkit.h: the shared HTML helpers of the OCA pages (oca_public python/oca_cip/htmlkit.py's twin, byte for byte):
// every report is a fragment, one <div class="oca"> a PHP page includes, styled by oca_cip.css (every rule scoped to
// .oca); standalone_page() wraps a fragment for opening from disk; sortable_table() draws a table on the server and
// TABLE_SCRIPT adds sorting and the search box. Rows are py::Obj dicts (the records the models write). Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_PAGES_HTMLKIT_H__
#define __OCA_PAGES_HTMLKIT_H__

#include <cmath>
#include <fstream>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "py_fmt.h"
#include "py_json.h"
#include "pyobj.h"

namespace oca {
namespace pages {

using py::Obj;
using opt = std::optional<double>;

static const char *SITE_URL = "https://ocacore.com/crypto/";
static const char *SITE_NAME = "OCA";
static const char *PRODUCT = "OCA CIP";
static const char *PRODUCT_LONG = "Open Crypto Analysis Coins In Play Model";
static const char *VENDOR = "Datareel Software Development";
static const char *CSS_FILE = "oca_cip.css";
static const char *DISCLAIMER = "Rules based estimate from public market data. It is not financial advice and it cannot "
                                "foresee news or events that move a coin. Crypto trades 24/7 and can move fast at any hour. "
                                "Do your own research.";

// the static files (oca_cip.css, oca_favicon.ico): $OCA_HOME/cpp/oca_pages/static, else next to the binary's repo
inline std::string static_dir() {
  const char *h = getenv("OCA_HOME");
  if(h && *h) return std::string(h) + "/cpp/oca_pages/static";
  char buf[4096];
  ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
  std::string exe = n > 0 ? std::string(buf, (size_t)n) : "";
  std::string repo = exe.substr(0, exe.rfind('/'));
  repo = repo.substr(0, repo.rfind('/'));      // cpp/bin -> cpp
  return repo + "/oca_pages/static";
}
inline std::string read_file(const std::string &p) { std::ifstream in(p, std::ios::binary); std::stringstream ss; ss << in.rdbuf(); return ss.str(); }
inline std::string stylesheet_text() { return read_file(static_dir() + "/" + CSS_FILE); }
inline std::string base64(const std::string &in) {
  static const char *t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  size_t i = 0;
  for(; i + 2 < in.size(); i += 3) {
    unsigned v = ((unsigned char)in[i] << 16) | ((unsigned char)in[i + 1] << 8) | (unsigned char)in[i + 2];
    out += t[v >> 18]; out += t[(v >> 12) & 63]; out += t[(v >> 6) & 63]; out += t[v & 63];
  }
  if(i + 1 == in.size()) { unsigned v = (unsigned char)in[i] << 16; out += t[v >> 18]; out += t[(v >> 12) & 63]; out += "=="; }
  else if(i + 2 == in.size()) { unsigned v = ((unsigned char)in[i] << 16) | ((unsigned char)in[i + 1] << 8); out += t[v >> 18]; out += t[(v >> 12) & 63]; out += t[(v >> 6) & 63]; out += '='; }
  return out;
}
inline const std::string &ICON() { static const std::string s = "data:image/x-icon;base64," + base64(read_file(static_dir() + "/oca_favicon.ico")); return s; }

inline const std::map<std::string, std::string> &BADGE_CLASS() {
  static const std::map<std::string, std::string> m = {
      {"BUY", "oca-buy"}, {"SELL", "oca-sell"}, {"SHORT SELL", "oca-short"}, {"HOLD", ""}, {"Bullish", "oca-buy"}, {"Bearish", "oca-sell"},
      {"Mixed", ""}, {"Sideways", ""}, {"LONG WATCH", "oca-buy"}, {"SHORT WATCH", "oca-short"}, {"WATCH", ""}, {"High", "oca-sell"},
      {"Moderate", "oca-warn"}, {"Low", ""}, {"Strong", "oca-buy"}, {"Fair", "oca-warn"}, {"Weak", "oca-sell"}, {"Poor", "oca-sell"},
      {"Win", "oca-buy"}, {"Loss", "oca-sell"}, {"Loss (stopped)", "oca-sell"}, {"Breakeven", "oca-warn"}, {"No entry", ""}, {"No result", ""},
      {"Open", "oca-hold"}};
  return m;
}

// str(value) as Python prints it ('' for None)
inline std::string str(const Obj *v) {
  if(!v || v->kind == Obj::NONE) return "None";
  if(v->kind == Obj::FLOAT && std::isnan(v->f)) return "nan";
  if(v->kind == Obj::FLOAT && std::isinf(v->f)) return v->f > 0 ? "inf" : "-inf";
  return v->pystr();
}
// html.escape(str(value)) ('' for None)
inline std::string esc_s(const std::string &s) {
  std::string o;
  for(char c : s) {
    switch(c) {
      case '&': o += "&amp;"; break;
      case '<': o += "&lt;"; break;
      case '>': o += "&gt;"; break;
      case '"': o += "&quot;"; break;
      case '\'': o += "&#x27;"; break;
      default: o += c;
    }
  }
  return o;
}
inline std::string esc(const Obj *v) { return !v || v->kind == Obj::NONE ? "" : esc_s(str(v)); }
inline std::string esc(const Obj &v) { return esc(&v); }

// num(): a finite float or nothing
inline opt num(const Obj *v) {
  if(!v) return std::nullopt;
  double f;
  switch(v->kind) {
    case Obj::INT: f = (double)v->i; break;
    case Obj::FLOAT: f = v->f; break;
    case Obj::BOOL: f = v->b ? 1.0 : 0.0; break;
    case Obj::STR: {
      char *e;
      std::string s = v->s;
      size_t a = s.find_first_not_of(" \t\n\r"), b = s.find_last_not_of(" \t\n\r");
      if(a == std::string::npos) return std::nullopt;
      s = s.substr(a, b - a + 1);
      f = strtod(s.c_str(), &e);
      if(*e) return std::nullopt;
      break;
    }
    default: return std::nullopt;
  }
  if(std::isnan(f) || std::isinf(f)) return std::nullopt;
  return f;
}
inline opt num(const Obj &r, const std::string &k) { return num(r.get(k)); }

inline const std::string NDASH = "&ndash;";
inline std::string money(const opt &v) { return !v ? NDASH : py::comma(*v, 2); }
inline std::string money(const Obj *v) { return money(num(v)); }
inline std::string price(const opt &v) {
  if(!v) return NDASH;
  double x = *v;
  if(std::fabs(x) >= 1000) return py::comma(x, 2);
  if(std::fabs(x) >= 1e-4) return py::g(x, 6);
  std::string s = py::f(x, 12);
  while(!s.empty() && s.back() == '0') s.pop_back();
  return s;
}
inline std::string price(const Obj *v) { return price(num(v)); }
inline std::string whole(const opt &v) { return !v ? NDASH : py::comma(*v, 0); }
inline std::string big(const opt &v) {
  if(!v) return NDASH;
  double x = *v;
  const std::pair<double, const char *> lim[4] = {{1e12, "T"}, {1e9, "B"}, {1e6, "M"}, {1e3, "K"}};
  for(auto &l : lim) if(std::fabs(x) >= l.first) return py::comma(x / l.first, 2) + l.second;
  return py::comma(x, 0);
}
inline std::string pct(const opt &v, int digits = 1, bool signed_ = false) {
  if(!v) return NDASH;
  std::string text = py::pct(*v, digits, signed_);
  if(signed_ && *v) return std::string("<span class=\"") + (*v > 0 ? "oca-up" : "oca-down") + "\">" + text + "</span>";
  return text;
}
inline std::string pct(const Obj *v, int digits = 1, bool signed_ = false) { return pct(num(v), digits, signed_); }

inline std::string badge(const Obj *text, const std::string *cls_in = nullptr, bool big_badge = false) {
  if(!text || text->kind == Obj::NONE || (text->kind == Obj::STR && text->s.empty()) || (text->kind == Obj::FLOAT && std::isnan(text->f))) return "";
  std::string cls;
  if(cls_in) cls = *cls_in;
  else { auto it = BADGE_CLASS().find(str(text)); cls = it == BADGE_CLASS().end() ? "" : it->second; }
  std::string classes = "oca-badge";
  if(!cls.empty()) classes += " " + cls;
  if(big_badge) classes += " oca-big";
  return "<span class=\"" + classes + "\">" + esc(text) + "</span>";
}
inline std::string badge(const std::string &text, const std::string &cls) { Obj t = Obj::str(text); return badge(&t, &cls); }
inline std::string badge(const std::string &text) { Obj t = Obj::str(text); return badge(&t); }

inline std::string meter(const opt &v, double maximum, const std::string &label) {
  double width = !v ? 0 : std::max(0.0, std::min(100.0, 100 * *v / maximum));
  std::string text = !v ? NDASH : py::g(*v, 6) + "/" + py::g(maximum, 6);
  return "<div class=\"oca-meter\" role=\"img\" aria-label=\"" + esc_s(label) + " " + text + "\"><div class=\"oca-meter-track\">"
         "<div class=\"oca-meter-fill\" style=\"width:" + py::f(width, 0) + "%\"></div></div><span>" + text + "</span></div>";
}

inline std::string crumbs(const std::vector<std::pair<std::string, std::string>> &items) {   // (text, href or "")
  std::string sep = "<span aria-hidden=\"true\">/</span>";
  std::string o = "<nav class=\"oca-crumbs\" aria-label=\"Breadcrumb\"><a href=\"" + std::string(SITE_URL) + "\">" + SITE_NAME + "</a>";
  for(auto &it : items)
    o += sep + (it.second.empty() ? "<span>" + esc_s(it.first) + "</span>" : "<a href=\"" + esc_s(it.second) + "\">" + esc_s(it.first) + "</a>");
  return o + "</nav>";
}

inline std::string fragment(const std::string &kind, const std::string &body, const std::string &product = PRODUCT,
                            const std::string &product_long = PRODUCT_LONG) {
  return "<!-- " + product + " report (" + kind + "), " + VENDOR + ". Include file: style with " + CSS_FILE + "; see " + SITE_URL + " -->\n"
         "<div class=\"oca oca-" + kind + "\">\n" + body + "\n"
         "<p class=\"oca-footer\"><a href=\"" + SITE_URL + "\">" + product + "</a> (" + product_long + ") by " + VENDOR + ". " +
         esc_s(DISCLAIMER) + "</p>\n</div>\n";
}

inline std::string standalone_page(const std::string &title, const std::string &fragment_html, const std::string &css_href,
                                   const std::string &description = "", const std::string &product = PRODUCT) {
  return "<!doctype html>\n<html lang=\"en\">\n<head>\n<meta charset=\"utf-8\">\n"
         "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n"
         "<meta name=\"description\" content=\"" + esc_s(description) + "\">\n<meta name=\"robots\" content=\"noindex\">\n"
         "<meta name=\"author\" content=\"" + VENDOR + "\">\n<meta name=\"generator\" content=\"" + product + "\">\n"
         "<link rel=\"icon\" href=\"" + ICON() + "\">\n<link rel=\"stylesheet\" href=\"" + esc_s(css_href) + "\">\n"
         "<title>" + esc_s(title) + " | " + product + "</title>\n</head>\n<body class=\"oca-standalone\" data-oca-theme=\"auto\">\n" +
         fragment_html + "</body>\n</html>\n";
}

struct Col { std::string key, label, type; };
inline bool numeric_type(const std::string &t) {
  return t == "score" || t == "money" || t == "price" || t == "pct" || t == "spct" || t == "int" || t == "dec1" || t == "dec2" || t == "big";
}
inline bool is_nan_obj(const Obj *v) { return v && v->kind == Obj::FLOAT && std::isnan(v->f); }

inline std::string cell(const std::string &kind, const std::string &key, const Obj &row) {
  const Obj *value = row.get(key);
  opt v = num(value);
  std::string sort_value;
  if(numeric_type(kind)) sort_value = !v ? "" : py::repr(*v);
  else if(!value || value->kind == Obj::NONE || is_nan_obj(value)) sort_value = "";
  else sort_value = esc(value);
  std::string attr = " data-v=\"" + sort_value + "\"";
  if(kind == "ticker") {
    const Obj *href = row.get("href");
    std::string inner = href && href->truthy() ? "<a href=\"" + esc(href) + "\">" + esc(value) + "</a>" : esc(value);
    return "<td class=\"oca-tick\"" + attr + ">" + inner + "</td>";
  }
  if(kind == "score") {
    double width = !v ? 0 : std::max(0.0, std::min(100.0, *v));
    std::string text = !v ? NDASH : py::f(*v, 0);
    return "<td class=\"oca-scorecell\"" + attr + "><div class=\"oca-meter\"><div class=\"oca-meter-track\">"
           "<div class=\"oca-meter-fill\" style=\"width:" + py::f(width, 0) + "%\"></div></div><span>" + text + "</span></div></td>";
  }
  if(kind == "badge") return "<td" + attr + ">" + badge(value) + "</td>";
  std::string f;
  bool fmt = true;
  if(kind == "money") f = money(v);
  else if(kind == "price") f = price(v);
  else if(kind == "int") f = whole(v);
  else if(kind == "big") f = big(v);
  else if(kind == "pct") f = pct(v);
  else if(kind == "spct") f = pct(v, 1, true);
  else if(kind == "dec1") f = !v ? NDASH : py::f(*v, 1);
  else if(kind == "dec2") f = !v ? NDASH : py::f(*v, 2);
  else fmt = false;
  if(fmt) return "<td class=\"oca-num\"" + attr + ">" + f + "</td>";
  std::string text = !value || value->kind == Obj::NONE || is_nan_obj(value) ? "" : str(value);
  if(kind == "date") {   // text[:16] by characters
    size_t i = 0, k = 0;
    while(i < text.size() && k < 16) { unsigned char c = (unsigned char)text[i]; i += c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4; k++; }
    text = text.substr(0, std::min(i, text.size()));
  }
  if(kind == "wrap") return "<td class=\"oca-wrap\"" + attr + "><div>" + esc_s(text) + "</div></td>";
  return "<td" + attr + ">" + esc_s(text) + "</td>";
}

inline std::string sortable_table(const std::string &table_id, const std::vector<Col> &columns, const std::vector<Obj> &rows, const std::string &sort_key,
                                  bool descending = true, bool search = true, const std::string &empty = "No coins.",
                                  const std::pair<std::string, std::string> *detail = nullptr) {
  std::string order = descending ? "descending" : "ascending";
  std::string head;
  for(auto &c : columns)
    head += "<th data-k=\"" + esc_s(c.key) + "\"" + (numeric_type(c.type) ? " class=\"oca-num\"" : "") + " aria-sort=\"" +
            (c.key == sort_key ? order : "none") + "\"><button type=\"button\">" + esc_s(c.label) + "</button></th>";
  std::string body;
  for(auto &r : rows) {
    body += "<tr>";
    for(auto &c : columns) body += cell(c.type, c.key, r);
    body += "</tr>";
    const Obj *text = detail ? r.get(detail->first) : nullptr;
    if(text && text->kind == Obj::STR && !text->s.empty())
      body += "<tr class=\"oca-detail\"><td colspan=\"" + std::to_string(columns.size()) + "\"><div><span class=\"oca-muted\">" + esc_s(detail->second) +
              ":</span> " + esc(text) + "</div></td></tr>";
  }
  if(rows.empty()) body = "<tr><td colspan=\"" + std::to_string(columns.size()) + "\" class=\"oca-muted\">" + esc_s(empty) + "</td></tr>";
  std::string tools;
  if(search && !rows.empty())
    tools = "<div class=\"oca-toolbar\"><input type=\"search\" data-oca-filter=\"" + esc_s(table_id) + "\" placeholder=\"Search...\" "
            "aria-label=\"Search the table\"><span class=\"oca-muted\" data-oca-count=\"" + esc_s(table_id) + "\">" + std::to_string(rows.size()) +
            " coins</span></div>";
  return tools + "<div class=\"oca-table-wrap\"><table class=\"oca-sum oca-sortable\" id=\"" + esc_s(table_id) + "\"><thead><tr>" + head +
         "</tr></thead><tbody>" + body + "</tbody></table></div>";
}

static const char *TABLE_SCRIPT = R"OCAJS(<script>
(function () {
  'use strict';
  function val(td, numeric) {
    var v = td ? td.getAttribute('data-v') : '';
    if (v === null || v === '') return null;
    return numeric ? Number(v) : v.toLowerCase();
  }
  document.querySelectorAll('table.oca-sortable').forEach(function (table) {
    if (table.dataset.ocaSortReady) return;   // a page can include several fragments, each with this
    table.dataset.ocaSortReady = '1';         // script: bind every table only once
    var tbody = table.tBodies[0];
    table.tHead.addEventListener('click', function (e) {
      var th = e.target.closest('th'); if (!th) return;
      var ths = Array.prototype.slice.call(th.parentNode.children), i = ths.indexOf(th);
      var numeric = th.className.indexOf('oca-num') >= 0;
      var dir = th.getAttribute('aria-sort') === 'descending' ? 1 : th.getAttribute('aria-sort') === 'ascending' ? -1 : (numeric ? -1 : 1);
      ths.forEach(function (h) { h.setAttribute('aria-sort', 'none'); });
      th.setAttribute('aria-sort', dir < 0 ? 'descending' : 'ascending');
      var groups = [];   // a row and its detail line (tr.oca-detail) move together
      Array.prototype.forEach.call(tbody.rows, function (r) {
        if (r.className.indexOf('oca-detail') >= 0 && groups.length) groups[groups.length - 1].push(r);
        else groups.push([r]);
      });
      groups.sort(function (a, b) {
        var x = val(a[0].cells[i], numeric), y = val(b[0].cells[i], numeric);
        if (x === null || y === null) return x === y ? 0 : x === null ? 1 : -1;   // blanks last
        return (numeric ? x - y : x.localeCompare(y, undefined, {numeric: true})) * dir;
      });
      groups.forEach(function (g) { g.forEach(function (r) { tbody.appendChild(r); }); });
    });
  });
  document.querySelectorAll('input[data-oca-filter]').forEach(function (input) {
    if (input.dataset.ocaFilterReady) return;
    input.dataset.ocaFilterReady = '1';
    var id = input.getAttribute('data-oca-filter'), table = document.getElementById(id);
    var count = document.querySelector('[data-oca-count="' + id + '"]');
    input.addEventListener('input', function () {
      var q = input.value.trim().toLowerCase(), shown = 0, total = 0, rows = table.tBodies[0].rows, hit = true;
      for (var i = 0; i < rows.length; i++) {
        if (rows[i].className.indexOf('oca-detail') >= 0) { rows[i].hidden = !hit; continue; }
        var next = rows[i + 1], text = rows[i].textContent;
        if (next && next.className.indexOf('oca-detail') >= 0) text += ' ' + next.textContent;
        hit = !q || text.toLowerCase().indexOf(q) >= 0;
        rows[i].hidden = !hit; total++; if (hit) shown++;
      }
      if (count) count.textContent = shown + ' of ' + total + ' coins';
    });
  });
})();
</script>)OCAJS";

}  // namespace pages
}  // namespace oca

#endif  // __OCA_PAGES_HTMLKIT_H__
