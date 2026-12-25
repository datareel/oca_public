# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The AI agent cores (owner 11/23-25; OSA's ai_trader framework carried over: claude_code_docs
OCA_AI_TRADER_HANDOFF_20261125.md; oca_prod cpp/oca_cores/agent.h's twin). Off by default. A dev core in virtual mode
whose core.json has an "agent" block runs one of two decision points:

    pick_review  (a review core) after each CIP run: the agent may only drop picks (keep / drop with reasons); the
                 core's trader skips a dropped coin for 90 minutes (decision_drops)
    trade_plan   (an ai_trader core, "own_trades": true) every every_min inside the windows: the agent places its own
                 trades, up to 5 {product, buy, stop, target, reason} with stop < buy < target; a bad entry is left
                 out with a note and the rest stands; the newest valid plan of the day applies all day. The core's
                 trader trades only these (plan_rows), sized by its own risk settings; with the agent off or killed it
                 trades nothing new and never falls back to the CIP list
    nightly_tune (an ai_trader core, 11/25) after the flatten, once a day (oca_run.sh flatten, --due), outside the
                 windows: setting proposals, applied to the core's own virtual settings only with
                 etc/agent_self_tune.on, only SELF_TUNE_RANGES' settings inside their ranges (self_tune)

11/25 (OSA 1ea5fa2 / da88a38; oca_prod agent.h): trade_plan and nightly_tune also read inputs/feedback.json (the
core's report card after its AI cost), inputs/agent_lessons.jsonl (the lessons every AI core shared,
var/oca_agent_learning/lessons.jsonl) and inputs/news_by_product.json (the news database per context coin); their
decisions may add up to 5 lessons, shared with every AI core. A core's etc/today_list.json names a list of coins
(today_list) that comes first in a trade_plan context and may be planned.

The agent block (core.json "agent"; registry.py checks it):
    enabled (false) own_trades (false) live_ok (false: only the owner sets it)
    backend  claude_code (the logged-in `claude -p`: no key) | api (one Messages API request) | command (another
             AI's CLI: "command" an argv with {prompt} {context_file} {decision_file} {folder}, no shell; "reply"
             file | stdout)
    auth     api_key (default: key_env, default ANTHROPIC_API_KEY, from the environment or the oca_keys store; no key
             file) | cli (the tool's own login, no key); the api backend always needs a key
    model, timeout_sec (300), windows [["HH:MM", "HH:MM"], ...] (US Eastern, start included, end excluded; none =
    any time), every_min (10), max_cost_usd_per_day, kill_if_net_negative_days, price_usd_per_mtok {"in", "out"}

Before any agent call: the kill switch (cores/<core>/agent/KILL), the windows and the day's cost cap. Each run's cost
(Claude Code's total_cost_usd, the api backend's tokens at price_usd_per_mtok, a command's JSON total_cost_usd) goes
into agent/<day>/costs.jsonl; the nightly core scoreboard nets it from the P&L. The judgment inputs are copied into
agent/<day>/inputs/ before each trade_plan (the api backend appends them to its request). Files: the context, the
decision, runs.log, decisions.jsonl, costs.jsonl in cores/<core>/agent/<day>/. Never writes or logs a key.
Rules-based research, not financial advice.

11/27 (the owner: the agents develop their own trading plans, risk strategies and caps; oca_prod d4c1a69, effd035,
c402dfa): a window may carry its own interval, ["HH:MM", "HH:MM", every_min]; --due allows DUE_SLACK_SEC of timer
drift. With etc/agent_policy.on the core's agent keeps its own policy (agent/policy.json: plan, risk_strategy,
stop_method, caps, a dated history): every trade_plan and nightly_tune reads it and may revise it ("policy" in the
decision), the trader enforces its caps as the core's only trade limits (oca_trader/trader.py _apply_agent_policy), a
plan entry may name its own "dollars", the policy prompts (trade_plan_policy.md, nightly_tune_policy.md) carry no
preset strategy, and every closed trade is written once into the shared lessons as an outcome (record_outcomes). A
trade plan's "settings" go through the self-tune at once; etc/agent_self_tune_any.on lets them change any setting of
the files (never live_ or secret-like keys, nor the simulated account, fees or fills), each value checked by the
trader's own settings load first (trader_refuses). hold_plan --model tam|fam (a policy core's TAM / FAM agent):
the AI names its own holds {product, dollars, stop, target} under its hold policy (agent/policy_<model>.json); the
plans go to the core's screeners/<model>/reports/<model>_plans.json for its hold trader (ai_dollars).
"""

from __future__ import annotations

import csv
import datetime
import io
import json
import math
import os
import re
import shutil
import signal
import subprocess

import calendar
import time
from zoneinfo import ZoneInfo

from . import registry as R

POINTS = ('pick_review', 'trade_plan', 'nightly_tune', 'hold_plan')
SCHEMAS = {'pick_review': 'pick_review/1', 'trade_plan': 'trade_plan/1', 'nightly_tune': 'nightly_tune/1',
           'hold_plan': 'hold_plan/1'}
# the market data pass that runs the agent comes every 5 minutes, a few seconds early or late: a run this close to its
# interval is due (otherwise a 5 minute interval runs every 10)
DUE_SLACK_SEC = 60
# the caps the trader enforces for a policy core, every one optional (a missing cap: no limit but the account's cash)
POLICY_CAPS = ('max_position_dollars', 'max_risk_per_trade', 'max_open_positions', 'max_daily_loss',
               'max_trades_per_day', 'max_losses_per_day', 'max_total_exposure')
POLICY_WHOLE = ('max_open_positions', 'max_trades_per_day', 'max_losses_per_day')
POLICY_TEXT = ('trading_plan', 'risk_strategy', 'stop_method', 'exit_method', 'sizing_method')
HOLD_PLAN_MAX = 10
# a setting the any-mode never changes: the simulated account, fees and fills (with live_ and virtual_ / hold_ keys)
SIM_KEYS = ('paper_cash', 'goal_base_capital', 'maker_fee_pct', 'taker_fee_pct', 'slippage_pct', 'futures_fee_pct',
            'min_order_dollars', 'max_api_errors', 'peak_overlays')
LESSONS_MAX = 5
# guarded self-tuning (11/25): the settings a nightly review may change and their ranges (agent.h SELF_TUNE_RANGES)
SELF_TUNE_RANGES = (('max_risk_per_trade', (25, 100)), ('max_open_positions', (1, 4)), ('goal_trades_per_day', (1, 8)),
                    ('max_position_dollars', (500, 6000)), ('min_day_trade_score', (0, 90)),
                    ('max_spread_pct', (0.2, 1.0)), ('min_depth_usd', (10000, 100000)))
SELF_TUNE_WHOLE = ('max_open_positions', 'goal_trades_per_day', 'min_depth_usd')
TRADE_PLAN_MAX = 5
PRODUCT_RE = re.compile(r'^[A-Z0-9]{1,15}-(USD|USDC)$')
PICK_KEYS = ('Product', 'Day_Trade_Score', 'Collapse_Risk', 'Entry_Style', 'Buy_Start', 'Stop_Exit', 'Sell_Target_1',
             'Reward_Risk', 'Warnings', 'Entry_Window', 'Peak_State', 'Change_24h', 'RVOL', 'Spread_Pct')
TEXT_KEYS = ('Product', 'Collapse_Risk', 'Entry_Style', 'Warnings', 'Entry_Window', 'Peak_State')
CANDIDATE_KEYS = ('Product', 'CIP_Score', 'Direction', 'Close', 'Change_1h', 'Change_24h', 'RVOL', 'ATR_Pct', 'RSI_14',
                  'Daily_Trend', 'Entry', 'Stop', 'Target_1')
CANDIDATE_TEXT = ('Product', 'Direction', 'Daily_Trend')
LIMIT_KEYS = ('max_risk_per_trade', 'max_position_dollars', 'max_open_positions', 'max_daily_loss')
FRESH_MIN = 90                # a pick_review decision older than this (its file time) is not applied
DEFAULT_API_MODEL = 'claude-opus-5-5'     # the api backend's model when core.json names none
KEY_FILE = '~/.config/oca/anthropic_api_key'
DEFAULTS = {'enabled': False, 'own_trades': False, 'live_ok': False, 'backend': 'claude_code', 'auth': 'api_key',
            'model': '', 'timeout_sec': 300, 'windows': [], 'every_min': 10, 'max_cost_usd_per_day': None,
            'kill_if_net_negative_days': None, 'price_usd_per_mtok': None, 'command': [], 'reply': 'file',
            'key_env': 'ANTHROPIC_API_KEY', 'key_file': KEY_FILE,
            'event_crypto_only': False,   # 12/08: an OSA bus wake runs the model only when an event touches crypto
            'web_search': False}          # 12/21 (owner: "out of the box thinking"): the claude_code run may use WebSearch
PLACEHOLDERS = ('{prompt}', '{context_file}', '{decision_file}', '{folder}')


def prompts_dir():
    return os.environ.get('OCA_AGENT_PROMPTS') or os.path.join(os.path.dirname(os.path.abspath(__file__)), 'prompts')


def agent_config(m: dict) -> dict:
    """The core's agent settings over the defaults (off unless "enabled": true)."""
    cfg = dict(DEFAULTS)
    cfg.update(m.get('agent') or {})
    cfg['enabled'] = cfg.get('enabled') is True
    cfg['own_trades'] = cfg.get('own_trades') is True
    cfg['event_crypto_only'] = cfg.get('event_crypto_only') is True
    cfg['web_search'] = cfg.get('web_search') is True
    return cfg


def _hhmm_ok(x) -> bool:
    return isinstance(x, str) and len(x) == 5 and x[2] == ':' and x[:2].isdigit() and x[3:].isdigit()


def good_windows(cfg: dict) -> list:
    """The windows that parse: [start, end, every_min] (every_min 0: the core's every_min). 11/27: a window may carry
    its own interval, ["HH:MM", "HH:MM", every_min]."""
    out = []
    for w in cfg.get('windows') or []:
        if not isinstance(w, list) or len(w) not in (2, 3) or not _hhmm_ok(w[0]) or not _hhmm_ok(w[1]):
            continue
        if len(w) == 3 and not (isinstance(w[2], int) and not isinstance(w[2], bool) and w[2] > 0):
            continue
        out.append((w[0], w[1], w[2] if len(w) == 3 else 0))
    return out


def every_at(cfg: dict, hhmm: str) -> int:
    """The interval at the US Eastern HH:MM: the first window holding it that has its own, else every_min (10)."""
    for a, b, e in good_windows(cfg):
        if a <= hhmm < b and e > 0:
            return e
    every = cfg.get('every_min')
    return every if isinstance(every, int) and not isinstance(every, bool) and every > 0 else 10


def outside_windows(cfg: dict, hhmm: str) -> str:
    """'' when the agent may run at the US Eastern HH:MM, else why not: windows [["HH:MM", "HH:MM"(, every_min)],
    ...], start included, end excluded; none = any time (OSA's agent.outside_windows)."""
    good = [(a, b) for a, b, _ in good_windows(cfg)]
    if not good or any(a <= hhmm < b for a, b in good):
        return ''
    return 'outside the agent windows (%s) at %s' % (', '.join('%s-%s' % (a, b) for a, b in good), hhmm)


def folder(root, day: str) -> str:
    return os.path.join(root, 'agent', day)


def kill_path(root) -> str:
    return os.path.join(root, 'agent', 'KILL')


def policy_on(root) -> bool:
    """An AI policy core (11/27): its agent keeps its own policy (agent/policy.json), see the module text."""
    return os.path.exists(os.path.join(root, 'etc', 'agent_policy.on'))


def killed(root) -> str:
    """'' unless cores/<core>/agent/KILL exists, else why (its first line, or 'agent/KILL')."""
    p = kill_path(root)
    if not os.path.exists(p):
        return ''
    try:
        lines = open(p, encoding='utf-8', errors='replace').read().strip().splitlines()
    except OSError:
        lines = []
    return 'killed: %s' % (lines[0][:200] if lines and lines[0].strip() else 'agent/KILL')


def _num(v):
    if isinstance(v, bool):
        return None
    try:
        x = float(v)
    except (TypeError, ValueError):
        return None
    return x if x == x else None


def cost_today(fold) -> float:
    total = 0.0
    try:
        lines = open(os.path.join(fold, 'costs.jsonl'), encoding='utf-8').read().splitlines()
    except OSError:
        return 0.0
    for line in lines:
        try:
            v = json.loads(line).get('cost_usd')
        except (ValueError, AttributeError):
            continue
        if isinstance(v, (int, float)) and not isinstance(v, bool):
            total += float(v)
    return total


def cost_cap(cfg: dict, fold) -> str:
    cap = cfg.get('max_cost_usd_per_day')
    if isinstance(cap, bool) or not isinstance(cap, (int, float)) or cap <= 0:
        return ''
    spent = cost_today(fold)
    return 'daily AI cost cap $%g reached ($%.2f today)' % (cap, spent) if spent >= cap else ''


def record_cost(fold, point: str, out: dict, time_text: str) -> None:
    if out.get('cost_usd') is None:
        return
    os.makedirs(fold, exist_ok=True)
    with open(os.path.join(fold, 'costs.jsonl'), 'a') as f:
        f.write(_compact({'time': time_text, 'point': point, 'backend': out.get('backend'),     # C++'s bytes
                          'cost_usd': out['cost_usd']}) + '\n')


def stdout_cost(text):
    """A CLI's JSON stdout total_cost_usd (Claude Code: API-equivalent dollars), else None."""
    try:
        doc = json.loads(text or '')
    except ValueError:
        return None
    v = doc.get('total_cost_usd') if isinstance(doc, dict) else None
    return float(v) if isinstance(v, (int, float)) and not isinstance(v, bool) else None


def api_key(cfg: dict, env=None) -> str:
    """The key_env variable (default ANTHROPIC_API_KEY) from the environment, else OCA's encrypted key store
    (oca_keys set anthropic; oca_keys.key_source); raises otherwise. Never logged. No plain key file (12/10/2026 key
    setup, the same as OOA's and OSA's): a core.json key_file is ignored. A given env dict is the only source."""
    from oca_keys import key_source
    key_env = cfg.get('key_env') or 'ANTHROPIC_API_KEY'
    key = ((env.get(key_env) or '') if env is not None else key_source.secret(key_env)[0]).strip()
    if key:
        return key
    rf = key_source.record_for(key_env)
    raise RuntimeError('no API key: set %s, or store it: oca_keys set %s (no plain key file)' % (key_env, rf[0] if rf else key_env))


def decision_text(text: str) -> str:
    text = (text or '').strip()
    if text.startswith('```'):
        text = text.strip('`').split('\n', 1)[-1].rsplit('```', 1)[0]
    return text


def inputs_text(cpath) -> str:
    """The judgment inputs next to the context (inputs/, name order, not empty ones), for the api backend."""
    d = os.path.join(os.path.dirname(cpath), 'inputs')
    if not os.path.isdir(d):
        return ''
    out = ''
    for n in sorted(os.listdir(d)):
        p = os.path.join(d, n)
        if os.path.isfile(p):
            text = open(p, encoding='utf-8', errors='replace').read()
            if text.strip():
                out += '\n\nInput inputs/%s:\n%s' % (n, text)
    return out


def _write_decision(dpath, doc):
    with open(dpath, 'w') as f:
        f.write(json.dumps(doc, indent=1) + '\n')


def run_api(cfg, prompt, cpath, dpath) -> dict:
    """One Messages API request (the prompt as the system prompt, the context and the inputs as the user message)."""
    import anthropic                    # only when the api backend is used
    client = anthropic.Anthropic(api_key=api_key(cfg), timeout=float(cfg['timeout_sec']))
    msg = client.messages.create(
        model=cfg.get('model') or DEFAULT_API_MODEL, max_tokens=16000, system=prompt,
        messages=[{'role': 'user', 'content': 'Context (JSON):\n' + open(cpath, encoding='utf-8').read()
                   + inputs_text(cpath) + '\n\nAnswer with the decision JSON only.'}])
    if msg.stop_reason == 'refusal':
        return {'backend': 'api', 'ok': False, 'why': 'refused'}
    out = {'backend': 'api'}
    price = cfg.get('price_usd_per_mtok')
    usage = getattr(msg, 'usage', None)
    if isinstance(price, dict) and usage is not None:
        try:
            pin, pout = float(price['in']), float(price['out'])

            def n(k):
                v = getattr(usage, k, None)
                return v if isinstance(v, int) and not isinstance(v, bool) else 0
            out['cost_usd'] = round((n('input_tokens') * pin + n('cache_read_input_tokens') * pin / 10 +
                                     n('cache_creation_input_tokens') * pin * 2 + n('output_tokens') * pout) / 1e6, 6)
        except (KeyError, TypeError, ValueError):
            pass
    try:
        doc = json.loads(decision_text(''.join(b.text for b in msg.content if getattr(b, 'type', '') == 'text')))
    except ValueError as error:
        out.update(ok=False, why='not JSON: %s' % error)
        return out
    _write_decision(dpath, doc)
    out['ok'] = True
    return out


def claude_argv(cfg, prompt, folder_abs, context_name, decision_name, claude=None):
    claude = claude or os.environ.get('OCA_AGENT_CLAUDE') or 'claude'          # tests: a stand-in for claude
    argv = [claude, '-p', '%s\n\nThe context file is %s/%s. Write your decision as JSON to %s/%s and nothing else.'
            % (prompt, folder_abs, context_name, folder_abs, decision_name),
            '--output-format', 'json', '--strict-mcp-config',
            '--allowedTools', 'Read(/%s/**)' % folder_abs, 'Edit(/%s/%s)' % (folder_abs, decision_name),
            'Write(/%s/%s)' % (folder_abs, decision_name)]
    if cfg.get('web_search') is True:           # 12/21: the owner's switch (core.json agent.web_search)
        argv.append('WebSearch')
    argv += ['--disallowedTools', 'Bash', 'WebFetch', 'NotebookEdit']
    if cfg.get('web_search') is not True:
        argv.append('WebSearch')
    if cfg.get('model'):
        argv += ['--model', cfg['model']]
    return argv


def command_argv(cfg, prompt, folder_abs, context_name, decision_name):
    ctx, dec = '%s/%s' % (folder_abs, context_name), '%s/%s' % (folder_abs, decision_name)
    if cfg.get('reply', 'file') == 'stdout':
        full = '%s\n\nThe context file is %s. Answer with the decision JSON only, on standard output.' % (prompt, ctx)
    else:
        full = '%s\n\nThe context file is %s. Write your decision as JSON to %s and nothing else.' % (prompt, ctx, dec)
    values = dict(zip(PLACEHOLDERS, (full, ctx, dec, folder_abs)))
    out = []
    for a in cfg.get('command') or []:
        for k, v in values.items():
            a = a.replace(k, v)
        out.append(a)
    if not out:
        raise RuntimeError('the command backend needs "command" (its argv) in the core\'s agent config')
    return out


def _run_child(argv, cwd, timeout, env=None):
    p = subprocess.Popen(argv, cwd=cwd, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                         start_new_session=True, env=env)
    try:
        out, err = p.communicate(timeout=timeout)
    except subprocess.TimeoutExpired:
        os.killpg(p.pid, signal.SIGKILL)
        p.communicate()
        return None, '', ''
    return p.returncode, out.decode('utf-8', 'replace'), err.decode('utf-8', 'replace')


def run_cli(cfg, prompt, cpath, dpath, rec_time) -> dict:
    """The claude_code and command backends: a child with an argv (no shell), a time limit, runs.log."""
    d = os.path.dirname(os.path.abspath(cpath))
    backend = cfg['backend']
    env = None
    if backend == 'command':
        argv = command_argv(cfg, prompt, d, os.path.basename(cpath), os.path.basename(dpath))
        if cfg.get('auth', 'api_key') == 'api_key':      # the key goes to the command in key_env only
            env = dict(os.environ)
            env[cfg.get('key_env') or 'ANTHROPIC_API_KEY'] = api_key(cfg)
    else:
        argv = claude_argv(cfg, prompt, d, os.path.basename(cpath), os.path.basename(dpath))
    rc, out, err = _run_child(argv, d, cfg['timeout_sec'], env)
    if rc is None:
        return {'backend': backend, 'ok': False, 'why': 'timed out after %ss' % cfg['timeout_sec']}
    with open(os.path.join(d, 'runs.log'), 'a') as f:
        f.write(json.dumps({'time': rec_time, 'rc': rc, 'context': os.path.basename(cpath), 'stdout': out[-4000:],
                            'stderr': err[-2000:]}) + '\n')
    res = {'backend': backend, 'ok': rc == 0, 'rc': rc}
    if rc == 0 and backend == 'command' and cfg.get('reply', 'file') == 'stdout':
        try:
            _write_decision(dpath, json.loads(decision_text(out)))
        except ValueError as error:
            res.update(ok=False, why='not JSON: %s' % error)
        return res
    cost = stdout_cost(out)
    if cost is not None:
        res['cost_usd'] = cost
    return res


def _csv(path) -> list:
    try:
        with open(path, newline='') as f:
            return list(csv.DictReader(f))
    except OSError:
        return []


def _pick(rows, keys, text_keys, limit=None) -> list:
    out = []
    for r in rows[:limit] if limit else rows:
        p = {}
        for k in keys:
            v = r.get(k)
            n = _num(v) if k not in text_keys else None
            p[k] = n if n is not None else (v or None)
        if p.get('Product'):
            out.append(p)
    return out


def picks(root) -> list:
    return _pick(_csv(os.path.join(root, 'screeners', 'cip', 'reports', 'cip_daytrade_top10.csv')), PICK_KEYS, TEXT_KEYS)


def candidates(root) -> list:
    return _pick(_csv(os.path.join(root, 'screeners', 'cip', 'reports', 'cip_candidates.csv')), CANDIDATE_KEYS,
                 CANDIDATE_TEXT, 20)


def _load(path):
    try:
        with open(path, encoding='utf-8') as f:
            return json.load(f)
    except (OSError, ValueError):
        return None


def limits(root) -> dict:
    """The core's own risk settings the trader sizes with (trading/trade_settings.json, None when unset)."""
    s = _load(os.path.join(root, 'trading', 'trade_settings.json'))
    s = s if isinstance(s, dict) else {}
    return dict({k: s.get(k) for k in LIMIT_KEYS}, trade_plan_max=TRADE_PLAN_MAX)


def context(point, root, main, now: datetime.datetime) -> dict:
    """The context of a decision point for a core at `now` (US Eastern, naive)."""
    reg = _load(os.path.join(main, 'var', 'oca_market', 'regime.json')) or {}
    brk = _load(os.path.join(main, 'var', 'oca_news', 'breaking.json')) or {}
    days = _csv(os.path.join(root, 'screeners', 'cip', 'trader', 'cip_trader_days.csv'))
    today = days[-1] if days and days[-1].get('Day') == now.date().isoformat() else None
    out = {'point': point, 'day': now.date().isoformat(), 'time': now.replace(microsecond=0).isoformat(),
           'picks': picks(root)}
    if point == 'trade_plan':
        out['candidates'] = candidates(root)
        out['limits'] = limits(root)
    out.update(regime={k: reg.get(k) for k in ('state', 'drawdown_pct', 'cycle_drawdown_pct', 'fear_greed',
                                                 'btc_change_24h', 'btc_change_7d', 'days_to_halving', 'narrative')},
               breaking=[{k: i.get(k) for k in ('time', 'title', 'tone', 'products', 'market_wide')}
                         for i in (brk.get('items') or [])[-15:] if isinstance(i, dict)],
               trader_today={k: today.get(k) for k in ('Trades', 'Wins', 'Net', 'Fees', 'Cumulative')} if today else None)
    return out


def _tail_lines(path, n) -> str:
    try:
        lines = open(path, encoding='utf-8', errors='replace').read().splitlines()
    except OSError:
        return ''
    return ''.join(x + '\n' for x in lines[-n:])


def own_learning(main, core: str, n: int) -> str:
    """12/21: the core's own learning database: its own lines of the shared learning file, the newest n."""
    want = '"core":"%s"' % core
    keep = [x for x in _read(lessons_path(main)).split('\n') if want in x]
    return ''.join(x + '\n' for x in keep[-n:]) if n else ''


def books_scoreboard(main) -> str:
    """12/21 (owner: "Really need the AI trader to do some out of the box thinking"): what every OCA book has earned
    (var/oca_scoreboard/books.json, the nightly scoreboard) and every core's winter book per setup (closed trades)."""
    out = {}
    try:
        out['books'] = json.loads(_read(os.path.join(main, 'var', 'oca_scoreboard', 'books.json')))
    except ValueError:
        pass
    w = {}
    roots = [('public', main)]
    cdir = os.path.join(main, 'cores')
    if os.path.isdir(cdir):
        try:
            for e in os.scandir(cdir):
                if e.is_dir():
                    roots.append((e.name, e.path))
        except OSError:
            pass
    for name, r in roots:
        d = os.path.join(r, 'trading', 'coinbase', 'virtual_winter')
        if not os.path.isdir(d):
            continue
        files = sorted(os.path.join(d, n) for n in os.listdir(d) if len(n) == 16 and n[10:] == '.jsonl')
        setups = {}
        for f in files:
            for line in _read(f).split('\n'):
                try:
                    e = json.loads(line)
                except ValueError:
                    continue
                if not isinstance(e, dict) or e.get('event', '') != 'closed' or \
                        not isinstance(e.get('net'), (int, float)) or isinstance(e.get('net'), bool):
                    continue
                k = e['setup'] if isinstance(e.get('setup'), str) else '?'
                x = setups.setdefault(k, {'trades': 0, 'won': 0, 'net': 0.0, 'first': f[-16:-6]})
                net = float(e['net'])
                x['trades'] += 1
                if net > 0:
                    x['won'] += 1
                x['net'] = _round2(x['net'] + net)
        if setups:
            w[name] = setups
    out['winter_by_setup'] = w
    out['note'] = ('books: each core\'s books since it started, marked to market, net of fees (virtual = CIP day trader, '
                   'virtual_futures = shorts, virtual_tam / virtual_fam = hold traders); winter_by_setup: each core\'s '
                   'perps book per setup (trend_short, flush_long, funding_short, ai_short), closed trades net of fees')
    return _dump1(out)


def _et_text_to_utc_text(at: str) -> str:
    """A plan time (US Eastern "YYYY-MM-DDTHH:MM:SS") as UTC "YYYY-MM-DDTHH:MM:SSZ" (the C++ twin's offset search:
    +4 h then +5 h, the first that reads back as the same Eastern clock time); '' when unreadable."""
    m = re.match(r'^(\d+)-(\d+)-(\d+)T(\d+):(\d+):(\d+)', at or '')
    if not m:
        return ''
    y, mo, d, h, mi, se = (int(x) for x in m.groups())
    try:
        local = calendar.timegm((y, mo, d, h, mi, se))
    except (ValueError, OverflowError):
        return ''
    utc = local
    for off in (4, 5):
        t = local + off * 3600
        et = datetime.datetime.fromtimestamp(t, ZoneInfo('America/New_York'))
        if et.hour * 60 + et.minute == h * 60 + mi:
            utc = t
            break
    return datetime.datetime.fromtimestamp(utc, datetime.timezone.utc).strftime('%Y-%m-%dT%H:%M:%SZ')


def entry_levels_review(root, main, day: str) -> str:
    """12/21: what the levels of the core's own entries did after it named them (today's and yesterday's plans, the
    newest 40 distinct product/side/level): reached or not, the first of target and stop after the touch, and the
    price now, from the 5 minute candles (var/oca_market/candles/FIVE_MINUTE/<UTC day>/<product>.jsonl)."""
    try:
        d0 = datetime.date.fromisoformat(day[:10])
    except ValueError:
        d0 = datetime.date(1970, 1, 1)
    lv, order = {}, []
    for dd in (d0 - datetime.timedelta(days=1), d0):
        for line in _read(os.path.join(folder(root, dd.isoformat()), 'decisions.jsonl')).split('\n'):
            try:
                r = json.loads(line)
            except ValueError:
                continue
            if not isinstance(r, dict) or r.get('point', '') != 'trade_plan' or not isinstance(r.get('entries'), list):
                continue
            for e in r['entries']:
                if not isinstance(e, dict) or not isinstance(e.get('product'), str):
                    continue
                side = e['side'] if isinstance(e.get('side'), str) else 'long'
                lk = 'sell' if side == 'short' else 'buy'
                if not all(isinstance(e.get(k), (int, float)) and not isinstance(e.get(k), bool) for k in (lk, 'stop', 'target')):
                    continue
                level = float(e[lk])
                key = '%s|%s|%s' % (e['product'], side, '%.8g' % level)
                if key not in lv:
                    lv[key] = {'product': e['product'], 'side': side, 'level': level, 'stop': float(e['stop']),
                               'target': float(e['target']), 'at': r['time'] if isinstance(r.get('time'), str) else '',
                               'named': 1}
                    order.append(key)
                else:
                    lv[key]['named'] += 1
    order = order[-40:]
    bars = {}

    def bars_of(prod):
        if prod in bars:
            return bars[prod]
        v = []
        for dd in (d0 - datetime.timedelta(days=1), d0, d0 + datetime.timedelta(days=1)):
            p = os.path.join(main, 'var', 'oca_market', 'candles', 'FIVE_MINUTE', dd.isoformat(), prod + '.jsonl')
            for line in _read(p).split('\n'):
                try:
                    b = json.loads(line)
                except ValueError:
                    continue
                if isinstance(b, dict) and isinstance(b.get('start'), str):
                    v.append(b)
        v.sort(key=lambda b: b['start'])
        bars[prod] = v
        return v

    def num(b, k, dflt):
        x = b.get(k, dflt)
        return float(x) if isinstance(x, (int, float)) and not isinstance(x, bool) else dflt

    out = []
    for k in order:
        l = lv[k]
        from_utc = _et_text_to_utc_text(l['at'])
        sh = l['side'] == 'short'
        touched, first = '', ''
        best, last = (-1e300 if sh else 1e300), 0.0
        for b in bars_of(l['product']):
            if b['start'] < from_utc:
                continue
            hi, lo = num(b, 'high', 0.0), num(b, 'low', 0.0)
            last = num(b, 'close', last)
            if not touched:
                best = max(best, hi) if sh else min(best, lo)
                if (hi >= l['level']) if sh else (lo <= l['level']):
                    touched = b['start']
                else:
                    continue
            if not first:
                stop_hit = hi >= l['stop'] if sh else lo <= l['stop']
                tgt_hit = lo <= l['target'] if sh else hi >= l['target']
                if stop_hit and b['start'] != touched:
                    first = 'stop'
                elif stop_hit:
                    first = 'stop (same bar as the touch)'
                elif tgt_hit:
                    first = 'target'
        x = {'product': l['product'], 'side': l['side'], 'level': l['level'], 'stop': l['stop'], 'target': l['target'],
             'first_named': l['at'], 'plans_naming_it': l['named']}
        if not touched:
            x['reached'] = False
            if -1e299 < best < 1e299 and l['level'] > 0:
                x['closest_pct_away'] = _round(abs(best - l['level']) / l['level'] * 10000) / 100
        else:
            x['reached'] = True
            x['touched_utc'] = touched
            x['then'] = first or 'neither yet'
        if last > 0:
            x['price_now'] = last
        out.append(x)
    return _dump1(out)


def experiments_path(root) -> str:
    """12/21: the core's own research log (agent/experiments.jsonl, appended from each plan's "experiments")."""
    return os.path.join(root, 'agent', 'experiments.jsonl')


def copy_inputs(root, main, day: str, fold) -> list:
    """The judgment inputs into agent/<day>/inputs/ (what we can see happening): the market regime, the breaking
    news, the peak-hour profile, the learning records, today's similar setups and conditions, today's trade prints,
    the forecast cone and the pattern study. Returns the names written."""
    d = os.path.join(fold, 'inputs')
    os.makedirs(d, exist_ok=True)
    out = []

    def put(name, text):
        if text:
            with open(os.path.join(d, name), 'w') as f:
                f.write(text)
            out.append(name)

    def raw(path):
        try:
            return open(path, encoding='utf-8', errors='replace').read()
        except OSError:
            return ''
    put('market_regime.json', raw(os.path.join(main, 'var', 'oca_market', 'regime.json')))
    put('news_breaking.json', raw(os.path.join(main, 'var', 'oca_news', 'breaking.json')))
    put('peak_hours.csv', raw(os.path.join(root, 'screeners', 'cip', 'reports', 'cip_peak_hours.csv')))
    put('learning.jsonl', _tail_lines(os.path.join(root, 'screeners', 'cip', 'validation', 'learning.jsonl'), 200))
    sim = ''
    for line in raw(os.path.join(root, 'trading', 'coinbase', 'virtual', day + '.jsonl')).splitlines():
        if '"similar_setups"' in line:
            sim += line + '\n'
    put('similar_today.jsonl', sim)
    pr = ''
    pdir = os.path.join(main, 'var', 'oca_market', 'trades', day)
    if os.path.isdir(pdir):
        for n in sorted(os.listdir(pdir)):
            last = _tail_lines(os.path.join(pdir, n), 1)
            pr += last
    put('prints_today.jsonl', pr)
    put('cone.json', raw(os.path.join(main, 'var', 'oca_cone', 'forecast_model.json')))
    put('patterns.json', raw(os.path.join(main, 'var', 'oca_patterns', 'study.json')))
    put('osa_events.jsonl', osa_bus_jsonl(time.time() - 86400.0, 200))   # the OSA event bus, last 24 hours (12/08)
    put('books_scoreboard.json', books_scoreboard(main))                 # 12/21: what every book earned
    put('entry_levels_review.json', entry_levels_review(root, main, day))   # 12/21: what its own levels did
    put('experiments.jsonl', _tail_lines(experiments_path(root), 80))    # 12/21: its research log
    put('early_signals.json', early_signals_json(main))                  # order flow, funding, OI, BTC 4h, unlocks (12/08)
    return out


# the OSA event bus (owner 12/08: "OSA now has an event processor that goes directly to the cores the instant the event
# hits"; osa_prod cpp/osa_news_hot/bus.h): OCA_OSA_BUS (bash/env/set_vars.sh) is its folder, events.jsonl one event a
# line {"id", "time", "ts", "kind", "symbols", "rating", "title", "source", "by"}; read only, never written here
def osa_bus_dir() -> str:
    return os.environ.get('OCA_OSA_BUS', '')


def osa_bus_events(after: float, n: int) -> list:
    """The bus events with ts in (after, now], oldest first, at most n (the newest n)."""
    d = osa_bus_dir()
    if not d:
        return []
    out = []
    for line in _tail_lines(os.path.join(d, 'events.jsonl'), 2000).splitlines():
        try:
            e = json.loads(line)
        except ValueError:
            continue
        ts = e.get('ts') if isinstance(e, dict) else None
        if not isinstance(ts, (int, float)) or isinstance(ts, bool) or ts <= after:
            continue
        out.append(e)
    return out[-n:] if len(out) > n else out


def osa_bus_jsonl(after: float, n: int) -> str:
    return ''.join(_compact(e) + '\n' for e in osa_bus_events(after, n))


CRYPTO_STOCKS = {'COIN', 'MSTR', 'HOOD', 'IBIT', 'FBTC', 'GBTC', 'BITO', 'ETHA', 'ETHE', 'MARA', 'RIOT', 'CLSK', 'HUT',
                 'CIFR', 'BITF', 'WULF', 'CORZ', 'GLXY', 'CRCL', 'BLSH', 'BMNR', 'SBET', 'BTBT'}
CRYPTO_WORDS = ('crypto', 'bitcoin', 'btc', 'ether', 'solana', 'stablecoin', 'blockchain', 'token', 'coinbase', 'binance',
                'digital asset', 'defi', 'fomc', 'federal reserve', 'the fed', 'powell', 'rate cut', 'rate hike',
                'interest rate', 'cpi', 'inflation', 'jobs report', 'payrolls', 'tariff', 'treasury yield', 'dollar index')


def crypto_event(e: dict) -> bool:
    """crypto_event (12/08 early-signals study: the OSA bus carried stock items that each woke the Claude core and
    changed nothing): an event touches crypto when a symbol is a crypto stock or ETF, or the title names crypto or a
    macro driver (whole words; a plural s allowed). Coin tickers are not matched: stock tickers share them."""
    syms = e.get('symbols')
    for x in syms if isinstance(syms, list) else []:     # a list only, as the C++ twin (a string is not a symbol list)
        if isinstance(x, str) and x in CRYPTO_STOCKS:
            return True
    t = e['title'].lower() if isinstance(e.get('title'), str) else ''
    for w in CRYPTO_WORDS:
        at = t.find(w)
        while at != -1:
            end = at + len(w)
            left = at == 0 or not t[at - 1].isalnum()
            right = end >= len(t) or not t[end].isalnum() or t[end] == 's'
            if left and right:
                return True
            at = t.find(w, at + 1)
    return False


def _utc_text(s) -> int:
    """YYYY-MM-DDTHH:MM:SS[...] (UTC) -> unix seconds, 0 when unreadable."""
    m = re.match(r'^(\d+)-(\d+)-(\d+)T(\d+):(\d+):(\d+)', s or '')
    if not m:
        return 0
    y, mo, d, hh, mm, ss = (int(x) for x in m.groups())
    return int(calendar.timegm((y, mo, d, hh, mm, ss)))


def _oca_today(now_ts: float) -> datetime.date:
    return datetime.datetime.fromtimestamp(now_ts, ZoneInfo('America/New_York')).date()


def early_signals_json(main, now_ts: float | None = None) -> str:
    """early_signals.json (12/08 study): what leads a move, for the agent - per perpetual coin the funding now, its z
    score over 72 hours and the newest daily open interest change (Coinbase reports open interest about once a day);
    per followed coin the last hour's prints buy share and 2% book bid/ask depth ratio; BTC's 4 hour change; the
    owner's token unlocks (etc/oca_unlocks.json)."""
    now = int(now_ts if now_ts is not None else time.time())
    today = _oca_today(now)
    out = {'note': '12/08 early-signals study: order flow (buys >= 60% of prints with bid depth >= 2.5x ask) led +2.6% in '
                   '12h; crowded-long funding (z >= 2) led small declines; open interest is a daily figure, a filter only; '
                   'volume spikes and 24h gainers predict big moves both ways, not direction.'}
    perp = {}                               # root -> {hour: [funding, oi]}
    for k in range(3, -1, -1):
        day = (today - datetime.timedelta(days=k)).isoformat()
        for line in _read(os.path.join(main, 'var', 'oca_market', 'futures', day + '.jsonl')).splitlines():
            if '"perpetual": true' not in line:
                continue
            try:
                j = json.loads(line)
            except ValueError:
                continue
            if not isinstance(j, dict):
                continue
            r = j.get('root') if isinstance(j.get('root'), str) else ''
            t = _utc_text(j.get('timestamp_utc') if isinstance(j.get('timestamp_utc'), str) else '')
            if not r or r.startswith('CDE') or not t:
                continue
            f = j.get('funding_rate')
            oi = j.get('open_interest')
            perp.setdefault(r, {})[t // 3600 * 3600] = [
                float(f) if isinstance(f, (int, float)) and not isinstance(f, bool) else math.nan,
                float(oi) if isinstance(oi, (int, float)) and not isinstance(oi, bool) else math.nan]
    perps = {}
    for root in sorted(perp):
        m = perp[root]
        if not m:
            continue
        hours = sorted(m)
        last = hours[-1]
        f, oi = m[last]
        p = {'funding_per_hour': None if f != f else f}
        fs = [m[h][0] for h in hours if h > last - 72 * 3600 and m[h][0] == m[h][0]]
        if len(fs) >= 24 and f == f:
            mean = sum(fs) / len(fs)
            sd = math.sqrt(sum((x - mean) ** 2 for x in fs) / (len(fs) - 1))
            p['funding_z_72h'] = round(100 * (f - mean) / sd) / 100 if sd > 0 else None
        prev = math.nan                      # the open interest value before the newest daily change
        for h in reversed(hours):
            v = m[h][1]
            if v == v and v != oi:
                prev = v
                break
        p['open_interest'] = None if oi != oi else oi
        p['oi_daily_change_pct'] = round(10000 * (oi / prev - 1)) / 100 if prev > 0 and oi == oi else None
        perps[root + '-USD'] = p
    out['perps'] = perps
    flow = {}
    day = today.isoformat()
    for kind in ('trades', 'books'):
        d = os.path.join(main, 'var', 'oca_market', kind, day)
        if not os.path.isdir(d):
            continue
        for name in os.listdir(d):
            prod = os.path.splitext(name)[0]
            tot, n = 0.0, 0
            for line in _tail_lines(os.path.join(d, name), 40).splitlines():
                try:
                    j = json.loads(line)
                except ValueError:
                    continue
                if not isinstance(j, dict) or now - _utc_text(j.get('time') if isinstance(j.get('time'), str) else '') > 3600:
                    continue
                if kind == 'trades' and isinstance(j.get('buy_share'), (int, float)):
                    tot += j['buy_share']
                    n += 1
                b, a = j.get('bid_depth_2pct_usd') or 0, j.get('ask_depth_2pct_usd') or 0
                if kind == 'books' and isinstance(b, (int, float)) and isinstance(a, (int, float)) and b > 0 and a > 0:
                    tot += math.log(b / a)
                    n += 1
            if not n:
                continue
            if kind == 'trades':
                flow.setdefault(prod, {})['buy_share_1h'] = round(1000 * tot / n) / 1000
            else:
                flow.setdefault(prod, {})['book_bid_ask_ratio_1h'] = round(100 * math.exp(tot / n)) / 100
    out['order_flow'] = {k: flow[k] for k in sorted(flow)}
    btc = []
    for k in (1, 0):
        day = (today - datetime.timedelta(days=k)).isoformat()
        for line in _read(os.path.join(main, 'var', 'oca_market', 'candles', 'ONE_HOUR', day, 'BTC-USD.jsonl')).splitlines():
            try:
                j = json.loads(line)
            except ValueError:
                continue
            if not isinstance(j, dict) or not isinstance(j.get('close'), (int, float)):
                continue
            t = _utc_text(j.get('start') if isinstance(j.get('start'), str) else '')
            if t and t + 3600 <= now:
                btc.append((t, float(j['close'])))
    btc.sort()
    if len(btc) >= 5:
        out['btc_change_4h_pct'] = round(10000 * (btc[-1][1] / btc[-5][1] - 1)) / 100
    u = _load(os.path.join(main, 'etc', 'oca_unlocks.json'))
    if isinstance(u, dict) and 'unlocks' in u:
        out['token_unlocks'] = u['unlocks']
    return json.dumps(out, indent=1) + '\n'


def _dump1(obj) -> str:
    """nlohmann dump(1) + newline (UTF-8 kept)."""
    return json.dumps(obj, indent=1, ensure_ascii=False) + '\n'


def _compact(obj) -> str:
    """nlohmann dump() (no spaces, UTF-8 kept)."""
    return json.dumps(obj, separators=(',', ':'), ensure_ascii=False)


def _round(x: float) -> float:
    """C++ std::round (half away from zero)."""
    return math.copysign(math.floor(abs(x) + 0.5), x)


def _round2(x: float) -> float:
    return _round(x * 100) / 100


def _num0(v) -> float:
    """scoreboard.h num_of: float(v), 0.0 when not a number (or NaN)."""
    try:
        x = float(str(v).strip()) if str(v).strip() else 0.0
    except ValueError:
        return 0.0
    return x if x == x else 0.0


def _read(path) -> str:
    try:
        return open(path, encoding='utf-8', errors='replace').read()
    except OSError:
        return ''


def list_product(text) -> str:
    """A product id from a list line: upper case, -USD added to a bare symbol; '' when it is not one."""
    t = str(text).split('#', 1)[0].strip().upper()
    if not t:
        return ''
    if '-' not in t:
        t += '-USD'
    return t if PRODUCT_RE.match(t) else ''


def today_list(root) -> list:
    """The core's today list (etc/today_list.json {"source": "file:PATH", "max": 25}: a .txt file with one product a
    line, # comments, or a .json list / {"products": [...]}; a relative PATH is under the core root): the coins its
    owner wants looked at that the screener may not have. Written to etc/today_list.txt; [] without the config."""
    cfg = _load(os.path.join(root, 'etc', 'today_list.json'))
    if not isinstance(cfg, dict):
        return []
    src = cfg.get('source') if isinstance(cfg.get('source'), str) else ''
    mx = cfg.get('max') if isinstance(cfg.get('max'), int) and not isinstance(cfg.get('max'), bool) else 25
    raw = []
    if src.startswith('file:'):
        path = os.path.expanduser(src[5:])
        if path and not path.startswith('/'):
            path = root + '/' + path
        text = _read(path)
        if len(path) > 5 and path.endswith('.json'):
            try:
                j = json.loads(text)
                lst = (j['products'] if 'products' in j else j.get('tickers')) if isinstance(j, dict) else j
                if isinstance(lst, list):
                    raw = [x for x in lst if isinstance(x, str)]
            except ValueError:
                pass
        else:
            raw = text.split('\n')
    out = []
    for r in raw:
        p = list_product(r)
        if p and p not in out and len(out) < mx:
            out.append(p)
    et = datetime.datetime.now(datetime.timezone.utc).astimezone(
        __import__('zoneinfo').ZoneInfo('America/New_York')).strftime('%Y-%m-%dT%H:%M:%S')
    with open(os.path.join(root, 'etc', 'today_list.txt'), 'w', encoding='utf-8', newline='') as f:
        f.write('# %s, %s\n' % (src, et) + ''.join(p + '\n' for p in out))
    return out


def feedback_json(root, day: str, with_today: bool = False) -> str:
    """The core's report card (inputs/feedback.json): its last 10 trade days before today (a policy core: and today),
    each trade and how it ended (screeners/cip/trader/cip_trader_trades.csv), and its P&L after its AI cost."""
    from . import scoreboard
    rows = [r for r in csv.reader(io.StringIO(_read(os.path.join(root, 'screeners', 'cip', 'trader',
                                                                    'cip_trader_trades.csv'))))]
    days, trades = [], []
    realized = fees = 0.0
    wins = losses = 0
    if len(rows) > 1:
        head = rows[0]

        def col(k):
            return head.index(k) if k in head else -1

        cd, cp, cr, cn, cf, cb, cs, ce, cm = (col(k) for k in ('Day', 'Product', 'Result', 'Net', 'Fees', 'Avg_Buy',
                                                              'Avg_Sell', 'Exits', 'Entry'))

        def get(r, c):
            return r[c] if 0 <= c < len(r) else ''

        days = sorted({r[cd] for r in rows[1:] if 0 <= cd < len(r) and (r[cd] < day or (with_today and r[cd] == day))})[-10:]
        keep = set(days)
        for r in rows[1:]:
            if get(r, cd) not in keep:
                continue
            net = _num0(get(r, cn))
            realized += net
            fees += _num0(get(r, cf))
            if net > 0:
                wins += 1
            else:
                losses += 1
            trades.append({'day': get(r, cd), 'product': get(r, cp), 'entry': get(r, cm), 'result': get(r, cr),
                           'net': _round2(net), 'avg_buy': _num0(get(r, cb)), 'avg_sell': _num0(get(r, cs)),
                           'exits': get(r, ce)})
    cost = 0.0
    for v in scoreboard.ai_costs(root).values():
        cost += v
    o = {'days': days,
         'totals': {'trades': wins + losses, 'wins': wins, 'losses': losses, 'net': _round2(realized),
                    'fees': _round2(fees)},
         'ai_cost_total': _round2(cost), 'net_after_ai_cost': _round2(realized - cost), 'trades': trades[-40:],
         'note': 'your own results after your AI cost: repeat what won, drop what lost'}
    return _dump1(o)


def lessons_path(main) -> str:
    return os.path.join(main, 'var', 'oca_agent_learning', 'lessons.jsonl')


def context_products(ctx: dict) -> list:
    """The products the agent may look at: the today list first, then the picks, then the candidates."""
    out = []
    for p in [x for x in ctx.get('today_list') or [] if isinstance(x, str)] + \
            [r.get('Product') for k in ('picks', 'candidates') for r in ctx.get(k) or [] if isinstance(r, dict)]:
        if isinstance(p, str) and p and p not in out:
            out.append(p)
    return out


def news_by_product(main, day: str, products: list) -> str:
    """The news database per product (inputs/news_by_product.json): each product's newest 5 items of today and
    yesterday."""
    want, by = set(products), {}
    try:
        prev = (datetime.date.fromisoformat(day) - datetime.timedelta(days=1)).isoformat()
    except ValueError:
        prev = ''
    for f in (prev, day):
        for line in _read(os.path.join(main, 'var', 'oca_news', f + '.jsonl')).split('\n'):
            try:
                it = json.loads(line)
            except ValueError:
                continue
            if not isinstance(it, dict) or not isinstance(it.get('products'), list):
                continue
            for p in it['products']:
                if isinstance(p, str) and p in want:
                    by.setdefault(p, []).append({k: it[k] for k in ('time', 'title', 'source', 'tone', 'weight', 'tags')
                                                 if k in it})
    out = {}
    for p in products:
        if p in by:
            v = sorted(by[p], key=lambda o: o.get('time') if isinstance(o.get('time'), str) else '', reverse=True)
            out[p] = v[:5]
    return _dump1(out)


def copy_feedback_inputs(root, main, day: str, fold, ctx: dict) -> None:
    """The inputs of 11/25: the report card, the shared lessons and the news database per product."""
    d = os.path.join(fold, 'inputs')
    os.makedirs(d, exist_ok=True)
    for name, text in (('feedback.json', feedback_json(root, day, policy_on(root))),     # a policy core: today too
                       ('agent_lessons.jsonl', _tail_lines(lessons_path(main), 60)),
                       # 12/21 (owner: "In OSA I suggested a learning database for the AI cores"): every line of the
                       # shared learning file that is this core's own, the newest 500
                       ('my_learning.jsonl', own_learning(main, 'public' if root == main else os.path.basename(root), 500)),
                       ('news_by_product.json', news_by_product(main, day, context_products(ctx)))):
        with open(os.path.join(d, name), 'w', encoding='utf-8', newline='') as f:
            f.write(text)


def parse_lessons(decision, notes: list) -> list:
    """A decision's lessons: up to 5 {kind lesson|news, product, text}; [] when it has none."""
    ls = []
    if not isinstance(decision, dict) or not isinstance(decision.get('lessons'), list):
        return ls
    for x in decision['lessons']:
        if len(ls) >= LESSONS_MAX:
            notes.append('more than 5 lessons, the rest left out')
            break
        text = x.get('text').strip() if isinstance(x, dict) and isinstance(x.get('text'), str) else ''
        if not text:
            notes.append('a lesson without text left out')
            continue
        kind = x.get('kind') if isinstance(x.get('kind'), str) else 'lesson'
        if kind not in ('lesson', 'news'):
            kind = 'lesson'
        prod = None
        if isinstance(x.get('product'), str) and x['product']:
            prod = list_product(x['product']) or None
            if prod is None:
                notes.append("a lesson's bad product left out")
        ls.append({'kind': kind, 'product': prod, 'text': text[:300]})
    return ls


def share_lessons(main, core: str, point: str, ls: list, time_text: str) -> None:
    """The shared lessons: every AI core reads them (inputs/agent_lessons.jsonl, the newest 60)."""
    if not ls:
        return
    os.makedirs(os.path.join(main, 'var', 'oca_agent_learning'), exist_ok=True)
    with open(lessons_path(main), 'a', encoding='utf-8', newline='') as f:
        for x in ls:
            f.write(_compact({'time': time_text, 'core': core, 'point': point, 'kind': x['kind'],
                              'product': x['product'], 'text': x['text']}) + '\n')


def self_tune_on(root) -> bool:
    return os.path.exists(os.path.join(root, 'etc', 'agent_self_tune.on'))


def regime_state(main) -> str:
    r = _load(os.path.join(main, 'var', 'oca_market', 'regime.json'))
    return r['state'] if isinstance(r, dict) and isinstance(r.get('state'), str) else ''


def tune_file(root, main, key: str) -> str:
    """The file that sets a setting now: the regime overlay in use when it holds the key, else trade_settings.json."""
    st = regime_state(main)
    ov = root + '/trading/trade_settings_' + st + '.json'
    o = _load(ov) if st else None
    if isinstance(o, dict) and key in o:
        return ov
    return root + '/trading/trade_settings.json'


def tune_settings(root, main) -> dict:
    """The current values of the self-tune settings (the overlay in use over the file)."""
    out = {}
    for k, _ in SELF_TUNE_RANGES:
        f = _load(tune_file(root, main, k))
        out[k] = f[k] if isinstance(f, dict) and k in f else None
    return out


def self_tune_any_on(root) -> bool:
    return os.path.exists(os.path.join(root, 'etc', 'agent_self_tune_any.on'))


def parse_proposals(lst, notes: list, any_: bool = False) -> list:
    """The {setting, value, reason} proposals of a list (a nightly_tune's proposals, a trade plan's settings): numbers
    only, or (any_: etc/agent_self_tune_any.on) a number, true/false, text or a list."""
    out = []
    if not isinstance(lst, list):
        return out
    for x in lst:
        v = x.get('value') if isinstance(x, dict) else None
        val = isinstance(x, dict) and 'value' in x and (
            (isinstance(v, (int, float)) and not isinstance(v, bool)) or (any_ and isinstance(v, (bool, str, list))))
        if not isinstance(x, dict) or not isinstance(x.get('setting'), str) or not val:
            notes.append('a proposal without a setting and a value left out' if any_ else
                         'a proposal without a setting and a number left out')
            continue
        out.append({'setting': x['setting'], 'value': v,
                    'reason': x['reason'][:300] if isinstance(x.get('reason'), str) else ''})
    return out


def check_tune(decision, ctx: dict, any_: bool = False) -> tuple:
    """(status, why, proposals, notes): a nightly_tune/1 for the context's day."""
    if not isinstance(decision, dict):
        return 'refused', 'no decision (missing or not JSON)', [], []
    if decision.get('schema') != SCHEMAS['nightly_tune']:
        return 'refused', 'schema is not %s' % SCHEMAS['nightly_tune'], [], []
    if decision.get('day') != ctx['day']:
        return 'refused', 'day %r is not %s' % (decision.get('day'), ctx['day']), [], []
    notes = []
    proposals = parse_proposals(decision['proposals'], notes, any_) if 'proposals' in decision else []
    why = decision['reason'][:300] if isinstance(decision.get('reason'), str) else ''
    return 'applied', why, proposals, notes


def trader_refuses(file: dict, k: str, v, root) -> str:
    """The trader's own check of a settings file with one change (oca_trader.settings TradeSettings.load, as oca_prod's
    oca_trader settings-check): '' when it loads, else why not (11/27: an AI wrote downtrend_gate "on" and every trader
    cycle failed)."""
    from oca_trader.settings import TradeSettings
    j = dict(file)
    j[k] = v
    os.makedirs(os.path.join(root, 'agent'), exist_ok=True)
    tmp = os.path.join(root, 'agent', '.settings_check_%d.json' % os.getpid())
    with open(tmp, 'w', encoding='utf-8', newline='') as f:
        f.write(_dump1(j))
    try:
        TradeSettings.load(__import__('pathlib').Path(tmp))
        return ''
    except Exception as error:   # noqa: BLE001 - TradeConfigError and any other load failure: refused
        return 'the trader refuses it: ' + str(error).strip()[:200]
    finally:
        try:
            os.remove(tmp)
        except OSError:
            pass


def tune_key_refused(k: str) -> str:
    """'' when the any-mode may change setting k, else why not: never live_ keys, secret-like keys, the simulated
    account, fees and fills."""
    if not k or k.startswith('live_') or re.search('(key|secret|token|password|account)', k, re.IGNORECASE):
        return 'not a setting it may change'
    if k == 'ai_shorts':
        return 'the owner turns shorts on and off'
    if k.startswith('virtual_') or k.startswith('hold_') or k in SIM_KEYS:
        return 'the simulated account, fees and fills stay as they are'
    return ''


def self_tune(root, main, proposals: list, time_text: str, fold) -> dict:
    """Applies a nightly review's proposals to the core's own settings: only with etc/agent_self_tune.on, only
    SELF_TUNE_RANGES' settings inside their ranges; each changed file is backed up first
    (<file>.bak_self_tune_<stamp>) and every change logged in agent/<day>/self_tune.jsonl."""
    if not self_tune_on(root):
        return {'off': 'self-tuning is off (etc/agent_self_tune.on)'}
    res = {'applied': [], 'ignored': []}
    ranges = dict(SELF_TUNE_RANGES)
    files = {}
    any_ = self_tune_any_on(root)
    for x in proposals:
        k = x['setting']
        if any_:            # etc/agent_self_tune_any.on (owner 11/27): any setting a file holds, its own type, no range
            path = tune_file(root, main, k)
            if path not in files:
                j = _load(path)
                files[path] = j if isinstance(j, dict) else {}
            j = files[path]
            v = x['value']
            why = tune_key_refused(k)
            if not why and k not in j:
                why = 'not in the settings file'
            old = j.get(k)
            if not why and isinstance(old, dict):
                why = 'not a setting it may change'
            num_ = isinstance(v, (int, float)) and not isinstance(v, bool)
            same = old is None or (isinstance(old, (int, float)) and not isinstance(old, bool) and num_) or \
                (isinstance(old, bool) and isinstance(v, bool)) or (isinstance(old, str) and isinstance(v, str)) or \
                (isinstance(old, list) and isinstance(v, list))
            if not why and not same:
                why = "not the setting's type"
            nv = v
            if not why and isinstance(old, int) and not isinstance(old, bool) and num_:
                nv = int(_round(float(v)))
            if not why and old == nv and isinstance(old, bool) == isinstance(nv, bool):
                why = 'already ' + _compact(nv)
            if not why:
                why = trader_refuses(j, k, nv, root)     # a value the trader cannot load never reaches the file
            if why:
                res['ignored'].append({'setting': k, 'why': why})
                continue
            j[k] = nv
            res['applied'].append({'setting': k, 'file': os.path.basename(path), 'old': old, 'new': nv,
                                   'reason': x['reason']})
            continue
        if k not in ranges:
            res['ignored'].append({'setting': k, 'why': 'not a self-tune setting'})
            continue
        if isinstance(x['value'], bool) or not isinstance(x['value'], (int, float)):
            res['ignored'].append({'setting': k, 'why': 'not a number'})
            continue
        v = float(x['value'])
        lo, hi = ranges[k]
        if v < lo or v > hi:
            res['ignored'].append({'setting': k, 'why': 'outside %g-%g' % (lo, hi)})
            continue
        path = tune_file(root, main, k)
        if path not in files:
            j = _load(path)
            files[path] = j if isinstance(j, dict) else {}
        j = files[path]
        old = j.get(k)
        nv = int(_round(v)) if k in SELF_TUNE_WHOLE else v
        if old == nv and not isinstance(old, bool):
            res['ignored'].append({'setting': k, 'why': 'already ' + json.dumps(nv)})
            continue
        j[k] = nv
        res['applied'].append({'setting': k, 'file': os.path.basename(path), 'old': old, 'new': nv,
                               'reason': x['reason']})
    if not res['applied']:
        return res
    stamp = ''.join('_' if c == 'T' else c for c in time_text[:19] if c == 'T' or c.isdigit())
    backups = []
    touched = {a['file'] for a in res['applied']}
    for path in sorted(files):
        if os.path.basename(path) not in touched:
            continue
        if os.path.exists(path):
            shutil.copyfile(path, path + '.bak_self_tune_' + stamp)
            backups.append(path + '.bak_self_tune_' + stamp)
        with open(path + '.tmp', 'w', encoding='utf-8', newline='') as f:
            f.write(_dump1(files[path]))
        os.replace(path + '.tmp', path)
    os.makedirs(fold, exist_ok=True)
    with open(os.path.join(fold, 'self_tune.jsonl'), 'a', encoding='utf-8', newline='') as f:
        f.write(_compact({'time': time_text, 'applied': res['applied'], 'ignored': res['ignored'],
                          'backups': backups}) + '\n')
    return res


# ---- the agent's own policy (owner 11/27: "the agents must develop their own trading plans, risk strategies and
# trading caps"): with etc/agent_policy.on, agent/policy.json is the agent's, written and revised only by it

def policy_path(root, model: str = '') -> str:
    """The CIP policy (agent/policy.json), or a hold model's (agent/policy_tam.json, agent/policy_fam.json)."""
    return os.path.join(root, 'agent', 'policy' + ('_' + model if model else '') + '.json')


def load_policy(root, model: str = '') -> dict:
    p = _load(policy_path(root, model))
    p = p if isinstance(p, dict) else {}
    if not isinstance(p.get('caps'), dict):
        p['caps'] = {}
    if not isinstance(p.get('history'), list):
        p['history'] = []
    return p


def apply_policy(root, decision, point: str, time_text: str, notes: list, model: str = '') -> dict:
    """A decision's "policy" {trading_plan, risk_strategy, stop_method, exit_method, sizing_method (text), caps {name:
    number > 0, or null to drop it}, reason}: merged into agent/policy.json with a dated history line; the record of
    what changed ({} when nothing did)."""
    if not policy_on(root) or not isinstance(decision, dict) or not isinstance(decision.get('policy'), dict):
        return {}
    u = decision['policy']
    p, changes = load_policy(root, model), {}
    for k in POLICY_TEXT:
        if k in u:
            if not isinstance(u[k], str):
                notes.append('policy %s is not text, left as it was' % k)
                continue
            v = u[k][:1500]
            if p.get(k) != v:
                changes[k] = v
                p[k] = v
    if isinstance(u.get('caps'), dict):
        for k, v in u['caps'].items():
            if k not in POLICY_CAPS:
                notes.append('policy cap %s is not a cap the trader knows' % k)
                continue
            if v is None:
                if k in p['caps']:
                    del p['caps'][k]
                    changes['caps.' + k] = None
                continue
            if not isinstance(v, (int, float)) or isinstance(v, bool) or not v > 0:
                notes.append('policy cap %s must be a number above 0 or null' % k)
                continue
            nv = int(_round(float(v))) if k in POLICY_WHOLE else float(v)
            if k not in p['caps'] or p['caps'][k] != nv:
                p['caps'][k] = nv
                changes['caps.' + k] = nv
    if not changes:
        return changes
    reason = u['reason'][:300] if isinstance(u.get('reason'), str) else ''
    p['updated'] = time_text
    p['history'].append({'time': time_text, 'point': point, 'reason': reason, 'changes': changes})
    p['history'] = p['history'][-200:]
    os.makedirs(os.path.join(root, 'agent'), exist_ok=True)
    path = policy_path(root, model)
    with open(path + '.tmp', 'w', encoding='utf-8', newline='') as f:
        f.write(_dump1(p))
    os.replace(path + '.tmp', path)
    return changes


def policy_view(root, model: str = '') -> dict:
    """The policy as the agent sees it: its newest 20 history lines."""
    p = load_policy(root, model)
    p['history'] = p['history'][-20:]
    return p


def account_view(root) -> dict:
    """The virtual account the agent trades: its start cash and cash now (trading/coinbase/virtual/account.json)."""
    a = _load(os.path.join(root, 'trading', 'coinbase', 'virtual', 'account.json'))
    o = {}
    if isinstance(a, dict):
        for k in ('start_cash', 'cash'):
            o[k] = a.get(k)
        o['positions'] = a['positions'] if 'positions' in a else {}
    o['mode'] = 'virtual'
    return o


# ---- AI shorts (12/09: the owner's ai_shorts key in the core's trade_settings.json): a policy core's trade plan may
# name shorts {product, side "short", sell, stop, target, dollars, hold_hours} on the coins with a Coinbase perpetual
# future; the core's short book (oca_winter cycle, trading/coinbase/virtual_winter, virtual perps, held past midnight)
# opens them at the sell price, works the stop and target and covers on {side "short", cover true}.
def perp_products(main, now_ts: float | None = None) -> list:
    """The coins with a perpetual future in the newest futures day file of the last 4 days (oca_winter perp_roots)."""
    today = _oca_today(now_ts if now_ts is not None else time.time())
    out = set()
    for k in range(4):
        if out:
            break
        day = (today - datetime.timedelta(days=k)).isoformat()
        for line in _read(os.path.join(main, 'var', 'oca_market', 'futures', day + '.jsonl')).splitlines():
            try:
                j = json.loads(line)
            except ValueError:
                continue
            if not isinstance(j, dict) or j.get('perpetual') is not True or j.get('trading_disabled') is True \
                    or not isinstance(j.get('root'), str):
                continue
            if not j['root'].startswith('CDE'):
                out.add(j['root'] + '-USD')
    return sorted(out)


def short_book_dir(root) -> str:
    return os.path.join(root, 'trading', 'coinbase', 'virtual_winter')


def _short_closed(root) -> list:
    """The closed AI shorts in the short book's last 3 day files, oldest first."""
    d = short_book_dir(root)
    files = sorted(n for n in os.listdir(d) if n.endswith('.jsonl')) if os.path.isdir(d) else []
    out = []
    for n in files[-3:]:
        for line in _read(os.path.join(d, n)).splitlines():
            try:
                j = json.loads(line)
            except ValueError:
                continue
            if isinstance(j, dict) and j.get('event') == 'closed' and j.get('setup') == 'ai_short':
                out.append(j)
    return out


def short_book_view(root) -> dict:
    """The short book as the agent sees it: cash, the open AI shorts and the last 20 closed AI shorts."""
    a = _load(os.path.join(short_book_dir(root), 'account.json'))
    a = a if isinstance(a, dict) else {}
    o = {k: a.get(k) for k in ('start_cash', 'cash')}
    pos = a.get('positions') if isinstance(a.get('positions'), dict) else {}
    o['positions'] = {k: v for k, v in pos.items() if isinstance(v, dict) and v.get('setup') == 'ai_short'}
    o['closed'] = _short_closed(root)[-20:]
    o['mode'] = 'virtual perps'
    return o


def record_short_outcomes(root, main, core: str, time_text: str) -> int:
    """Every closed AI short of the core, written once into the shared lessons (kind "outcome"), as record_outcomes
    (agent/short_outcomes_seen.json keeps the ones written)."""
    sp = os.path.join(root, 'agent', 'short_outcomes_seen.json')
    seen = _load(sp)
    seen = seen if isinstance(seen, dict) else {}
    n = 0
    for j in _short_closed(root):
        key = '%s|%s' % (j.get('time', ''), j.get('product', ''))
        if key in seen:
            continue
        net = float(j['net']) if isinstance(j.get('net'), (int, float)) else 0.0
        res = 'Win' if net > 0 else 'Loss'
        text = '%s short %s: sold %s, covered %s, net %.2f (%s)' % (j.get('product', ''), res, _g(j.get('entry', 0.0)),
                                                                      _g(j.get('price', 0.0)), net, j.get('how', 'exit'))
        os.makedirs(os.path.dirname(lessons_path(main)), exist_ok=True)
        with open(lessons_path(main), 'a', encoding='utf-8', newline='') as f:
            rec = {'time': time_text, 'core': core, 'point': 'outcome', 'kind': 'outcome',
                   'product': j.get('product', ''), 'day': str(j.get('time', ''))[:10], 'side': 'short',
                   'result': res, 'net': _round2(net), 'text': text}
            # 12/21: the entry's own reason (its experiment) and times, so the core's learning DB ties each result to it
            if isinstance(j.get('reason'), str) and j['reason']:
                rec['entry_reason'] = j['reason'][:400]
            if isinstance(j.get('opened'), str):
                rec['opened'] = j['opened']
            rec['closed'] = j['time'] if isinstance(j.get('time'), str) else ''
            f.write(_compact(rec) + '\n')
        seen[key] = time_text
        n += 1
    if n:
        _write_seen(root, sp, seen)
    return n


def _g(v) -> str:
    """C's %g."""
    return '%g' % float(v) if isinstance(v, (int, float)) and not isinstance(v, bool) else '0'


def settings_view(root, main) -> dict:
    """The core's trade settings as they stand (the regime overlay in use over trade_settings.json), without live_
    keys."""
    b = _load(os.path.join(root, 'trading', 'trade_settings.json'))
    b = dict(b) if isinstance(b, dict) else {}
    st = regime_state(main)
    o = _load(os.path.join(root, 'trading', 'trade_settings_' + st + '.json')) if st else None
    if isinstance(o, dict):
        b.update(o)
    return {k: v for k, v in b.items() if not k.startswith('live_')}


def _write_seen(root, sp, seen) -> None:
    os.makedirs(os.path.join(root, 'agent'), exist_ok=True)
    with open(sp + '.tmp', 'w', encoding='utf-8', newline='') as f:
        f.write(_dump1(seen))
    os.replace(sp + '.tmp', sp)


def record_outcomes(root, main, core: str, time_text: str) -> int:
    """Every closed trade of the core, written once into the shared lessons (kind "outcome") so every AI core reads how
    it ended (screeners/cip/trader/cip_trader_trades.csv; agent/outcomes_seen.json keeps the ones written)."""
    rows = list(csv.reader(io.StringIO(_read(os.path.join(root, 'screeners', 'cip', 'trader', 'cip_trader_trades.csv')))))
    if len(rows) < 2:
        return 0
    head = rows[0]

    def col(k):
        return head.index(k) if k in head else -1

    cd, cp, cr, cn, cb, cs, ce, cm = (col(k) for k in ('Day', 'Product', 'Result', 'Net', 'Avg_Buy', 'Avg_Sell',
                                                       'Exits', 'Entry'))

    def get(r, c):
        return r[c] if 0 <= c < len(r) else ''
    sp = os.path.join(root, 'agent', 'outcomes_seen.json')
    seen = _load(sp)
    seen = seen if isinstance(seen, dict) else {}
    n = 0
    os.makedirs(os.path.dirname(lessons_path(main)), exist_ok=True)
    with open(lessons_path(main), 'a', encoding='utf-8', newline='') as f:
        for r in rows[1:]:
            res = get(r, cr)
            if res not in ('Win', 'Loss'):          # Open: not closed yet
                continue
            key = '%s|%s|%s|%s' % (get(r, cd), get(r, cp), get(r, cm), get(r, cb))
            if key in seen:
                continue
            net = _num0(get(r, cn))
            text = '%s %s: bought %s, sold %s, net %.2f (%s)' % (get(r, cp), res, get(r, cb), get(r, cs), net,
                                                               get(r, ce) or 'exit')
            f.write(_compact({'time': time_text, 'core': core, 'point': 'outcome', 'kind': 'outcome',
                              'product': get(r, cp), 'day': get(r, cd), 'result': res, 'net': _round2(net),
                              'text': text}) + '\n')
            seen[key] = time_text
            n += 1
    if n:
        _write_seen(root, sp, seen)
    return n


def policy_context(c: dict, root, main) -> None:
    """A policy core's context (etc/agent_policy.on): its own policy, the account, its settings as they stand; its own
    caps stand in for the preset limits."""
    c['policy_mode'] = True
    c['policy'] = policy_view(root)
    c['account'] = account_view(root)
    c['your_settings'] = settings_view(root, main)
    c['self_tune_any'] = self_tune_any_on(root)
    lim = {k: c['policy']['caps'].get(k) for k in POLICY_CAPS}
    lim['trade_plan_max'] = TRADE_PLAN_MAX
    lim['note'] = "your own policy caps; a missing cap is no limit but the account's cash"
    c['limits'] = lim


# ---- the hold models (TAM swing trades, FAM long holds; the owner 11/27 "The new AI settings will apply to the TAM and
# FAM models"): a policy core's agent runs hold_plan at the model's own run times (oca_run.sh tam|fam), reads the
# production model's picks, candidates and plans, its own hold book and its own hold policy (agent/policy_<model>.json),
# and names what to hold: {product, dollars, stop, target}. Its plans go to the core's
# screeners/<model>/reports/<model>_plans.json, which the core's hold trader follows on its virtual_<model> account
# (oca_trader/hold_trader.py: ai_dollars, the AI's stop and target). Caps enforced here: max_position_dollars,
# max_open_positions, max_total_exposure (from the hold policy).

def hold_plans_path(root, model: str) -> str:
    return os.path.join(root, 'screeners', model, 'reports', model + '_plans.json')


def hold_dir(root, model: str) -> str:
    return os.path.join(root, 'trading', 'coinbase', 'virtual_' + model)


def csv_objects(path, max_rows: int) -> list:
    rows = list(csv.reader(io.StringIO(_read(path))))
    out = []
    for r in rows[1:]:
        if len(out) >= max_rows:
            break
        out.append({rows[0][i]: r[i] for i in range(min(len(rows[0]), len(r))) if r[i] != ''})
    return out


def _n(e: dict, k: str) -> float:
    v = e.get(k)
    return float(v) if isinstance(v, (int, float)) else 0.0


def hold_book_view(root, model: str) -> dict:
    """The hold book (hold_trader.py) as the agent sees it: each plan's coin, held, cost, proceeds, fees, net,
    open / closed."""
    b = _load(os.path.join(hold_dir(root, model), 'hold_book.json'))
    out = {}
    if not isinstance(b, dict):
        return out
    for pid, e in b.items():
        if not isinstance(e, dict):
            continue
        o = {k: e[k] for k in ('product', 'held', 'bought', 'sold', 'cost', 'proceeds', 'fees', 'opened', 'closed',
                               'ai_dollars', 'exit_reason') if k in e}
        if _n(e, 'bought') > 0:
            o['net_closed_part'] = _round2(_n(e, 'proceeds') - (_n(e, 'cost') * _n(e, 'sold') / _n(e, 'bought')
                                                               if _n(e, 'sold') > 0 else 0) - _n(e, 'fees'))
        out[pid] = o
    return out


def hold_context(root, main, model: str, et: str) -> dict:
    reg = _load(os.path.join(main, 'var', 'oca_market', 'regime.json'))
    acc = _load(os.path.join(hold_dir(root, model), 'account.json'))
    own = _load(hold_plans_path(root, model))
    mp = _load(hold_plans_path(main, model))
    c = {'point': 'hold_plan', 'model': model, 'day': et[:10], 'now': et,
         'model_about': 'OCA TAM: swing trades held days to weeks' if model == 'tam' else
         'OCA FAM: long holds of the top coins by market cap, weeks to years',
         'regime': reg if isinstance(reg, dict) else {}}
    c['account'] = dict(acc) if isinstance(acc, dict) else {}
    c['account']['mode'] = 'virtual_' + model
    c['book'] = hold_book_view(root, model)
    c['your_plans'] = own['active'] if isinstance(own, dict) and 'active' in own else {}
    c['model_top10'] = csv_objects(os.path.join(main, 'screeners', model, 'reports', model + '_top10.csv'), 10)
    c['model_candidates'] = csv_objects(os.path.join(main, 'screeners', model, 'reports', model + '_candidates.csv'), 40)
    mpa = {}
    if isinstance(mp, dict) and isinstance(mp.get('active'), dict):
        for pid, v in mp['active'].items():
            mpa[pid] = {k: v[k] for k in ('product', 'status', 'rating', 'score', 'issued_price', 'entry_low',
                                          'entry_high', 'stop', 'targets', 'held', 'reasons', 'warnings', 'max_hold')
                        if isinstance(v, dict) and k in v}
    c['model_plans'] = mpa
    c['policy_mode'] = True
    c['policy'] = policy_view(root, model)
    lim = {k: c['policy']['caps'].get(k) for k in ('max_position_dollars', 'max_open_positions', 'max_total_exposure')}
    lim['hold_plan_max'] = HOLD_PLAN_MAX
    lim['note'] = "your own hold policy caps; a missing cap is no limit but the account's cash"
    c['limits'] = lim
    return c


def hold_listed(ctx: dict) -> list:
    """The coins a hold plan may name (sorted): the model's top 10, candidates and plans, and the coins the core holds or
    plans."""
    out = set()
    for k in ('model_top10', 'model_candidates'):
        for r in ctx.get(k) or []:
            if isinstance(r, dict) and isinstance(r.get('Product'), str):
                out.add(r['Product'])
    for k in ('model_plans', 'your_plans', 'book'):
        for v in (ctx.get(k) or {}).values():
            if isinstance(v, dict) and isinstance(v.get('product'), str):
                out.add(v['product'])
    return sorted(out)


def _pos_num(e: dict, k: str) -> float:
    v = e.get(k)
    return float(v) if isinstance(v, (int, float)) and not isinstance(v, bool) else 0.0


def check_hold_plan(decision, ctx: dict, caps) -> tuple:
    """(status, why, holds, notes): a hold_plan/1 {schema, day, model, holds [{product, dollars, stop, target, reason}]};
    the hold policy's caps applied (a hold over max_position_dollars cut to it, holds past max_open_positions or
    max_total_exposure left out)."""
    if not isinstance(decision, dict):
        return 'refused', 'no decision (missing or not JSON)', [], []
    if decision.get('schema') != SCHEMAS['hold_plan']:
        return 'refused', 'schema is not hold_plan/1', [], []
    if decision.get('day') != ctx['day']:
        return 'refused', 'day is not ' + ctx['day'], [], []
    if 'model' in decision and decision['model'] != ctx['model']:
        return 'refused', 'model is not ' + ctx['model'], [], []
    if not isinstance(decision.get('holds'), list):
        return 'refused', 'holds must be a list', [], []

    def cap(k):
        v = caps.get(k) if isinstance(caps, dict) else None
        return float(v) if isinstance(v, (int, float)) and not isinstance(v, bool) else 0.0
    listed, seen, holds, notes, total = set(hold_listed(ctx)), set(), [], [], 0.0
    for e in decision['holds']:
        if not isinstance(e, dict) or not isinstance(e.get('product'), str):
            notes.append('a hold without a product left out')
            continue
        p, bad = e['product'].strip().upper(), ''
        if not PRODUCT_RE.match(p):
            bad = 'not a product id'
        elif p not in listed:
            bad = "not on the model's lists, plans or your book"
        dl, st, tg = _pos_num(e, 'dollars'), _pos_num(e, 'stop'), _pos_num(e, 'target')
        if not bad and not dl > 0:
            bad = 'dollars must be a number above 0'
        if not bad and st < 0:
            bad = 'stop must be above 0'
        if not bad and st > 0 and tg > 0 and not st < tg:
            bad = 'needs stop < target'
        if bad:
            notes.append('%s left out: %s' % (p, bad))
            continue
        if p in seen:
            notes.append('%s listed twice, the first kept' % p)
            continue
        if len(holds) >= HOLD_PLAN_MAX:
            notes.append('more than %d holds, %s left out' % (HOLD_PLAN_MAX, p))
            continue
        if cap('max_open_positions') > 0 and len(holds) >= cap('max_open_positions'):
            notes.append('%s left out: your cap of %s positions' % (p, '%g' % cap('max_open_positions')))
            continue
        if cap('max_position_dollars') > 0 and dl > cap('max_position_dollars'):
            notes.append('%s cut to your cap of %.2f a position' % (p, cap('max_position_dollars')))
            dl = cap('max_position_dollars')
        if cap('max_total_exposure') > 0 and total + dl > cap('max_total_exposure') + 0.01:
            notes.append('%s left out: your exposure cap %.2f' % (p, cap('max_total_exposure')))
            continue
        seen.add(p)
        total += dl
        o = {'product': p, 'dollars': dl}
        if st > 0:
            o['stop'] = st
        if tg > 0:
            o['target'] = tg
        o['reason'] = e['reason'][:300] if isinstance(e.get('reason'), str) else ''
        holds.append(o)
    why = decision['reason'][:300] if isinstance(decision.get('reason'), str) else ''
    return 'applied', why, holds, notes


def write_hold_plans(root, model: str, holds: list, time_text: str) -> None:
    """The AI's hold plans into the core's plan book ({active, closed}, hold_trader.py's input): a coin it keeps holding
    keeps its plan id (its dollars, stop and target updated); a new coin, or one whose plan ended (sold at its stop or
    target, or closed), gets a new id; a coin it no longer names is closed (the hold trader sells it)."""
    path = hold_plans_path(root, model)
    cur = _load(path)
    cur = cur if isinstance(cur, dict) else {}
    if not isinstance(cur.get('active'), dict):
        cur['active'] = {}
    if not isinstance(cur.get('closed'), list):
        cur['closed'] = []
    book = _load(os.path.join(hold_dir(root, model), 'hold_book.json'))
    book = book if isinstance(book, dict) else {}
    stamp = ''.join(ch for ch in time_text[:19] if ch.isdigit())
    active, kept = {}, set()
    for h in holds:
        p, pid = h['product'], ''
        for k, v in cur['active'].items():
            if not isinstance(v, dict) or v.get('product') != p:
                continue
            be = book.get(k)
            ended = isinstance(be, dict) and (isinstance(be.get('exit_reason'), str) or isinstance(be.get('closed'), str))
            if not ended:
                pid = k
        if pid:
            pl = dict(cur['active'][pid])
        else:
            pid = 'ai-%s-%s-%s' % (model, p, stamp)
            pl = {'id': pid, 'issued': time_text, 'model': model, 'product': p}
        pl.update(status='OPEN', held=1.0, ai_dollars=h['dollars'], plan_time=time_text, stop=h.get('stop'),
                  target=h.get('target'), reason=h['reason'])
        active[pid] = pl
        kept.add(pid)
    for k, v in cur['active'].items():
        if k not in kept:
            c = dict(v)
            c.update(status='CLOSED', held=0.0, closed=time_text, close_reason="not in the AI's newest hold plan")
            cur['closed'].append(c)
    cur['closed'] = cur['closed'][-300:]
    cur['active'] = active
    cur['updated'] = time_text
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path + '.tmp', 'w', encoding='utf-8', newline='') as f:
        f.write(_dump1(cur))
    os.replace(path + '.tmp', path)


def record_hold_outcomes(root, main, core: str, model: str, time_text: str) -> int:
    """Every closed hold of the core written once into the shared lessons as an outcome (agent/outcomes_seen.json)."""
    b = _load(os.path.join(hold_dir(root, model), 'hold_book.json'))
    if not isinstance(b, dict):
        return 0
    sp = os.path.join(root, 'agent', 'outcomes_seen.json')
    seen = _load(sp)
    seen = seen if isinstance(seen, dict) else {}
    n = 0
    os.makedirs(os.path.dirname(lessons_path(main)), exist_ok=True)
    with open(lessons_path(main), 'a', encoding='utf-8', newline='') as f:
        for pid, e in b.items():
            if not isinstance(e, dict) or not isinstance(e.get('closed'), str) or not _n(e, 'bought') > 0:
                continue
            key = 'hold|%s|%s' % (model, pid)
            if key in seen:
                continue
            net = _n(e, 'proceeds') - _n(e, 'cost') - _n(e, 'fees')
            prod = e['product'] if isinstance(e.get('product'), str) else ''
            res = 'Win' if net > 0 else 'Loss'
            text = '%s hold %s %s: cost %.2f, proceeds %.2f, net %.2f (%s)' % (
                'TAM' if model == 'tam' else 'FAM', prod, res, _n(e, 'cost'), _n(e, 'proceeds'), net,
                e['exit_reason'] if isinstance(e.get('exit_reason'), str) else 'closed')
            f.write(_compact({'time': time_text, 'core': core, 'point': 'outcome', 'kind': 'outcome', 'model': model,
                              'product': prod, 'result': res, 'net': _round2(net), 'text': text}) + '\n')
            seen[key] = time_text
            n += 1
    if n:
        _write_seen(root, sp, seen)
    return n


def tune_context(root, main, now: datetime.datetime) -> dict:
    """The nightly review's context: the day's results, the self-tune settings now and their ranges."""
    c = context('nightly_tune', root, main, now)
    del c['picks']
    c['limits'] = limits(root)
    c['settings'] = tune_settings(root, main)
    c['ranges'] = {k: [float(lo), float(hi)] for k, (lo, hi) in SELF_TUNE_RANGES}
    c['self_tune'] = self_tune_on(root)
    return c


def write_context(root, point, now: datetime.datetime, payload: dict, suffix: str = '') -> tuple:
    d = folder(root, payload['day'])
    os.makedirs(d, exist_ok=True)
    stem = '%s_%s%s' % (point, now.strftime('%H%M'), suffix)
    cpath = os.path.join(d, stem + '.context.json')
    payload = dict(payload, decision_file=stem + '.json', context_file=stem + '.context.json')
    with open(cpath, 'w') as f:
        f.write(json.dumps(payload, indent=1) + '\n')
    return cpath, os.path.join(d, stem + '.json')


def check(decision, ctx: dict) -> tuple:
    """(status, why, drops): a pick_review/1 for the context's day naming only listed products."""
    if not isinstance(decision, dict):
        return 'refused', 'no decision (missing or not JSON)', {}
    if decision.get('schema') != SCHEMAS['pick_review']:
        return 'refused', 'schema is not %s' % SCHEMAS['pick_review'], {}
    if decision.get('day') != ctx['day']:
        return 'refused', 'day %r is not %s' % (decision.get('day'), ctx['day']), {}
    listed = {p['Product'] for p in ctx['picks']}
    drops = {}
    for x in decision.get('drop') or []:
        if not isinstance(x, dict) or not isinstance(x.get('product'), str):
            return 'refused', 'a drop without a product', {}
        if x['product'] not in listed:
            return 'refused', '%s is not on the list' % x['product'], {}
        drops[x['product']] = str(x.get('reason') or '')[:200]
    keep = decision.get('keep') or []
    if not isinstance(keep, list) or any(k not in listed for k in keep):
        return 'refused', 'keep names a product not on the list', {}
    return 'applied', str(decision.get('reason') or '')[:300], drops


def setting_on(ctx: dict, k: str) -> bool:
    """A boolean key of the context's your_settings (a policy core's trade settings), False when missing."""
    ys = ctx.get('your_settings')
    return isinstance(ys, dict) and ys.get(k) is True


def check_trade_plan(decision, ctx: dict) -> tuple:
    """(status, why, entries, notes): a trade_plan/1 for the context's day, side long, entries a list. Each entry
    {product (on the picks or the candidates), buy, stop, target (prices above 0, stop < buy < target), reason}; a bad
    entry is left out with a note, the rest stands; up to TRADE_PLAN_MAX."""
    if not isinstance(decision, dict):
        return 'refused', 'no decision (missing or not JSON)', [], []
    if decision.get('schema') != SCHEMAS['trade_plan']:
        return 'refused', 'schema is not %s' % SCHEMAS['trade_plan'], [], []
    if decision.get('day') != ctx['day']:
        return 'refused', 'day %r is not %s' % (decision.get('day'), ctx['day']), [], []
    # ai_shorts (12/09): a core whose owner turned shorts on may also plan shorts ("side" long, short or both)
    shorts = setting_on(ctx, 'ai_shorts')
    side = decision.get('side', 'long')
    if side != 'long' and not (shorts and side in ('short', 'both')):
        return 'refused', 'side must be long, short or both' if shorts else 'side must be long', [], []
    if not isinstance(decision.get('entries'), list):
        return 'refused', 'entries must be a list', [], []
    # ai_no_rules (owner 12/08: "no rules, restrictions, or limits"): any Coinbase product, any number of entries
    free_ai = setting_on(ctx, 'ai_no_rules')
    perps = {x for x in ctx.get('short_products') or [] if isinstance(x, str)} \
        if isinstance(ctx.get('short_products'), list) else set()
    listed = {p['Product'] for p in ctx['picks']} | {p['Product'] for p in ctx.get('candidates') or []} | \
        {p for p in ctx.get('today_list') or [] if isinstance(p, str)}
    entries, notes, seen = [], [], set()
    for e in decision['entries']:
        if not isinstance(e, dict) or not isinstance(e.get('product'), str):
            notes.append('an entry without a product left out')
            continue
        p = e['product'].strip().upper()
        nums, bad = {}, ''
        is_short = e.get('side') == 'short'
        if 'side' in e and e['side'] != 'long' and not is_short:
            notes.append('%s left out: side must be long or short' % p)
            continue
        if is_short:                        # a short (12/09): sell, stop, target with target < sell < stop
            if not shorts:
                notes.append('%s left out: shorts are off for this core (ai_shorts)' % p)
                continue
            if not PRODUCT_RE.match(p):
                bad = 'not a product id'
            elif p not in perps:
                bad = 'no Coinbase perpetual future to short it with'
            cover = e.get('cover') is True
            if not bad and not cover:
                for k in ('sell', 'stop', 'target'):
                    v = e.get(k)
                    if not isinstance(v, (int, float)) or isinstance(v, bool) or not v > 0:
                        bad = bad or '%s must be a price above 0' % k
                    else:
                        nums[k] = float(v)
                if not bad and not nums['target'] < nums['sell'] < nums['stop']:
                    bad = 'a short needs target < sell < stop'
            if bad:
                notes.append('%s short left out: %s' % (p, bad))
                continue
            if p in seen:
                notes.append('%s listed twice, the first kept' % p)
                continue
            if not free_ai and len(entries) >= TRADE_PLAN_MAX:
                notes.append('more than %d entries, %s left out' % (TRADE_PLAN_MAX, p))
                continue
            seen.add(p)
            o = {'product': p, 'side': 'short'}
            if cover:
                o['cover'] = True
            else:
                o.update(sell=nums['sell'], stop=nums['stop'], target=nums['target'])
            o['reason'] = str(e.get('reason') or '')[:200] if isinstance(e.get('reason'), str) else ''
            for k, what in (('dollars', 'sized by the short book'), ('hold_hours', 'held to its stop or target')):
                if not cover and k in e:
                    v = e[k]
                    if isinstance(v, (int, float)) and not isinstance(v, bool) and v > 0:
                        o[k] = float(v)
                    else:
                        notes.append('%s: %s must be a number above 0, left out (%s)' % (p, k, what))
            entries.append(o)
            continue
        if not PRODUCT_RE.match(p):
            bad = 'not a product id'
        elif not free_ai and p not in listed:
            bad = 'not on the picks, the candidates or the today list' if 'today_list' in ctx else \
                'not on the picks or the candidates'
        for k in ('buy', 'stop', 'target'):
            v = e.get(k)
            if not isinstance(v, (int, float)) or isinstance(v, bool) or not v > 0:
                bad = bad or '%s must be a price above 0' % k
            else:
                nums[k] = float(v)
        if not bad and not nums['stop'] < nums['buy'] < nums['target']:
            bad = 'needs stop < buy < target'
        if bad:
            notes.append('%s left out: %s' % (p, bad))
            continue
        if p in seen:
            notes.append('%s listed twice, the first kept' % p)
            continue
        if not free_ai and len(entries) >= TRADE_PLAN_MAX:
            notes.append('more than %d entries, %s left out' % (TRADE_PLAN_MAX, p))
            continue
        seen.add(p)
        o = {'product': p, 'buy': nums['buy'], 'stop': nums['stop'], 'target': nums['target'],
             'reason': str(e.get('reason') or '')[:200]}
        if 'dollars' in e:          # 11/27: the entry's own size in USD (a policy core; the trader keeps it within caps)
            dl = e['dollars']
            if isinstance(dl, (int, float)) and not isinstance(dl, bool) and dl > 0:
                o['dollars'] = float(dl)
            else:
                notes.append('%s: dollars must be a number above 0, left out (sized by the trader)' % p)
        entries.append(o)
    return 'applied', str(decision.get('reason') or '')[:300], entries, notes


def last_run(root, day: str, point: str):
    """The time text of the point's newest run today (decisions.jsonl), None without one."""
    try:
        lines = open(os.path.join(folder(root, day), 'decisions.jsonl'), encoding='utf-8').read().splitlines()
    except OSError:
        return None
    for line in reversed(lines):
        try:
            r = json.loads(line)
        except ValueError:
            continue
        if isinstance(r, dict) and r.get('point') == point and isinstance(r.get('time'), str):
            return r['time']
    return None


def _call_agent(cfg, prompt, cpath, dpath, stamp, claude_runner=None) -> dict:
    if claude_runner:
        return claude_runner(cfg, prompt, cpath, dpath)
    if cfg['backend'] == 'api':
        try:
            return run_api(cfg, prompt, cpath, dpath)
        except Exception as error:   # noqa: BLE001 - the run is refused, the core trades on without it
            return {'backend': 'api', 'ok': False, 'why': 'api: %s' % str(error)[:200]}
    try:
        return run_cli(cfg, prompt, cpath, dpath, stamp)
    except Exception as error:   # noqa: BLE001
        return {'backend': cfg['backend'], 'ok': False, 'why': str(error)[:200]}


def run_hold(cname, root, main, cfg, now, at=None, model='', claude_runner=None) -> dict:
    """hold_plan (a policy core's TAM / FAM agent, at the model's own run times: no windows, the day's cost cap)."""
    if model not in ('tam', 'fam'):
        return {'status': 'refused', 'why': 'hold_plan needs --model tam or fam'}
    if not cfg['own_trades'] or not policy_on(root):
        return {'status': 'skipped',
                'why': 'core %s is not an AI policy core (own_trades, etc/agent_policy.on)' % cname}
    et = now.isoformat()
    day = et[:10]
    fold = folder(root, day)
    why = killed(root) or cost_cap(cfg, fold)
    if why:
        return {'status': 'skipped', 'why': why}
    record_hold_outcomes(root, main, cname, model, et)
    record_outcomes(root, main, cname, et)
    ctx = hold_context(root, main, model, et)
    d = os.path.abspath(fold)
    os.makedirs(d, exist_ok=True)
    stem = 'hold_plan_%s_%s%s' % (model, et[11:13], et[14:16])
    ctx['decision_file'], ctx['context_file'] = stem + '.json', stem + '.context.json'
    cpath, dpath = os.path.join(d, stem + '.context.json'), os.path.join(d, stem + '.json')
    with open(cpath, 'w', encoding='utf-8', newline='') as f:
        f.write(_dump1(ctx))
    idir = os.path.join(d, 'inputs')
    os.makedirs(idir, exist_ok=True)
    for name, text in (('agent_lessons.jsonl', _tail_lines(lessons_path(main), 80)),
                       ('feedback_%s.json' % model,
                        _dump1({'model': model, 'book': ctx['book'], 'account': ctx['account'],
                                'note': 'your own holds: what each cost, what it brought back, what is still held'})),
                       ('news_by_product.json', news_by_product(main, day, hold_listed(ctx)))):
        with open(os.path.join(idir, name), 'w', encoding='utf-8', newline='') as f:
            f.write(text)
    prompt = open(os.path.join(prompts_dir(), 'hold_plan_policy.md'), encoding='utf-8').read()
    stamp = at or et
    res = _call_agent(cfg, prompt, cpath, dpath, stamp, claude_runner)
    record_cost(fold, 'hold_plan', res, stamp)
    rec = {'time': et, 'point': 'hold_plan', 'model': model, 'decision': stem + '.json'}
    dec = _load(dpath)
    if res.get('ok'):
        status, why2, holds, notes = check_hold_plan(dec, ctx, ctx['policy']['caps'])
    else:
        status, why2, holds, notes = 'refused', res.get('why') or 'rc %s' % res.get('rc'), [], []
    rec.update(status=status, why=why2, holds=holds, notes=notes)
    if status == 'applied':
        pn = []
        pc = apply_policy(root, dec, 'hold_plan_' + model, et, pn, model)
        if pc:
            rec['policy'] = pc
        rec['notes'] += pn
        if pc:                          # the caps the AI just wrote apply to this plan's holds too
            _, _, h2, n2 = check_hold_plan(dec, ctx, load_policy(root, model)['caps'])
            holds = h2
            rec['holds'] = h2
            rec['notes'] += n2
        write_hold_plans(root, model, holds, et)
        ls = parse_lessons(dec, rec['notes'])
        if ls:
            rec['lessons'] = ls
            share_lessons(main, cname, 'hold_plan_' + model, ls, et)
    if res.get('cost_usd') is not None:
        rec['cost_usd'] = res['cost_usd']
    with open(os.path.join(fold, 'decisions.jsonl'), 'a', encoding='utf-8', newline='') as f:
        f.write(json.dumps(rec, ensure_ascii=False) + '\n')
    return rec


def run(name=None, now=None, env=None, claude_runner=None, at=None, point=None, due=False, model='',
        event=False) -> dict:
    cname, root, m = R.resolve(name, env)
    cfg = agent_config(m)
    main = R.main_data_dir(env)
    prod = cname == R.load_registry(main)['production']
    point = point or ('trade_plan' if cfg['own_trades'] else 'pick_review')
    if not cfg['enabled']:
        return {'status': 'off', 'why': 'core %s has no agent (core.json agent.enabled)' % cname}
    if (prod or m.get('run_mode') != 'virtual') and cfg.get('live_ok') is not True:
        return {'status': 'refused', 'why': 'the agent runs only on a dev core in virtual mode (live_ok: the owner only)'}
    if point == 'hold_plan':
        now = (now or datetime.datetime.now(datetime.timezone.utc).astimezone(
            __import__('zoneinfo').ZoneInfo('America/New_York')).replace(tzinfo=None)).replace(microsecond=0)
        return run_hold(cname, root, main, cfg, now, at, model, claude_runner)
    if point not in POINTS:
        return {'status': 'refused', 'why': 'unknown point %s' % point}
    if (point != 'pick_review') != cfg['own_trades']:
        return {'status': 'skipped', 'why': 'core %s runs %s' % (cname, 'trade_plan' if cfg['own_trades'] else 'pick_review')}
    now = now or datetime.datetime.now(datetime.timezone.utc).astimezone(
        __import__('zoneinfo').ZoneInfo('America/New_York')).replace(tzinfo=None)
    now = now.replace(microsecond=0)
    day = now.date().isoformat()
    fold = folder(root, day)
    why = killed(root) or (outside_windows(cfg, now.strftime('%H:%M')) if point != 'nightly_tune' else '') or \
        cost_cap(cfg, fold)                  # the nightly review runs after the day, outside the windows
    if not why and due and point == 'trade_plan':
        last = last_run(root, day, point)
        every = every_at(cfg, now.strftime('%H:%M'))
        if last and (now - datetime.datetime.fromisoformat(last)).total_seconds() < every * 60 - DUE_SLACK_SEC:
            why = 'not due (every %d min, last %s)' % (every, last[11:16])
    if not why and due and point == 'nightly_tune':
        last = last_run(root, day, point)
        if last:
            why = 'not due (once a day, done at %s)' % last[11:16]
    if why:
        return {'status': 'skipped', 'why': why}
    pol = point != 'pick_review' and policy_on(root)
    if pol:                                     # every closed trade into the shared lessons first
        record_outcomes(root, main, cname, now.isoformat())
    ctx = tune_context(root, main, now) if point == 'nightly_tune' else context(point, root, main, now)
    if pol:
        policy_context(ctx, root, main)
    if pol and point == 'trade_plan' and setting_on(ctx, 'ai_shorts'):   # 12/09: the owner turned shorts on
        record_short_outcomes(root, main, cname, now.isoformat())
        ctx['short_products'] = perp_products(main)
        ctx['short_book'] = short_book_view(root)
    if point == 'trade_plan' and os.path.exists(os.path.join(root, 'etc', 'today_list.json')):
        ctx['today_list'] = today_list(root)    # the core's today list, when it has one
    if point == 'pick_review' and not ctx['picks']:
        return {'status': 'skipped', 'why': 'no picks'}
    suffix = ''
    if event and point == 'trade_plan':     # an OSA bus event woke this run (12/08, the managers' event_wake job)
        last = last_run(root, day, point)
        after = time.time() - 3600.0
        if last:
            after = max(after, time.time() - (now - datetime.datetime.fromisoformat(last)).total_seconds())
        evs = osa_bus_events(after, 30)
        if cfg['event_crypto_only'] and not any(crypto_event(e) for e in evs):   # stock-only events: no model run
            return {'time': now.isoformat(), 'point': point, 'trigger': 'osa_event_bus', 'status': 'skipped',
                    'why': 'no crypto or macro item in the %d new OSA events (event_crypto_only)' % len(evs)}
        ctx['trigger'] = {'kind': 'osa_event_bus', 'events': evs,
                          'note': 'this run was started by new OSA event bus events, not by the timer'}
        suffix = '_%sev' % now.strftime('%S')
    cpath, dpath = write_context(root, point, now, ctx, suffix)
    if point != 'pick_review':
        copy_inputs(root, main, day, fold)
        copy_feedback_inputs(root, main, day, fold, ctx)
    prompt = open(os.path.join(prompts_dir(), point + ('_policy' if pol else '') + '.md'), encoding='utf-8').read()
    stamp = at or now.isoformat()
    res = _call_agent(cfg, prompt, cpath, dpath, stamp, claude_runner)
    record_cost(fold, point, res, stamp)
    rec = {'time': now.isoformat(), 'point': point, 'decision': os.path.basename(dpath)}
    if event and point == 'trade_plan':
        rec['trigger'] = 'osa_event_bus'
    if point == 'trade_plan':
        status, why2, entries, notes = check_trade_plan(_load(dpath), ctx) if res.get('ok') else \
            ('refused', res.get('why') or 'rc %s' % res.get('rc'), [], [])
        rec.update(status=status, why=why2, entries=entries, notes=notes)
        dec = _load(dpath)
        # 11/27: a plan's own settings go through the self-tune at once, and a policy core's plan may revise its policy
        if status == 'applied' and isinstance(dec, dict) and isinstance(dec.get('settings'), list) and dec['settings']:
            props = parse_proposals(dec['settings'], rec['notes'], self_tune_any_on(root))
            if props:
                rec['self_tune'] = self_tune(root, main, props, now.isoformat(), fold)
        if status == 'applied' and pol:
            pn = []
            pc = apply_policy(root, dec, point, now.isoformat(), pn)
            if pc:
                rec['policy'] = pc
            rec['notes'] += pn
        # 12/21: the plan's research log entries ({name, hypothesis, how, status, result}, up to 10) into
        # agent/experiments.jsonl
        if res.get('ok') and isinstance(dec, dict) and isinstance(dec.get('experiments'), list):
            n = 0
            with open(experiments_path(root), 'a', encoding='utf-8', newline='') as f:
                for x in dec['experiments']:
                    if not isinstance(x, dict):
                        continue
                    n += 1
                    if n > 10:
                        continue
                    y = {'time': now.isoformat()}
                    for k in ('name', 'hypothesis', 'how', 'status', 'result'):
                        if isinstance(x.get(k), str):
                            y[k] = x[k][:600]
                    if len(y) > 1:
                        f.write(_compact(y) + '\n')
            rec['experiments'] = n
    elif point == 'nightly_tune':
        status, why2, proposals, notes = check_tune(_load(dpath), ctx, self_tune_any_on(root)) if res.get('ok') else \
            ('refused', res.get('why') or 'rc %s' % res.get('rc'), [], [])
        rec.update(status=status, why=why2, proposals=proposals, notes=notes)
        if status == 'applied':
            rec['self_tune'] = self_tune(root, main, proposals, now.isoformat(), fold)
        if status == 'applied' and pol:
            pn = []
            pc = apply_policy(root, _load(dpath), point, now.isoformat(), pn)
            if pc:
                rec['policy'] = pc
            rec['notes'] += pn
    else:
        status, why2, drops = check(_load(dpath), ctx) if res.get('ok') else \
            ('refused', res.get('why') or 'rc %s' % res.get('rc'), {})
        rec.update(status=status, why=why2, drops=drops)
    if point != 'pick_review' and rec['status'] == 'applied':   # the decision's lessons, shared by every AI core
        ls = parse_lessons(_load(dpath), rec['notes'])
        if ls:
            rec['lessons'] = ls
            share_lessons(main, cname, point, ls, now.isoformat())
    if res.get('cost_usd') is not None:
        rec['cost_usd'] = res['cost_usd']
    with open(os.path.join(fold, 'decisions.jsonl'), 'a') as f:
        f.write(json.dumps(rec) + '\n')
    return rec


def decision_drops(root, day: str, now_ts: float) -> dict:
    """{product: reason} of the newest applied pick_review of the day, when its file is FRESH_MIN or newer."""
    d = folder(root, day)
    try:
        lines = open(os.path.join(d, 'decisions.jsonl'), encoding='utf-8').read().splitlines()
    except OSError:
        return {}
    for line in reversed(lines):
        try:
            r = json.loads(line)
        except ValueError:
            continue
        if not isinstance(r, dict) or r.get('status') != 'applied' or r.get('point', 'pick_review') != 'pick_review':
            continue
        try:
            age = now_ts - os.path.getmtime(os.path.join(d, str(r.get('decision'))))
        except OSError:
            return {}
        if age > FRESH_MIN * 60:
            return {}
        drops = r.get('drops')
        return {str(k): str(v) for k, v in drops.items()} if isinstance(drops, dict) else {}
    return {}


def plan_entries(root, day: str) -> list:
    """The entries of the newest applied trade_plan of the day ([] without one): it lasts all day."""
    try:
        lines = open(os.path.join(folder(root, day), 'decisions.jsonl'), encoding='utf-8').read().splitlines()
    except OSError:
        return []
    for line in reversed(lines):
        try:
            r = json.loads(line)
        except ValueError:
            continue
        if isinstance(r, dict) and r.get('point') == 'trade_plan' and r.get('status') == 'applied':
            e = r.get('entries')
            e = e if isinstance(e, list) else []
            for x in e:                     # 11/27: the plan each entry came from (a policy core's re-entry)
                if isinstance(x, dict):
                    x['plan_time'] = r['time'] if isinstance(r.get('time'), str) else ''
            return e
    return []


def plan_rows(root, day: str, cfg: dict, base_rows: list) -> list:
    """An ai_trader core's plan rows: its agent's newest applied trade plan of the day as day trade rows (the CIP row
    of the product as the base when it has one; Model ai_trader, full size). [] with the agent off or killed: the
    core never falls back to the CIP list (oca_prod agent.h plan_rows)."""
    if not cfg.get('enabled') or killed(root):
        return []
    base = {}
    for r in base_rows or ():
        p = str(r.get('Product') or '').upper()
        if p and p not in base:
            base[p] = r
    out = []
    for rank, e in enumerate(plan_entries(root, day), 1):
        if not isinstance(e, dict):
            continue
        if e.get('side') == 'short':        # shorts go to the short book (oca_winter), not the trader
            continue
        try:
            p, buy, stop, target = str(e['product']), float(e['buy']), float(e['stop']), float(e['target'])
        except (KeyError, TypeError, ValueError):
            continue
        if not stop < buy < target:
            continue
        row = dict(base.get(p) or {})
        row.update({'Product': p, 'Model': 'ai_trader', 'DT_Rank': rank, 'Trading_Day': day, 'Direction': 'Bullish',
                    'Entry_Style': 'Full size', 'Entry_State': 'AI trade plan', 'Entry_Note': str(e.get('reason') or ''),
                    'Buy_Start': buy, 'Add_Price': buy, 'Average_Entry': buy, 'Stop_Exit': stop,
                    'Sell_Target_1': target, 'Sell_Target_2': target, 'Sell_Target_3': target, 'Sell_Target_4': target,
                    'Reward_Risk': round((target - buy) / (buy - stop), 2), 'Size_Factor': 1.0})
        if policy_on(root):             # a policy core: the plan it came from and the AI's own dollars
            row['AI_Plan'] = e['plan_time'] if isinstance(e.get('plan_time'), str) else ''
            dl = e.get('dollars')
            if isinstance(dl, (int, float)) and not isinstance(dl, bool) and dl > 0:
                row['AI_Dollars'] = float(dl)
        row.setdefault('Reference_Price', buy)
        out.append(row)
    return out


def main(argv=None):
    import argparse
    p = argparse.ArgumentParser(prog='python3 -m oca_cores.agent')
    p.add_argument('cmd', choices=['run'])
    p.add_argument('--core', default=None)
    p.add_argument('--point', choices=POINTS, default=None, help='default: trade_plan for an own_trades core')
    p.add_argument('--due', action='store_true', help='trade_plan: only when every_min has passed since the last')
    p.add_argument('--at', default=None, help='tests: the US Eastern time YYYY-MM-DDTHH:MM:SS')
    p.add_argument('--model', default='', help='hold_plan: tam or fam')
    p.add_argument('--event', action='store_true', help='trade_plan: an OSA event bus wake (the new events in the context)')
    args = p.parse_args(argv)
    now = datetime.datetime.fromisoformat(args.at) if args.at else None
    r = run(args.core, now, at=args.at, point=args.point, due=args.due, model=args.model, event=args.event)
    print(json.dumps(r))
    return 0 if r['status'] in ('applied', 'off', 'skipped') else 1


if __name__ == '__main__':
    raise SystemExit(main())
