# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""Tests of oca_cores.site_export (the ocacore.com site export, ocacore-site/1) on a scratch fixture.

make_fixture() is shared with oca_prod's automate/tests/site_export_parity.py (the C++ twin must write the same bytes).
"""

import datetime
import json
import os
import shutil
import tempfile
import unittest

from oca_cores import registry as R
from oca_cores import site_export as S

ET = S.ET
TODAY = '2026-12-04'
NOW = int(datetime.datetime(2026, 12, 4, 15, 0, 0, tzinfo=ET).timestamp())
LONG_REASON = ('Relative strength against a weak tape — daily trend bullish, RVOL 5.4, in its peak window, '
               'low collapse risk, tight spread.  ' + 'Buy on a pullback rather than chasing the close; ' * 8 +
               'stop under support \U0001F4C8.')


def _w(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'w', encoding='utf-8') as f:
        f.write(data if isinstance(data, str) else json.dumps(data) + '\n')


def _jl(path, rows):
    _w(path, ''.join(json.dumps(r) + '\n' for r in rows))


def _fill(t, coid, product, side, qty, price, purpose='entry', leg='b1', fee=0.5, plan=None, why=None):
    placed = {'time': t, 'event': 'placed', 'intent': {'product': product, 'leg': leg, 'side': side, 'order_type': 'LIMIT',
                                                       'base_size': qty, 'client_order_id': coid, 'limit_price': price,
                                                       'stop_price': None, 'purpose': purpose}, 'order_id': 'virtual-9'}
    if plan:
        placed['plan'] = plan
    if why:
        placed['why'] = why
    return [placed,
            {'time': t, 'event': 'status', 'client_order_id': coid, 'product': product, 'status': 'OPEN',
             'filled_qty': 0.0, 'filled_price': None, 'fee': 0.0},
            {'time': t, 'event': 'status', 'client_order_id': coid, 'product': product, 'status': 'FILLED',
             'filled_qty': qty, 'filled_price': price, 'fee': fee}]


def make_fixture(main):
    """A main root with the production core, two AI cores (one killed) and the owner's core."""
    shutil.rmtree(main, ignore_errors=True)
    os.makedirs(main)
    for name in ('claude_code_ai_trader', 'gemini_ai_trader', 'personal'):
        R.init(main, name, owner='owner1')
    for name, enabled in (('claude_code_ai_trader', True), ('gemini_ai_trader', True)):
        p = os.path.join(main, 'cores', name, 'core.json')
        with open(p) as f:
            m = json.load(f)
        m['agent'] = {'enabled': enabled, 'backend': 'claude_code', 'own_trades': True, 'every_min': 20}
        if name == 'claude_code_ai_trader':
            m['public_name'] = 'mako'           # its public code name (owner 12/09)
        _w(p, json.dumps(m, indent=2, sort_keys=True) + '\n')
    _w(os.path.join(main, 'cores', 'gemini_ai_trader', 'agent', 'KILL'), 'auto-kill\n')

    # production: CIP report + ledgers, an open position today
    book = os.path.join(main, 'trading', 'coinbase', 'virtual')
    rep = os.path.join(main, 'screeners', 'cip', 'trader')
    _w(os.path.join(rep, 'cip_trader.json'), {'mode': 'virtual', 'start_cash': 50000})
    _w(os.path.join(rep, 'cip_trader_days.csv'),
       'Day,Trades,Wins,Win_Rate,Net,Fees,Cumulative,Note\n2026-11-30,1,1,1.0,120.5,4.1,120.5,\n'
       '2026-12-02,1,0,0.0,-80.25,3.0,40.25,\n2026-12-04,1,0,,-5.0,1.0,35.25,\n')
    _w(os.path.join(rep, 'cip_trader_trades.csv'),
       'Day,Product,Entry,Exit_Mode,Result,Net,Net_Pct,Fees,Cost,Avg_Buy,Avg_Sell,Exits\n'
       '2026-11-30,ZEC-USD,scale_in,target1,Win,120.5,0.0241,4.1,5000,500.0,512.05,"T1, T2"\n'
       '2026-12-02,SKY-USD,full,target1,Loss,-80.25,-0.040125,3.0,2000,0.04,0.0384,"T1, stop"\n'
       '2026-12-04,CT-USD,scale_in,target1,Open,-5.0,-0.005,1.0,1000,0.125,,\n')
    _jl(os.path.join(book, '2026-11-30.jsonl'),
        [{'time': '2026-11-30T10:00:00', 'event': 'entry_mode', 'product': 'ZEC-USD', 'mode': 'scale_in',
          'reads': {'Day_Trade_Score': 61.0, 'Entry_Style': 'Scale in', 'Daily_Trend': 'Bullish', 'Intraday_Trend': 'Bullish',
                    'Collapse_Risk': 'Low'}}]
        + _fill('2026-11-30T10:01:00', 'oca1130ZECb1', 'ZEC-USD', 'BUY', 6.0, 500.0)
        + _fill('2026-11-30T10:20:00', 'oca1130ZECb2', 'ZEC-USD', 'BUY', 4.0, 500.0, leg='b2')
        + _fill('2026-11-30T12:00:00', 'oca1130ZECx1', 'ZEC-USD', 'SELL', 5.0, 510.0, purpose='exit', leg='x1')
        + _fill('2026-11-30T14:30:00', 'oca1130ZECx2', 'ZEC-USD', 'SELL', 5.0, 514.1, purpose='exit', leg='x2'))
    _jl(os.path.join(book, '2026-12-02.jsonl'),
        [{'time': '2026-12-02T09:00:00', 'event': 'entry_mode', 'product': 'SKY-USD', 'mode': 'full',
          'reads': {'Day_Trade_Score': 48.6, 'Entry_Style': 'Full size', 'Daily_Trend': 'Bearish'}}]
        + _fill('2026-12-02T09:05:00', 'oca1202SKYb1', 'SKY-USD', 'BUY', 50000.0, 0.04)
        + _fill('2026-12-02T11:45:00', 'oca1202SKYx1', 'SKY-USD', 'SELL', 50000.0, 0.0384, purpose='exit', leg='x1'))
    _jl(os.path.join(book, TODAY + '.jsonl'),
        [{'time': '2026-12-04T09:30:00', 'event': 'entry_mode', 'product': 'CT-USD', 'mode': 'scale_in',
          'reads': {'Day_Trade_Score': 55.5, 'Entry_Style': 'Scale in'},
          'levels': {'Stop_Exit': 0.118, 'Sell_Target_1': 0.131, 'Sell_Target_2': 0.131, 'Sell_Target_3': 0.137}}]
        + _fill('2026-12-04T09:31:00', 'oca1204CTb1', 'CT-USD', 'BUY', 8000.0, 0.125)
        + [{'time': '2026-12-04T14:59:00', 'event': 'stop_moved', 'product': 'CT-USD', 'stop_price': 0.125},
           {'time': '2026-12-04T14:59:00', 'event': 'cycle_ok'}])
    _w(os.path.join(book, 'account.json'),
       {'created': '2026-11-30T09:00:00', 'start_cash': 50000, 'cash': 50040.25 - 1000.0,
        'positions': {'CT-USD': 8000.0, 'ZEC-USD': 0.0, 'SKY-USD': 7e-12},
        'last': {'CT-USD': {'price': 0.1244, 'time': '2026-12-04 14:55:00'}}})

    # claude: one AI day trade, and a FAM hold book with a closed and an open plan
    croot = os.path.join(main, 'cores', 'claude_code_ai_trader')
    cbook, crep = os.path.join(croot, 'trading', 'coinbase', 'virtual'), os.path.join(croot, 'screeners', 'cip', 'trader')
    _w(os.path.join(crep, 'cip_trader.json'), {'mode': 'virtual'})
    _w(os.path.join(crep, 'cip_trader_days.csv'), 'Day,Trades,Wins,Win_Rate,Net,Fees,Cumulative,Note\n'
                                                  '2026-12-01,1,1,1.0,29.72,16.28,29.72,\n')
    _w(os.path.join(crep, 'cip_trader_trades.csv'),
       'Day,Product,Entry,Exit_Mode,Result,Net,Net_Pct,Fees,Cost,Avg_Buy,Avg_Sell,Exits\n'
       '2026-12-01,VVV-USD,full,target1,Win,29.72,0.018577541787297012,16.28,1599.98,25.5977,26.333634950000004,flatten\n')
    _jl(os.path.join(cbook, '2026-12-01.jsonl'),
        _fill('2026-12-01T17:30:00', 'oca1201VVVb1', 'VVV-USD', 'BUY', 62.505, 25.5977)
        + _fill('2026-12-01T23:55:00', 'oca1201VVVflv1', 'VVV-USD', 'SELL', 62.505, 26.333634950000004, purpose='flatten', leg='fl'))
    _w(os.path.join(cbook, 'account.json'), {'created': '2026-12-01T09:35:00', 'start_cash': 50000, 'cash': 50029.72,
                                            'positions': {'VVV-USD': 0.0}})
    adir = os.path.join(croot, 'agent', '2026-12-01')
    _w(os.path.join(adir, 'trade_plan_1720.json'), {'schema': 'trade_plan/1', 'entries': [
        {'product': 'VVV-USD', 'buy': 25.6, 'stop': 24.9, 'target': 26.9, 'reason': LONG_REASON}]})
    _jl(os.path.join(adir, 'decisions.jsonl'), [
        {'time': '2026-12-01T17:20:00', 'point': 'trade_plan', 'decision': 'trade_plan_1720.json', 'status': 'applied',
         'entries': [{'product': 'VVV-USD', 'reason': 'short copy'}], 'cost_usd': 0.25},
        {'time': '2026-12-01T18:20:00', 'point': 'trade_plan', 'decision': 'trade_plan_1820.json', 'status': 'error',
         'entries': [{'product': 'VVV-USD', 'reason': 'not applied'}], 'cost_usd': 0.1},
        {'time': '2026-12-01T12:20:00', 'point': 'hold_plan', 'model': 'fam', 'decision': 'hold_plan_fam_1220.json',
         'status': 'applied', 'holds': [{'product': 'NEAR-USD', 'dollars': 1000, 'stop': 2.65, 'target': 5.5,
                                         'reason': 'Model BUY 90, no warnings.'},
                                        {'product': 'INJ-USD', 'dollars': 600, 'stop': 4.8, 'target': 11,
                                         'reason': 'Model BUY 80.'}], 'cost_usd': 0.4},
        {'time': '2026-12-01T12:10:00', 'point': 'hold_plan', 'model': 'tam', 'status': 'applied', 'holds': [],
         'cost_usd': 0.3}])
    _jl(os.path.join(adir, 'costs.jsonl'), [
        {'time': '2026-12-01T17:20:00', 'point': 'trade_plan', 'cost_usd': 0.25},
        {'time': '2026-12-01T18:20:00', 'point': 'trade_plan', 'cost_usd': 0.1},
        {'time': '2026-12-01T12:20:00', 'point': 'hold_plan', 'cost_usd': 0.4},
        {'time': '2026-12-01T12:10:00', 'point': 'hold_plan', 'cost_usd': 0.3},
        {'time': '2026-12-01T13:10:00', 'point': 'hold_plan', 'cost_usd': 0.05}])     # unmatched: counts for CIP
    _jl(os.path.join(croot, 'agent', TODAY, 'decisions.jsonl'), [
        {'time': '2026-12-04T08:20:00', 'point': 'hold_plan', 'model': 'fam', 'status': 'applied',
         'holds': [{'product': 'NEAR-USD', 'stop': 2.8, 'target': 6.0, 'reason': 'raised stop'}], 'cost_usd': 0.2}])
    _jl(os.path.join(croot, 'agent', TODAY, 'costs.jsonl'), [
        {'time': '2026-12-04T08:20:00', 'point': 'hold_plan', 'cost_usd': 0.2}])
    fam = os.path.join(croot, 'trading', 'coinbase', 'virtual_fam')
    _w(os.path.join(fam, 'hold_book.json'), {
        'ai-fam-NEAR-USD-1': {'bought': 300.0, 'closed': None, 'cost': 900.0, 'fees': 5.4, 'held': 300.0,
                              'opened': '2026-12-01T12:20:22', 'proceeds': 0.0, 'product': 'NEAR-USD', 'sold': 0.0},
        'ai-fam-INJ-USD-1': {'bought': 100.0, 'closed': '2026-12-03T04:20:40', 'cost': 600.0, 'fees': 7.2, 'held': 0.0,
                             'opened': '2026-12-01T12:20:22', 'proceeds': 650.0, 'product': 'INJ-USD', 'sold': 100.0},
        'ai-fam-UNI-USD-1': {'bought': 0.0, 'closed': None, 'cost': 0.0, 'product': 'UNI-USD'}})
    _jl(os.path.join(fam, '2026-12-01.jsonl'),
        [{'time': '2026-12-01T12:20:00', 'event': 'hold_run', 'model': 'fam', 'cash': 25000}]
        + _fill('2026-12-01T12:20:22', 'oh-fam-NEAR-1', 'NEAR-USD', 'BUY', 300.0, 3.0, plan='ai-fam-NEAR-USD-1')
        + _fill('2026-12-01T12:20:22', 'oh-fam-INJ-1', 'INJ-USD', 'BUY', 100.0, 6.0, plan='ai-fam-INJ-USD-1')
        + [{'time': '2026-12-01T12:20:30', 'event': 'hold_ok', 'plans': 2, 'cash': 23487.4, 'value': 1500.0},
           {'time': '2026-12-01T16:20:30', 'event': 'hold_ok', 'plans': 2, 'cash': 23487.4, 'value': 1530.5}])
    _jl(os.path.join(fam, '2026-12-03.jsonl'),
        _fill('2026-12-03T04:20:40', 'oh-fam-INJ-2', 'INJ-USD', 'SELL', 100.0, 6.5, purpose='exit', leg='h2',
              plan='ai-fam-INJ-USD-1', why='the AI plan dropped the coin')
        + [{'time': '2026-12-03T04:20:45', 'event': 'hold_ok', 'plans': 1, 'cash': 24130.2, 'value': 870.0}])
    _jl(os.path.join(fam, TODAY + '.jsonl'),
        [{'time': '2026-12-04T12:20:30', 'event': 'hold_ok', 'plans': 1, 'cash': 24130.2, 'value': 960.0}])
    _w(os.path.join(fam, 'account.json'), {'created': '2026-12-01T12:20:00', 'start_cash': 25000, 'cash': 24130.2,
                                           'positions': {'NEAR-USD': 300.0, 'INJ-USD': 0.0},
                                           'last': {'NEAR-USD': {'price': 3.2, 'time': '2026-12-04 12:20:00'}}})

    # gemini: killed, an empty book; the owner: a book that must never show
    _w(os.path.join(main, 'cores', 'gemini_ai_trader', 'trading', 'coinbase', 'virtual', 'account.json'),
       {'created': '2026-12-01T09:35:00', 'start_cash': 50000, 'cash': 50000})
    _w(os.path.join(main, 'cores', 'personal', 'trading', 'coinbase', 'virtual', 'account.json'),
       {'created': '2026-12-01T09:35:00', 'start_cash': 50000, 'cash': 49000})
    return main


class SiteExportTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix='site_export_')
        self.main = make_fixture(os.path.join(self.dir, 'oca_data'))

    def tearDown(self):
        shutil.rmtree(self.dir, ignore_errors=True)

    def doc(self):
        return S.build(self.main, NOW)

    def test_shape_and_order(self):
        d = self.doc()
        self.assertEqual(d['schema'], 'ocacore-site/1')
        self.assertEqual(d['project'], 'oca')
        self.assertEqual(d['generated_epoch'], NOW)
        self.assertEqual(d['generated_utc'], '2026-12-04T20:00:00Z')
        # tam has no book in the fixture: left out; the owner never; one AI core only (owner 12/08), the gemini one left out
        self.assertEqual([c['key'] for c in d['cores']], ['cip_rules', 'cip_ai', 'fam_ai'])
        self.assertEqual([c['label'] for c in d['cores']], ['CIP Rule Based Trader', 'CIP AI Trader', 'FAM AI Trader'])
        # code names (core.json public_name): the AI core has one, the production core none in the fixture
        self.assertEqual([c.get('code_name') for c in d['cores']], [None, 'mako', 'mako'])
        self.assertNotIn('production', json.dumps(d).lower())
        self.assertNotIn('personal', json.dumps(d))
        for name in ('claude', 'gemini', 'anthropic'):
            self.assertNotIn(name, json.dumps(d).lower())
        self.assertNotIn(self.main, json.dumps(d))

    def test_code_name(self):
        p = os.path.join(self.main, 'cores', 'public', 'core.json')
        m = json.load(open(p)) if os.path.exists(p) else {}
        for v, want in (('reef', 'reef'), ('  reef  ', 'reef'), ('personal', None), ('claude_code_ai_trader', None),
                        ('a' * 25, None), ('<b>x</b>', None), ('', None), (7, None)):
            m['public_name'] = v
            _w(p, json.dumps(m) + '\n')
            self.assertEqual(self.doc()['cores'][0].get('code_name'), want, repr(v))

    def test_private_core_promoted(self):
        # the owner's core: hidden, also as production without a code name; shown as production under its code name only
        reg = R.load_registry(self.main)
        reg['production'] = 'personal'
        R.save_registry(self.main, reg)
        self.assertNotIn('personal', json.dumps(self.doc()))
        self.assertNotIn('cip_rules', [c['key'] for c in self.doc()['cores']])
        p = os.path.join(self.main, 'cores', 'personal', 'core.json')
        with open(p) as f:
            m = json.load(f)
        m['public_name'] = 'tshark'
        _w(p, json.dumps(m) + '\n')
        d = self.doc()
        self.assertEqual(d['cores'][0]['code_name'], 'tshark')
        self.assertNotIn('personal', json.dumps(d))

    def test_production_cip(self):
        c = self.doc()['cores'][0]
        self.assertEqual((c['mode'], c['kind'], c['status'], c['running']), ('virtual', 'rules', 'active', True))
        self.assertEqual(c['starting_cash'], 50000)
        # days: no 12/01 point of its own (carried), no today
        self.assertEqual([(x['date'], x['equity']) for x in c['days']],
                         [('2026-11-30', 50120.5), ('2026-12-01', 50120.5), ('2026-12-02', 50040.25), ('2026-12-03', 50040.25)])
        t = c['trades']
        self.assertEqual(len(t), 2)
        self.assertEqual(t[0], {'symbol': 'ZEC-USD', 'side': 'long', 'qty': 10.0, 'entry': 500.0, 'exit': 512.05,
                                'opened': '2026-11-30T10:01:00', 'closed': '2026-11-30T14:30:00', 'pnl': 120.5,
                                'pnl_pct': 2.41, 'reason': 'CIP scale in entry, day trade score 61, daily trend bullish, '
                                                           'intraday trend bullish, collapse risk low',
                                'exit_reason': 'target 1, target 2'})
        self.assertEqual(t[1]['exit_reason'], 'target 1, stop')
        p = c['positions']
        self.assertEqual(len(p), 1)     # SKY-USD dust is not a position
        self.assertEqual((p[0]['symbol'], p[0]['qty'], p[0]['entry'], p[0]['mark'], p[0]['stop'], p[0]['targets']),
                         ('CT-USD', 8000.0, 0.125, 0.1244, 0.125, [0.131, 0.137]))
        self.assertEqual(p[0]['unrealized'], -4.8)
        s = c['score']
        self.assertEqual((s['equity'], s['pnl'], s['unrealized'], s['realized']), (50035.45, 35.45, -4.8, 40.25))
        self.assertEqual((s['wins'], s['losses'], s['closes'], s['entries'], s['win_rate']), (1, 1, 2, 3, 50.0))
        self.assertEqual((s['today_pnl'], s['max_drawdown'], s['fees']), (-4.8, 85.05, 8.1))
        self.assertNotIn('ai_cost', s)

    def test_ai_cip_reason_and_cost(self):
        c = self.doc()['cores'][1]
        t = c['trades'][0]
        self.assertLessEqual(len(t['reason']), 300)
        self.assertTrue(t['reason'].startswith('Relative strength against a weak tape —'))
        self.assertTrue(t['reason'].endswith('...'))
        self.assertEqual(t['exit_reason'], '23:55 flatten')
        self.assertEqual((t['opened'], t['closed']), ('2026-12-01T17:30:00', '2026-12-01T23:55:00'))
        # trade_plan runs (applied or not) + the unmatched hold_plan run
        self.assertEqual(c['score']['ai_cost'], 0.4)
        self.assertEqual(c['score']['net_after_ai'], round(29.72 - 0.4, 2))

    def test_killed_core(self):
        # the first AI entry's core is the one published AI core: here the killed gemini core, so claude's is left out
        _w(os.path.join(self.main, 'etc', 'ocacore_site.json'), {'cores': [
            {'key': 'cip_gemini_ai', 'core': 'gemini_ai_trader', 'book': 'cip', 'label': 'CIP Gemini AI trader', 'kind': 'ai',
             'description': 'Gemini plans its own day trades (gemini-3.8-flash).'},
            {'key': 'cip_claude_code_ai', 'core': 'claude_code_ai_trader', 'book': 'cip', 'label': 'CIP Claude AI trader', 'kind': 'ai'}]})
        d = self.doc()
        self.assertEqual(len(d['cores']), 1)
        c = d['cores'][0]
        self.assertEqual((c['key'], c['label'], c['description']), ('cip_ai', 'CIP AI trader', 'AI plans its own day trades (AI).'))
        self.assertEqual((c['status'], c['running']), ('stopped', False))

    def test_scrub_ai(self):
        self.assertEqual(S.scrub_ai_text('Claude Code AI picked; claude-sonnet-5-5 and GPT-5.1 agree, Gemini 3.8 too'),
                         'AI picked; AI and AI agree, AI too')
        self.assertEqual(S.scrub_ai_text('Definitive opusX Magnum'), 'Definitive opusX Magnum')
        self.assertEqual([S.scrub_ai_key(k) for k in ('cip_claude_code_ai', 'tam_claude_code_ai', 'cip_gemini_ai', 'cip_prod')],
                         ['cip_ai', 'tam_ai', 'cip_ai', 'cip_prod'])

    def test_fam_hold(self):
        c = self.doc()['cores'][2]
        self.assertEqual(c['link'], '/crypto/fam/')
        self.assertEqual([(x['date'], x['equity']) for x in c['days']],
                         [('2026-12-01', 25017.9), ('2026-12-02', 25017.9), ('2026-12-03', 25000.2)])
        self.assertEqual(c['days'][0]['trades'], 2)
        t = c['trades']
        self.assertEqual(len(t), 1)
        self.assertEqual((t[0]['symbol'], t[0]['pnl'], t[0]['pnl_pct'], t[0]['exit'], t[0]['exit_reason'], t[0]['reason']),
                         ('INJ-USD', 42.8, 7.13, 6.5, 'the AI plan dropped the coin', 'Model BUY 80.'))
        p = c['positions']
        self.assertEqual((p[0]['symbol'], p[0]['entry'], p[0]['mark'], p[0]['stop'], p[0]['targets'], p[0]['unrealized']),
                         ('NEAR-USD', 3.0, 3.2, 2.8, [6.0], 60.0))
        s = c['score']
        self.assertEqual((s['equity'], s['entries'], s['ai_cost']), (25090.2, 2, 0.6))

    def test_private_core_and_config(self):
        _w(os.path.join(self.main, 'etc', 'ocacore_site.json'), {'cores': [
            {'key': 'mine', 'core': 'personal', 'book': 'cip', 'label': 'personal'},
            {'key': 'Bad Key', 'core': 'claude_code_ai_trader', 'book': 'cip', 'label': 'x'},
            {'key': 'prod', 'core': '@production', 'book': 'cip', 'label': 'Production', 'kind': 'rules'}]})
        d = self.doc()
        self.assertEqual([c['key'] for c in d['cores']], ['prod'])
        self.assertEqual(d['cores'][0]['link'], '/crypto/')

    def test_write_atomic(self):
        d = self.doc()
        path = S.write(self.main, d)
        self.assertEqual(path, os.path.join(self.main, 'ocacore', 'oca_cores.json'))
        with open(path) as f:
            self.assertEqual(json.load(f), d)
        self.assertFalse(os.path.exists(path + '.tmp'))


if __name__ == '__main__':
    unittest.main()
