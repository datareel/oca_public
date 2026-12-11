// ----------------------------------------------------------- //
// C++ Source File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 12/10/2026
// Date Last Modified: 12/10/2026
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
// OCA's encrypted key store on scratch EPDB databases in the system's scratch folder (removed at the end), with
// made-up values: never a real key, never the person's own database. The EPDB tests are skipped when
// epdb_auth_tool is not installed. Also: the unlock settings, base64, the command splitter, run_program, and the key
// source (the environment first, then the store; live trading keys refused; the record names).
// ----------------------------------------------------------- //
#include <stdlib.h>

#include <cstdio>
#include <filesystem>
#include <fstream>

#include "key_source.h"
#include "keystore.h"
#include "nlohmann/json.hpp"
#include "sysutil.h"
#include "test_main.h"
#include "unlock.h"

using namespace oca;
namespace fs = std::filesystem;

namespace {
std::string scratch(const char *name) {
  const char *t = std::getenv("TMPDIR");
  std::string p = sys::path_join(t && *t ? t : "/tmp", std::string(name) + "_" + std::to_string(sys::process_id()));
  fs::remove_all(p);
  return p;
}
bool have_epdb() {
  static const bool found = keys::KeyStore("", keys::Auth()).tool_found();
  return found;
}
keys::Auth pw(const char *p) {
  keys::Auth a;
  a.password = p;
  return a;
}
}  // namespace

TEST(password_unlock) {
  if(!have_epdb()) return;
  std::string dir = scratch("oca_test_keys");
  std::string db = sys::path_join(sys::path_join(dir, "keys"), "oca_keys.ehd");
  keys::KeyStore ks(db, pw("scratch-password-1"));
  keys::Result r = ks.create();
  CHECK(r.ok);
  CHECK((fs::status(sys::path_join(dir, "keys")).permissions() & fs::perms::all) == fs::perms::owner_all);
  CHECK(!ks.create().ok);   // exists already
  std::vector<std::string> names;
  CHECK(ks.list(names).ok);
  CHECK(names.empty());
  // values with the input escapes: a backslash, a tab and '=' survive
  CHECK(ks.set("coinbase", {{"username", "MADE-UP-ID"}, {"password", "made\\up\tsecret=x"}}).ok);
  CHECK(ks.set("anthropic", {{"password", "MADE-UP-2"}}).ok);
  CHECK(ks.list(names).ok);
  CHECK_EQ(names.size(), std::size_t(2));
  if(names.size() == 2) CHECK_EQ(names[0], std::string("anthropic"));
  std::string v;
  CHECK(ks.get("coinbase", "password", v).ok);
  CHECK_EQ(v, std::string("made\\up\tsecret=x"));
  CHECK(ks.get("coinbase", "username", v).ok);
  CHECK_EQ(v, std::string("MADE-UP-ID"));
  // update one field, the others stay
  CHECK(ks.set("coinbase", {{"password", "MADE-UP-NEW"}}).ok);
  CHECK(ks.get("coinbase", "password", v).ok);
  CHECK_EQ(v, std::string("MADE-UP-NEW"));
  CHECK(ks.get("coinbase", "username", v).ok);
  CHECK_EQ(v, std::string("MADE-UP-ID"));
  sys::wipe(v);
  CHECK(v.empty());
  // refusals
  keys::Result nf = ks.get("gemini", "password", v);
  CHECK(!nf.ok);
  CHECK_EQ(nf.code, 3);
  CHECK(!ks.set("bad name", {{"password", "x"}}).ok);
  CHECK(!ks.set("x", {{"bogus", "x"}}).ok);
  CHECK(!keys::valid_name("-rf"));
  keys::KeyStore wrong(db, pw("not-the-password"));
  keys::Result w = wrong.list(names);
  CHECK(!w.ok);
  CHECK_EQ(w.code, 2);
  CHECK(w.error.find("not-the-password") == std::string::npos);
  // remove
  CHECK(ks.remove("anthropic").ok);
  CHECK(ks.list(names).ok);
  CHECK_EQ(names.size(), std::size_t(1));
  std::string info;
  CHECK(ks.info(info).ok);
  CHECK(info.find("\"records\": 1") != std::string::npos);
  CHECK(info.find("MADE-UP") == std::string::npos);
  fs::remove_all(dir);
}

TEST(key_file_unlock) {
  if(!have_epdb()) return;
  std::string dir = scratch("oca_test_keys_kf");
  keys::Auth a;
  a.method = keys::Auth::Method::KeyFile;
  a.file = sys::path_join(sys::path_join(dir, "secret"), "oca_keys.key");
  keys::KeyStore ks(sys::path_join(dir, "k.ehd"), a);
  CHECK(ks.create().ok);
  CHECK(fs::exists(a.file));   // generated
  CHECK(ks.set("gemini", {{"password", "MADE-UP-3"}}).ok);
  std::string v;
  CHECK(ks.get("gemini", "password", v).ok);
  CHECK_EQ(v, std::string("MADE-UP-3"));
  keys::KeyStore by_password(sys::path_join(dir, "k.ehd"), pw("scratch-password-1"));
  std::vector<std::string> names;
  CHECK(!by_password.list(names).ok);
  fs::remove_all(dir);
}

// The key source: the environment wins, then the store (unlocked by OCA_KEYS_KEY_FILE here), live keys refused
TEST(key_source) {
  std::string rec, fld;
  CHECK(keys::record_for("COINBASE_API_KEY", rec, fld) && rec == "coinbase" && fld == "username");
  CHECK(keys::record_for("COINBASE_API_SECRET", rec, fld) && rec == "coinbase" && fld == "password");
  CHECK(keys::record_for("COINBASE_TRADE_API_KEY", rec, fld) && rec == "coinbase-trade" && fld == "username");
  CHECK(keys::record_for("COINBASE_TRADE_API_SECRET", rec, fld) && rec == "coinbase-trade" && fld == "password");
  CHECK(keys::record_for("ANTHROPIC_API_KEY", rec, fld) && rec == "anthropic" && fld == "password");
  CHECK(keys::record_for("GEMINI_API_KEY", rec, fld) && rec == "gemini");
  CHECK(keys::record_for("MY_MODEL_TOKEN", rec, fld) && rec == "my_model");
  for(const char *live : {"COINBASE_LIVE_SECRET", "COINBASE_TRADE_API_KEY", "OCA_TRADING_KEY", "my_broker_key"})
    CHECK(keys::is_live_key_name(live));
  CHECK(!keys::is_live_key_name("COINBASE_API_KEY"));
  std::string dir = scratch("oca_test_keys_src");
  ::setenv("OCA_KEYS_DB", sys::path_join(dir, "none.ehd").c_str(), 1);
  ::unsetenv("OCA_TEST_SRC_API_KEY");
  keys::reset_key_source();
  std::string why;
  CHECK_EQ(keys::secret("OCA_TEST_SRC_API_KEY", &why), std::string(""));
  CHECK(why.find("no keys database") != std::string::npos);
  ::setenv("OCA_TEST_SRC_API_KEY", "from-env\n", 1);
  CHECK_EQ(keys::secret("OCA_TEST_SRC_API_KEY"), std::string("from-env"));
  ::setenv("COINBASE_LIVE_SECRET", "x", 1);
  why.clear();
  CHECK_EQ(keys::secret("COINBASE_LIVE_SECRET", &why), std::string(""));
  CHECK(why.find("live trading key") != std::string::npos);
  // live_key: the broker code's entry point reads a live broker key from the environment (then the store)
  ::setenv("COINBASE_LIVE_SECRET", "made-up\n", 1);
  CHECK_EQ(keys::live_key("COINBASE_LIVE_SECRET"), std::string("made-up"));
  why.clear();
  CHECK_EQ(keys::secret("COINBASE_LIVE_SECRET", &why), std::string(""));   // data / model lookups still refuse it
  ::unsetenv("COINBASE_LIVE_SECRET");
  if(have_epdb()) {
    keys::Auth a;
    a.method = keys::Auth::Method::KeyFile;
    a.file = sys::path_join(sys::path_join(dir, "secret"), "oca_keys.key");
    const std::string db = sys::path_join(sys::path_join(dir, "keys"), "oca_keys.ehd");
    keys::KeyStore ks(db, a);
    CHECK(ks.create().ok);
    CHECK(ks.set("oca_test_src", {{"password", "MADE-UP-FROM-STORE"}}).ok);
    CHECK(ks.set("coinbase", {{"username", "MADE-UP-ID"}, {"password", "MADE-UP-SECRET"}}).ok);
    ::setenv("OCA_KEYS_DB", db.c_str(), 1);
    ::setenv("OCA_KEYS_KEY_FILE", a.file.c_str(), 1);
    keys::reset_key_source();
    CHECK_EQ(keys::secret("OCA_TEST_SRC_API_KEY"), std::string("from-env"));   // the environment wins
    ::unsetenv("OCA_TEST_SRC_API_KEY");
    keys::reset_key_source();
    CHECK_EQ(keys::secret("OCA_TEST_SRC_API_KEY"), std::string("MADE-UP-FROM-STORE"));
    ::unsetenv("COINBASE_API_KEY");
    ::unsetenv("COINBASE_API_SECRET");
    CHECK_EQ(keys::secret("COINBASE_API_KEY"), std::string("MADE-UP-ID"));
    CHECK_EQ(keys::secret("COINBASE_API_SECRET"), std::string("MADE-UP-SECRET"));
    why.clear();
    CHECK_EQ(keys::secret("GEMINI_API_KEY", &why), std::string(""));   // not stored
    CHECK(why.find("oca_keys set gemini") != std::string::npos);
    CHECK(why.find("MADE-UP") == std::string::npos);
    // the wrong key file: locked, says why, never a value
    ::setenv("OCA_KEYS_KEY_FILE", sys::path_join(dir, "no.key").c_str(), 1);
    keys::reset_key_source();
    why.clear();
    CHECK_EQ(keys::secret("OCA_TEST_SRC_API_KEY", &why), std::string(""));
    CHECK(!why.empty() && why.find("MADE-UP") == std::string::npos);
    ::unsetenv("OCA_KEYS_KEY_FILE");
  }
  // no unlock method and no terminal: locked, no prompt
  keys::reset_key_source();
  why.clear();
  CHECK_EQ(keys::secret("OCA_TEST_SRC_API_KEY", &why), std::string(""));
  if(have_epdb()) CHECK(why.find("locked") != std::string::npos);
  ::unsetenv("OCA_KEYS_DB");
  keys::reset_key_source();
  fs::remove_all(dir);
}

TEST(unlock_settings) {
  for(const std::string &x : {std::string(""), std::string("f"), std::string("fo"), std::string("foo"), std::string("foob"),
                              std::string("\0\xff\x10 made-up", 12)}) {
    std::string back;
    CHECK(keys::base64_decode(keys::base64_encode(x), back));
    CHECK(back == x);
  }
  CHECK_EQ(keys::base64_encode("foobar"), std::string("Zm9vYmFy"));
  std::string bad;
  CHECK(!keys::base64_decode("no*base64", bad));
  auto w = keys::split_command("pass show \"oca_keys\" 'a b' x;y");
  CHECK_EQ(w.size(), std::size_t(5));
  if(w.size() == 5) {
    CHECK_EQ(w[2], std::string("oca_keys"));
    CHECK_EQ(w[3], std::string("a b"));
    CHECK_EQ(w[4], std::string("x;y"));
  }
  std::string err;
  keys::UnlockConfig c;
  c.provider = "aws";
  CHECK(!keys::check_unlock_config(c, err) && err.find("--key-id") != std::string::npos);
  c.key = "alias/oca";
  err.clear();
  CHECK(keys::check_unlock_config(c, err));
  c = keys::UnlockConfig();
  c.provider = "gcp";
  c.key = "my-key";
  CHECK(!keys::check_unlock_config(c, err));
  c.key = "projects/p/locations/global/keyRings/r/cryptoKeys/k";
  err.clear();
  CHECK(keys::check_unlock_config(c, err));
  c = keys::UnlockConfig();
  c.provider = "azure";
  c.vault_name = "v";
  CHECK(!keys::check_unlock_config(c, err));
  c = keys::UnlockConfig();
  c.provider = "smoke-signals";
  CHECK(!keys::check_unlock_config(c, err));
  CHECK_EQ(keys::unlock_providers().size(), std::size_t(5));
  std::string dir = scratch("oca_test_unlock");
  keys::UnlockConfig v, r;
  v.provider = "vault";
  v.path = "secret/oca/keys";
  err.clear();
  CHECK(!keys::load_unlock_config(dir, r, err) && err.empty());
  CHECK(keys::save_unlock_config(dir, v, err));
  CHECK(keys::load_unlock_config(dir, r, err));
  CHECK_EQ(r.provider, std::string("vault"));
  CHECK_EQ(r.path, std::string("secret/oca/keys"));
  CHECK(!sys::others_can_access(keys::unlock_config_path(dir)));
  fs::remove_all(dir);
}

TEST(run_program_io) {
  sys::ProgramResult p = sys::run_program({"/bin/sh", "-c", "read x; echo \"got $x\"; echo err >&2; exit 3"}, "made-up\n");
  CHECK(p.started);
  CHECK_EQ(p.exit_code, 3);
  CHECK_EQ(p.out, std::string("got made-up\n"));
  CHECK_EQ(p.err, std::string("err\n"));
  sys::ProgramResult t = sys::run_program({"/bin/sleep", "5"}, "", 1);
  CHECK(t.timed_out);
  sys::ProgramResult n = sys::run_program({"/nonexistent/prog"}, "");
  CHECK(!n.started);
  CHECK(sys::find_program("sh").find("/sh") != std::string::npos);
  std::string s = "secret";
  sys::wipe(s);
  CHECK(s.empty());
}

int main() {
  if(!have_epdb()) std::printf("skip: the EPDB tests (epdb_auth_tool not found: %s)\n", keys::KeyStore("", keys::Auth()).tool().c_str());
  return oca_test::run_all();
}
