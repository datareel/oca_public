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
// broker.h: what the trader needs from a broker, so the same Trader runs on the virtual broker (virtual_broker.h, the
// simulated account) and on the live Coinbase account (coinbase_broker.h). BrokerError's error_class tells the trader
// what to do: reject (this order is refused: the coin is skipped for the day), rate / infra / auth (the cycle's error
// path and, after max_api_errors in a row, the kill switch). Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_TRADER_BROKER_H__
#define __OCA_TRADER_BROKER_H__

#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "planner.h"
#include "pyobj.h"

namespace oca {
namespace trader {

using py::Obj;

struct BrokerError : std::runtime_error {
  Obj status;                       // the HTTP status (or None)
  std::string code, error_class;
  bool auth_failure = false, unknown = false;
  BrokerError(const std::string &m, const Obj &st, const std::string &c, const std::string &cls = "infra", bool unk = false)
      : std::runtime_error(m), status(st), code(c), error_class(cls), unknown(unk) {}
};

class Broker {
public:
  virtual ~Broker() {}
  virtual std::string account_id() const = 0;
  virtual double cash() = 0;                                        // quote cash free for new buys
  virtual Obj total_cash_obj() = 0;                                 // the start-of-day cash line
  virtual std::map<std::string, double> positions() = 0;            // coins held (plan products: BTC-USD)
  virtual void update(const std::vector<std::pair<std::string, Bars>> &bars) = 0;   // this cycle's 5 minute bars
  virtual double size_step_of(const std::string &product, std::optional<double> price) = 0;
  virtual double round_price(const std::string &product, double price, const std::string &kind) = 0;
  virtual OrderIntent normalize(const OrderIntent &in) = 0;         // the product's size and price increments
  virtual std::string product_problem(const std::string &product) = 0;   // '' when the coin can be traded
  virtual Obj place(const Obj &intent) = 0;                         // {order_id}; throws BrokerError
  virtual bool order(const std::string &cid, Obj &out) = 0;         // {status, filled_qty, filled_price, fee}
  virtual void cancel(const std::string &cid) = 0;
  // A place that failed on a timeout / network / 5xx may still have made the order (a real exchange). Brokers that
  // can say so return true; the trader then keeps the intent as place_unknown and asks find_order about it later.
  virtual bool place_may_survive_errors() const { return false; }
  // the cycle's last price of a product (0 when unknown); the live limits of a manual market buy use it
  virtual double cycle_price(const std::string &product) { (void)product; return 0.0; }
  // the order of a client order id the broker may not have mapped yet (after a place_unknown): {status, ...}
  virtual bool find_order(const std::string &cid, const std::string &product, Obj &out) { (void)product; return order(cid, out); }
};

}  // namespace trader
}  // namespace oca

#endif  // __OCA_TRADER_BROKER_H__
