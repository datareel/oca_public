# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""The OCA Tk windows with no display: the models behind them, their --dump text, the actions and the launcher."""

import io
import json
import os
import tempfile
import time
import unittest
from contextlib import redirect_stdout

from oca_monitor import actions, cockpit_app, common, flow_model, launcher, manual_trade_app, models_app, records, \
    records_app, trades_app, trader_flow_app


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'w') as f:
        f.write(text)


def make_root(tmp):
    """A small data root: a virtual account with a position and an order, today's ledger, the trader page, prices."""
    now = int(time.time())
    day = common.et_day(now)
    utc_day = time.strftime('%Y-%m-%d', time.gmtime(now))
    root = os.path.join(tmp, 'oca_data')
    acct = {'cash': 900.5, 'start_cash': 1000, 'positions': {'BTC-USD': 0.001, 'ETH-USD': {'qty': 0}},
            'orders': {'c1': {'product': 'BTC-USD', 'side': 'BUY', 'leg': 'b1', 'purpose': 'entry', 'order_type': 'LIMIT',
                              'status': 'FILLED', 'base_size': 0.001, 'limit_price': 50000, 'filled_qty': 0.001,
                              'filled_price': 49000.0},
                       'c2': {'product': 'SOL-USD', 'side': 'BUY', 'leg': 'b1', 'purpose': 'entry', 'order_type': 'LIMIT',
                              'status': 'OPEN', 'base_size': 2, 'limit_price': 120.5, 'placed_at': day + 'T10:00:00'}}}
    write(root + '/trading/coinbase/virtual/account.json', json.dumps(acct))
    lines = [{'time': day + 'T09:00:00', 'event': 'cycle_ok'},
             {'time': day + 'T09:00:01', 'event': 'goal', 'day_target': 25, 'remaining': 20, 'entries_left': 3},
             {'time': day + 'T09:01:00', 'event': 'placed', 'intent': {'product': 'BTC-USD', 'side': 'BUY',
                                                                        'order_type': 'LIMIT', 'leg': 'b1', 'base_size': 0.001,
                                                                        'limit_price': 50000, 'purpose': 'entry',
                                                                        'client_order_id': 'c1'}},
             {'time': day + 'T09:02:00', 'event': 'status', 'client_order_id': 'c1', 'product': 'BTC-USD',
              'status': 'FILLED', 'filled_qty': 0.001, 'filled_price': 49000.0},
             {'time': day + 'T09:03:00', 'event': 'refused', 'product': 'DOGE-USD', 'reason': 'spread too wide'},
             {'time': day + 'T09:04:00', 'event': 'refused', 'product': 'PEPE-USD', 'reason': 'spread too wide'},
             {'time': day + 'T09:05:00', 'event': 'entry_mode', 'product': 'BTC-USD', 'mode': 'scale_in',
              'levels': {'Buy_Start': 50000, 'Stop_Exit': 47000}}]
    write(root + '/trading/coinbase/virtual/' + day + '.jsonl', '\n'.join(json.dumps(x) for x in lines) + '\nnot json\n')
    write(root + '/screeners/cip/trader/cip_trader.json', json.dumps({'mode': 'virtual', 'net': -12.5}))
    write(root + '/screeners/cip/trader/cip_trader_trades.csv',
          'Day,Product,Entry,Exit_Mode,Result,Net,Net_Pct,Fees,Cost,Avg_Buy,Avg_Sell,Exits\n'
          '%s,ETH-USD,full,ladder,Loss,-12.5,-0.0125,1.2,1000,3000,2962.5,"stop, flatten"\n' % day)
    write(root + '/screeners/cip/trader/cip_trader_days.csv',
          'Day,Trades,Wins,Win_Rate,Net,Fees,Cumulative,Note\n%s,1,0,0,-12.5,1.2,-12.5,\n' % day)
    write(root + '/var/oca_market/products/' + utc_day + '.jsonl',
          '{"cut": 1}\n' + '\n'.join(json.dumps({'timestamp_utc': 't1', 'product_id': p, 'price': v})
                                     for p, v in (('BTC-USD', 52000.0), ('SOL-USD', 121.0))) + '\n')
    write(root + '/screeners/cip/reports/cip_daytrade_top10.csv', 'Product,Score,Stop_Exit,Sell_Target_1\nBTC-USD,0.9,47000,55000\n')
    write(root + '/var/oca_regression/cip/corrections.json', json.dumps({'fit': {'a': 1.5, 'b': [1, 2]}, 'n': 3}))
    book = 'learn:%s:coinbase:virtual:public' % day
    learn = [{'class': 'TradeDay', 'event_id': 'learn:' + day},
             {'class': 'TradeBook', 'event_id': book, 'mode': 'virtual'},
             {'class': 'TradeBook', 'event_id': book.replace(':virtual:', ':virtual_futures:'), 'mode': 'virtual_futures'},
             {'class': 'Trade', 'event_id': book + ':trade:ETH-USD:1', 'parent': book, 'product_id': 'ETH-USD',
              'entry': 'full', 'exit_mode': 'ladder', 'result': 'Loss', 'net': -12.5, 'net_pct': -0.0125, 'fees': 1.2,
              'cost': 1000.0, 'avg_buy': 3000.0, 'avg_sell': 2962.5, 'exits': 'stop'},
             {'class': 'Fill', 'event_id': book + ':trade:ETH-USD:1:fill:b1', 'parent': book + ':trade:ETH-USD:1',
              'fill_time': day + 'T10:00:00', 'product_id': 'ETH-USD', 'side': 'BUY', 'leg': 'b1', 'purpose': 'entry',
              'filled_qty': 0.3333, 'filled_price': 3000.0, 'fee': 0.6},
             {'class': 'Lesson', 'event_id': book + ':trade:ETH-USD:1:lesson', 'parent': book + ':trade:ETH-USD:1',
              'tags': ['loss', 'stopped']}]
    write(root + '/var/oca_db/learn/' + day + '.jsonl', '\n'.join(json.dumps(x) for x in learn) + '\n')
    jroot = 'journal:%s:virtual:public' % day
    jr = [{'class': 'JournalDay', 'event_id': jroot, 'mode': 'virtual'},
          {'class': 'Refusal', 'event_id': jroot + ':r1', 'parent': jroot, 'product_id': 'DOGE-USD', 'count': 2,
           'first_time': day + 'T09:03:00', 'reason': 'spread too wide'},
          {'class': 'Refusal', 'event_id': jroot + ':r2', 'parent': jroot, 'product_id': 'ADA-USD', 'count': 5,
           'first_time': day + 'T08:00:00', 'reason': 'score under 45'},
          {'class': 'Missed', 'event_id': jroot + ':m1', 'parent': jroot, 'product_id': 'SOL-USD', 'outcome': 'target1',
           'net_pct': 0.031, 'why_not': 'score under 45'},
          {'class': 'Scorecard', 'event_id': jroot + ':s', 'parent': jroot, 'refused': 7, 'missed_wins': 1, 'picks': 5,
           'picks_won': 2},
          {'class': 'LossReview', 'event_id': jroot + ':loss', 'parent': jroot, 'product_id': 'ETH-USD', 'side': 'long',
           'entry_style': 'full', 'entry_time': '10:00:00', 'exit_time': '12:00:00', 'net': -12.5, 'net_pct': -0.0125,
           'regime': 'bear', 'causes': ['slipped through the stop', 'bear market regime']}]
    write(root + '/var/oca_db/journal/' + day + '.jsonl', '\n'.join(json.dumps(x) for x in jr) + '\n')
    write(root + '/var/oca_news/' + day + '.jsonl', '\n'.join(json.dumps(x) for x in [
        {'time': day + 'T01:00:00Z', 'source': 'coindesk', 'title': 'Bitcoin ETF inflows surge again', 'products': ['BTC-USD'],
         'tone': 'bullish', 'weight': 2},
        {'time': day + 'T02:00:00Z', 'source': 'theblock', 'title': 'Zcash unlock looms', 'products': ['ZEC-USD'],
         'tone': 'bearish', 'weight': 1}]) + '\n')
    write(root + '/var/oca_news/learn/' + day + '.jsonl', '\n'.join(json.dumps(x) for x in [
        {'product_id': 'ZEC-USD', 'move_pct': -17.7, 'direction': 'dump', 'items_before': 1, 'tones': ['bearish'],
         'tags': ['unlock'], 'titles': ['Zcash unlock looms'], 'first_item_time': day + 'T02:00:00Z'},
        {'product_id': 'INX-USD', 'move_pct': 27.5, 'direction': 'runner', 'items_before': 0, 'tones': [], 'tags': [],
         'titles': [], 'first_item_time': ''},
        {'product_id': 'BTC-USD', 'move_pct': 15.2, 'direction': 'runner', 'items_before': 1, 'tones': ['bearish'],
         'tags': [], 'titles': ['Bitcoin ETF inflows surge again'], 'first_item_time': day + 'T01:00:00Z'}]) + '\n')
    write(root + '/cores/registry.json', json.dumps({'production': 'public'}))
    write(root + '/cores/dev/core.json', json.dumps({'run_mode': 'virtual'}))
    os.makedirs(root + '/cores/dev/trading/coinbase/virtual', exist_ok=True)
    return root, day


class FormatTest(unittest.TestCase):
    def test_numbers(self):
        self.assertEqual(common.money(1234.567), '$1,234.57')
        self.assertEqual(common.money(-0.004, True), '$0.00')
        self.assertEqual(common.money(5, True), '+$5.00')
        self.assertEqual(common.money(-2500000), '-$2.50M')
        self.assertEqual(common.price(58493.421), '58493.42')
        self.assertEqual(common.price(0.04312), '0.043120')
        self.assertEqual(common.price(float('nan')), '-')
        self.assertEqual(common.qty(1754379125.4), '1,754,379,125')
        self.assertEqual(common.qty(25.5), '25.5')
        self.assertEqual(common.age_text(-1), 'never')
        self.assertEqual(common.age_text(7300), '2h ago')

    def test_json_like_nlohmann(self):
        self.assertEqual(common.dump({'b': 1, 'a': [1.5, None, True]}), '{"a":[1.5,null,true],"b":1}')
        self.assertEqual(common.jstr({'x': 5}, 'x'), '5')
        self.assertEqual(common.jstr({'x': None}, 'x'), '')
        self.assertEqual(common.num({'x': True}, 'x', 7), 7)
        self.assertIsNone(common.parse_line('{"p": NaN}')['p'])

    def test_csv(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = tmp + '/a.csv'
            write(p, 'A,B\n1,"x, ""y"""\n\n2,\r\n')
            self.assertEqual(common.read_csv(p), [{'A': '1', 'B': 'x, "y"'}, {'A': '2', 'B': ''}])
        self.assertEqual(common.fnum('3.5abc'), 3.5)
        self.assertEqual(common.fnum(''), 0.0)


class WindowsTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root, self.day = make_root(self.tmp.name)

    def tearDown(self):
        self.tmp.cleanup()

    def test_cockpit(self):
        text = cockpit_app.dump_text(self.root)
        self.assertIn('LIVE: NOT TRADING LIVE YET', text)
        self.assertIn('[production virtual] today -$12.50', text)
        self.assertIn('1 open $52.00 (+$3.00 est.), 1 orders working', text)
        self.assertIn('goal today $25.00, left $20.00, 3 entries left', text)
        self.assertIn('1 placed, 1 filled, 0 cancelled, 2 refused today', text)
        self.assertIn('production virtual | 2 | spread too wide | DOGE-USD, PEPE-USD | ', text)
        self.assertIn('production virtual | BTC-USD | 0.001 | 52000.00 | $52.00 | 49000.00 | +$3.00 | ', text)
        self.assertIn('BUY LIMIT b1 0.001 @ 50000 (entry)', text)
        self.assertIn('== Positions now (1)', text)

    def test_flow(self):
        d = flow_model.load(self.root, self.root, 'virtual', self.day, self.day)
        self.assertEqual([(ln.product, ln.state) for ln in d.lanes],
                         [('BTC-USD', 'Held'), ('SOL-USD', 'Working'), ('DOGE-USD', 'Refused'), ('PEPE-USD', 'Refused')])
        self.assertEqual(d.lanes[0].entry_mode, 'scale_in')
        self.assertEqual(d.cycles, 1)
        text = trader_flow_app.dump_text(self.root, '', 'virtual', self.day, -1)
        self.assertIn('BTC-USD | Held | entry scale_in exit  | 1 placed, 1 filled, 0 cancelled, 0 refused | held 0.001 '
                      'avg buy 49000.00 net - | 0 prices, 3 marks', text)
        early = flow_model.load(self.root, self.root, 'virtual', self.day, self.day, upto=9 * 3600 + 90)
        self.assertEqual([ln.product for ln in early.lanes], ['BTC-USD'])
        self.assertEqual(trader_flow_app.at_of('09:30'), (9 * 60 + 30) * 60 + 59)

    def test_trades(self):
        text = trades_app.dump_text(self.root, '', 'virtual')
        self.assertIn('today -12.5, week -12.5, to date -12.5, 1 closed, 0 won, fees 1.2', text)
        self.assertIn('How it ended | stop, flatten | 1 | 0 | 0% | -$12.50 | -$12.50 | $1.20 | ', text)
        self.assertIn('ladder | Loss | -$12.50 | -1.25% | $1.20 | $1,000.00 | 3000.00 | 2962.50 | stop, flatten | ', text)

    def test_models(self):
        text = models_app.dump_text(self.root, '', '')
        self.assertIn('== CIP day trade: 1 rows, 4 columns', text)
        self.assertIn('   first row coin BTC-USD, 2 levels, 0 hourly prices', text)
        self.assertIn('== Regression CIP: 3 rows, 2 columns', text)
        self.assertIn('== News: 2 rows, 6 columns', text)
        t = models_app.load_table(models_app.SOURCES[12], self.root, self.day)
        self.assertEqual(t.rows, [['fit.a', '1.5'], ['fit.b', '[1,2]'], ['n', '3']])

    def test_manual_summary(self):
        form = {'coin': 'btc-usd', 'side': 'Buy', 'type': 'Limit', 'dollars': True,
                'tranches': [('50000', '100'), ('', '')], 'targets': [('60000', '0.001')], 'stop': '45000',
                'duration': 'until cancelled', 'note': ''}
        doc, values = manual_trade_app.ticket_doc(form, 'm2611251200001a2b', 52000.0)
        self.assertEqual(doc['product'], 'BTC-USD')
        self.assertEqual(doc['tranches'], [{'price': 50000.0, 'size': 0.002}])
        self.assertEqual(values['tranches'], ['$100.00', ''])
        text, problems, warnings, levels = manual_trade_app.summary(form, doc, 52000.0, None, self.root, 'virtual')
        self.assertEqual(problems, [])
        self.assertIn('BUY 0.002 BTC-USD limit 50000.00 = $100.00', text)
        self.assertEqual([lv[0] for lv in levels], ['buy', 'stop', 'target'])
        form['stop'] = '51000'
        doc, _v = manual_trade_app.ticket_doc(form, 'm2611251200001a2b', 52000.0)
        self.assertIn('the stop must be under every buy price', manual_trade_app.summary(form, doc, 52000.0, None, self.root,
                                                                                         'virtual')[1])
        self.assertEqual(manual_trade_app.dev_modes(self.root), ['virtual'])

    def test_actions_virtual_only(self):
        self.assertEqual(actions.allowed(actions.Target(self.root, 'virtual', 'p')), '')
        self.assertIn('virtual traders only', actions.allowed(actions.Target(self.root, 'live', 'p')))
        t = actions.Target(self.root, 'virtual', 'production')
        c = actions.load_controls(t)
        c['coins']['BTC-USD'] = {'block': True, 'size_factor': 0.5}
        self.assertTrue(actions.save_controls(t, c))
        self.assertEqual(actions.controls_line(t), 'Human controls: BTC-USD blocked, size 0.5')
        self.assertTrue(actions.write_command(t, {'coin': 'BTC-USD', 'action': 'sell_now', 'reason': 'test'}))
        names = os.listdir(t.mode_dir() + '/human/commands')
        self.assertEqual(len(names), 1)
        self.assertRegex(names[0], r'^h\d{12}[0-9a-f]{4}\.json$')
        actions.record(t, {'action': 'sell_now', 'coin': 'BTC-USD'})
        with open(self.root + '/db/monitor/human_actions.jsonl') as f:
            rec = json.loads(f.read())
        self.assertEqual((rec['action'], rec['mode']), ('sell_now', 'virtual'))

    def test_roots_and_args(self):
        roots = common.data_roots(self.root)
        self.assertEqual([(r.name, r.production) for r in roots], [('public', True), ('dev', False)])
        self.assertEqual(roots[1].label, 'dev core dev (virtual)')
        o = cockpit_app.parse_args(['--data=X', '--core', 'dev', '--dump'], '', ('data', 'core'))
        self.assertEqual((o['data'], o['core'], o['dump']), ('X', 'dev', True))


class RecordsTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root, self.day = make_root(self.tmp.name)

    def tearDown(self):
        self.tmp.cleanup()

    def test_journal(self):
        j = records.journal(self.root, 'virtual', self.day, 3)
        self.assertEqual((j.n, j.wins, j.net), (1, 0, -12.5))
        self.assertEqual(j.days, [[self.day, '1', '0', '-$12.50', '$1.20', '7', '1', '5 / 2']])
        self.assertEqual(j.trades[0][-1], 'loss, stopped')
        self.assertEqual([r[1] for r in j.refusals], ['ADA-USD', 'DOGE-USD'])
        self.assertEqual(j.missed, [[self.day, 'SOL-USD', 'target1', '3.10%', 'score under 45']])
        self.assertEqual(j.losses[0][-1], 'slipped through the stop, bear market regime')
        self.assertEqual(records.journal(self.root, 'virtual_futures', self.day, 3).n, 0)

    def test_picks(self):
        p = records.picks(self.root, 'virtual', self.day)
        self.assertEqual(p.picks[0][1], 'BTC-USD')
        self.assertEqual(p.picks[0][10], 'held')
        self.assertEqual(p.picks[0][11], '1 (bullish 1)')
        self.assertEqual(p.news[0][-1], 'Bitcoin ETF inflows surge again')

    def test_learning(self):
        L = records.learning(self.root, self.day, 2)
        self.assertEqual((L.n, L.runners, L.dumps, L.caught), (3, 2, 1, 1))
        self.assertEqual([c[1] for c in L.cases], ['INX-USD', 'ZEC-USD', 'BTC-USD'])
        self.assertEqual([c[9] for c in L.cases], ['no news before', '', 'news, wrong tone'])
        self.assertIn(['tag', 'unlock', '1', '0', '1', '-17.70%'], L.catalysts)
        self.assertIn(['zcash', '1', '0', '1', '-17.70%'], L.phrases)
        self.assertEqual(L.sources[0][:3], ['coindesk', '1', '1'])
        buf = io.StringIO()
        with redirect_stdout(buf):
            self.assertEqual(records_app.main('learn', ['--data', self.root, '--day', self.day, '--days', '2', '--dump']), 0)
        self.assertIn('3 moves of 15% or more (2 runners, 1 dumps), 1 caught by the news', buf.getvalue())


class LauncherTest(unittest.TestCase):
    def test_example_every_app_can_start(self):
        with tempfile.TemporaryDirectory() as tmp:
            cfg = tmp + '/oca_launcher.ini'
            buf = io.StringIO()
            with redirect_stdout(buf):
                rc = launcher.main(['--config', cfg, '--check'])
            self.assertEqual(rc, 0, buf.getvalue())
            self.assertIn('13 of 13 apps can start', buf.getvalue())
            buf = io.StringIO()
            with redirect_stdout(buf):
                launcher.main(['--config', cfg, '--list'])
            groups = [line.split('\t')[1] for line in buf.getvalue().splitlines()]
            self.assertEqual(groups.count('Monitor'), 11)
            self.assertEqual(groups.count('Trade'), 1)
            self.assertEqual(groups.count('Settings'), 1)

    def test_wrappers_exist(self):
        from oca_common import paths
        for w in ('cockpit', 'trader_flow', 'trades', 'models', 'manual_trade', 'settings', 'journal', 'picks', 'learn'):
            p = os.path.join(paths.home(), 'automate', 'oca_%s_gui.sh' % w)
            self.assertTrue(os.access(p, os.X_OK), p)


if __name__ == '__main__':
    unittest.main()
