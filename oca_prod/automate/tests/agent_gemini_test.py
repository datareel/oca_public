#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
agent_gemini_test.py: automate/oca_agent_gemini.py against a stand-in Gemini API (a local HTTP server, through
GEMINI_BASE_URL), then through cpp/bin/oca_cores agent (backend command) on a scratch core: the request (model, key
in the x-goog-api-key header only, the prompt, the context and the inputs), the decision file, the cost line, and
the failures (no key, HTTP error, a reply that is not JSON). The key never shows in stdout, stderr, runs.log or
decisions.jsonl.

  agent_gemini_test.py --dir SCRATCH

Writes only under SCRATCH. Exit 0 = all passed.
"""

import argparse
import http.server
import json
import os
os.environ['OCA_KEYS_DB'] = '/nonexistent/oca_keys.ehd'   # never the person's own keys store (oca_keys)
import shutil
import subprocess
import sys
import threading

HERE = os.path.dirname(os.path.abspath(__file__))
ap = argparse.ArgumentParser()
ap.add_argument('--dir', required=True)
ap.add_argument('--bin', default=os.path.join(HERE, '../../cpp/bin/oca_cores'))
a = ap.parse_args()
WRAP = os.path.abspath(os.path.join(HERE, '..', 'oca_agent_gemini.py'))
KEY = 'TEST-gemini-key-0123456789'
seen = []
reply = {'status': 200, 'text': ''}


class H(http.server.BaseHTTPRequestHandler):
    def do_POST(self):
        body = json.loads(self.rfile.read(int(self.headers['content-length'])))
        seen.append({'path': self.path, 'key': self.headers.get('x-goog-api-key'), 'body': body})
        if reply['status'] == 'slow':
            import time
            time.sleep(1.5)
            return
        if reply['status'] != 200:
            self.send_response(reply['status'])
            self.end_headers()
            self.wfile.write(b'{"error": "quota"}')
            return
        out = {'candidates': [{'content': {'parts': [{'text': 'thinking...', 'thought': True}, {'text': reply['text']}]}}],
               'usageMetadata': {'promptTokenCount': 20000, 'candidatesTokenCount': 1500, 'thoughtsTokenCount': 500}}
        self.send_response(200)
        self.send_header('content-type', 'application/json')
        self.end_headers()
        self.wfile.write(json.dumps(out).encode())

    def log_message(self, *x):
        pass


srv = http.server.ThreadingHTTPServer(('127.0.0.1', 0), H)
threading.Thread(target=srv.serve_forever, daemon=True).start()
BASE = 'http://127.0.0.1:%d/v1beta' % srv.server_port
bad = 0


def check(ok, what):
    global bad
    print('%s: %s' % ('ok' if ok else 'FAIL', what))
    bad += 0 if ok else 1


shutil.rmtree(a.dir, ignore_errors=True)
d = os.path.join(a.dir, 'day')
os.makedirs(os.path.join(d, 'inputs'))
ctx = os.path.join(d, 'trade_plan_1000.context.json')
json.dump({'point': 'trade_plan', 'day': '2026-11-25', 'picks': [{'Product': 'AAA-USD'}]}, open(ctx, 'w'))
open(os.path.join(d, 'inputs', 'market_regime.json'), 'w').write('{"state": "winter"}')
open(os.path.join(d, 'inputs', 'empty.json'), 'w').write('  \n')
dec = os.path.join(d, 'trade_plan_1000.json')
plan = {'schema': 'trade_plan/1', 'day': '2026-11-25', 'side': 'long', 'entries': [], 'reason': 'winter'}
env = dict(os.environ, GEMINI_BASE_URL=BASE, GEMINI_API_KEY=KEY, GEMINI_RETRY_WAITS='0.1,0.1')
argv = [sys.executable, WRAP, '--model', 'gemini-test', '--price-in', '0.3', '--price-out', '2.5', 'PROMPT TEXT', ctx, dec]

reply['text'] = '```json\n' + json.dumps(plan) + '\n```'
r = subprocess.run(argv, env=env, capture_output=True, text=True)
q = seen[-1]
check(r.returncode == 0 and json.load(open(dec)) == plan, 'a fenced JSON reply is written as the decision file')
check(json.loads(r.stdout) == {'model': 'gemini-test', 'tokens': {'in': 20000, 'out': 2000}, 'total_cost_usd': 0.011},
      'stdout: the cost at the given prices (thinking tokens count as output)')
check(q['path'] == '/v1beta/models/gemini-test:generateContent' and q['key'] == KEY, 'the model in the path, the key in the header')
u = q['body']['contents'][0]['parts'][0]['text']
check(q['body']['systemInstruction']['parts'][0]['text'] == 'PROMPT TEXT' and '"AAA-USD"' in u and
      'Input inputs/market_regime.json:\n{"state": "winter"}' in u and 'empty.json' not in u and
      q['body']['generationConfig']['responseMimeType'] == 'application/json',
      'the prompt as the system instruction; the context and the non-empty inputs in the user message')
check(KEY not in r.stdout + r.stderr and KEY not in json.dumps(q['body']), 'the key is nowhere but the header')

os.remove(dec)
r = subprocess.run(argv, env={k: v for k, v in env.items() if k != 'GEMINI_API_KEY'}, capture_output=True, text=True)
check(r.returncode == 2 and not os.path.exists(dec) and 'GEMINI_API_KEY' in r.stderr, 'no key: exit 2, no decision')
reply['status'] = 429
n0 = len(seen)
r = subprocess.run(argv, env=env, capture_output=True, text=True)
check(r.returncode == 1 and not os.path.exists(dec) and 'HTTP 429' in r.stderr and KEY not in r.stderr and len(seen) - n0 == 3,
      'a rate limit (429): retried twice, then exit 1')
reply['status'] = 'slow'
n0 = len(seen)
r = subprocess.run(argv[:2] + ['--timeout', '0.5'] + argv[2:], env=env, capture_output=True, text=True)
check(r.returncode == 1 and r.stderr.count('timed out, retry') == 2 and len(seen) - n0 == 3, 'a timeout: retried twice, then exit 1')
reply['status'] = 400
n0 = len(seen)
r = subprocess.run(argv, env=env, capture_output=True, text=True)
check(r.returncode == 1 and 'HTTP 400' in r.stderr and len(seen) - n0 == 1, 'another HTTP error: no retry, exit 1')
reply['status'], reply['text'] = 200, 'I think you should buy'
r = subprocess.run(argv, env=env, capture_output=True, text=True)
check(r.returncode == 1 and not os.path.exists(dec) and json.loads(r.stdout).get('total_cost_usd') == 0.011,
      'a reply that is not JSON: exit 1, the cost still on stdout')

# through oca_cores agent: backend command, auth api_key, key_env GEMINI_API_KEY
main = os.path.join(a.dir, 'main')
root = os.path.join(main, 'cores', 'gemini_ai_trader')
os.makedirs(os.path.join(root, 'screeners', 'cip', 'reports'))
json.dump({'version': 1, 'production': 'public', 'cores': {'public': {}, 'gemini_ai_trader': {}}},
          open(os.path.join(main, 'cores', 'registry.json'), 'w'))
json.dump({'name': 'gemini_ai_trader', 'agent': {
    'enabled': True, 'own_trades': True, 'backend': 'command', 'auth': 'api_key', 'key_env': 'GEMINI_API_KEY',
    'key_file': os.path.join(a.dir, 'no_key_file'), 'reply': 'file', 'timeout_sec': 60, 'max_cost_usd_per_day': 2,
    'command': [WRAP, '--model', 'gemini-test', '--price-in', '0.3', '--price-out', '2.5', '{prompt}', '{context_file}',
                '{decision_file}']}}, open(os.path.join(root, 'core.json'), 'w'))
open(os.path.join(root, 'screeners', 'cip', 'reports', 'cip_daytrade_top10.csv'), 'w').write(
    'Product,Day_Trade_Score,Buy_Start,Stop_Exit,Sell_Target_1\nAAA-USD,60,1.0,0.9,1.3\n')
plan = {'schema': 'trade_plan/1', 'day': '2026-11-25', 'side': 'long', 'reason': 'one setup',
        'entries': [{'product': 'AAA-USD', 'buy': 1.0, 'stop': 0.93, 'target': 1.16, 'reason': 'base'}]}
reply['text'] = json.dumps(plan)
cenv = {k: v for k, v in env.items() if k not in ('OCA_CORE', 'OCA_CORE_MAIN_DATA')}
cenv['OCA_DATA'] = main
r = subprocess.run([a.bin, 'agent', '--core', 'gemini_ai_trader', '--at', '2026-11-25T10:00:00'], env=cenv, capture_output=True, text=True)
rec = json.loads(r.stdout or 'null') or {}
fold = os.path.join(root, 'agent', '2026-11-25')
costs = open(os.path.join(fold, 'costs.jsonl')).read() if os.path.exists(os.path.join(fold, 'costs.jsonl')) else ''
check(r.returncode == 0 and rec.get('status') == 'applied' and rec.get('entries', [{}])[0].get('product') == 'AAA-USD' and
      rec.get('cost_usd') == 0.011 and '"backend":"command"' in costs, 'oca_cores agent: applied, the cost in costs.jsonl')
logs = ''.join(open(os.path.join(fold, f)).read() for f in os.listdir(fold) if os.path.isfile(os.path.join(fold, f)))
check(KEY not in logs + r.stdout + r.stderr, 'the key is in no file of the agent folder')
r = subprocess.run([a.bin, 'agent', '--core', 'gemini_ai_trader', '--at', '2026-11-25T10:20:00'],
                   env={k: v for k, v in cenv.items() if k != 'GEMINI_API_KEY'}, capture_output=True, text=True)
rec = json.loads(r.stdout or 'null') or {}
check(rec.get('status') == 'refused' and 'no API key' in rec.get('why', ''), 'oca_cores agent without the key: refused, no call')
srv.shutdown()
print('agent gemini test: %d failed' % bad)
sys.exit(1 if bad else 0)
