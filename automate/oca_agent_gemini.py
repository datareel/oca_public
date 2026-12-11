#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
oca_agent_gemini.py: the Gemini plug-in of OCA's AI agent cores (python/oca_cores/agent.py backend "command", reply
"file"; docs/agents/oca_ai_trader.md; oca_prod automate/oca_agent_gemini.py is the same program). One Gemini API
generateContent request, no tools: the prompt as the system instruction, the context file and the judgment inputs
(inputs/ next to it) as the user message, a JSON reply. The reply is written to the decision file; stdout is one JSON
line {"total_cost_usd", "model", "tokens"} so the runner records the run's cost in agent/<day>/costs.jsonl.

  oca_agent_gemini.py --model MODEL [--price-in USD_PER_MTOK --price-out USD_PER_MTOK] [--timeout SEC]
                      PROMPT CONTEXT_FILE DECISION_FILE

core.json (gemini_ai_trader):
  "agent": {"enabled": true, "own_trades": true, "backend": "command", "auth": "api_key", "key_env": "GEMINI_API_KEY",
            "reply": "file", "command": ["<oca_public>/automate/oca_agent_gemini.py", "--model", "...", "--price-in", "...",
            "--price-out", "...", "{prompt}", "{context_file}", "{decision_file}"], ...}

The key comes only from the GEMINI_API_KEY environment variable (the runner hands it over from key_env; the
secrets database record "gemini" through automate/oca_keys.sh) and goes only into the request header. It is never
written, printed or logged. GEMINI_BASE_URL overrides the endpoint (tests). Exit 0 = the decision file is written.
Rules-based research, not financial advice.
"""

import argparse
import json
import os
import sys
import time
import urllib.error
import urllib.request

BASE = 'https://generativelanguage.googleapis.com/v1beta'


def inputs_text(context_file):
    d = os.path.join(os.path.dirname(os.path.abspath(context_file)), 'inputs')
    out = ''
    if os.path.isdir(d):
        for n in sorted(os.listdir(d)):
            p = os.path.join(d, n)
            if not os.path.isfile(p):
                continue
            t = open(p, encoding='utf-8', errors='replace').read()
            if t.strip():
                out += '\n\nInput inputs/%s:\n%s' % (n, t)
    return out


def decision_text(text):
    t = (text or '').strip()
    if t.startswith('```'):
        t = t.strip('`')
        t = t.split('\n', 1)[1] if '\n' in t else ''
        if '```' in t:
            t = t.rsplit('```', 1)[0]
    return t.strip()


def main(argv=None):
    p = argparse.ArgumentParser(prog='oca_agent_gemini.py')
    p.add_argument('--model', required=True)
    p.add_argument('--price-in', type=float, default=None, help='USD per million input tokens')
    p.add_argument('--price-out', type=float, default=None, help='USD per million output (and thinking) tokens')
    p.add_argument('--timeout', type=float, default=90, help='seconds per request (two retries wait 15 s and 45 s)')
    p.add_argument('prompt')
    p.add_argument('context_file')
    p.add_argument('decision_file')
    a = p.parse_args(argv)
    key = (os.environ.get('GEMINI_API_KEY') or '').strip()
    if not key:
        print('oca_agent_gemini: no GEMINI_API_KEY in the environment (the secrets database record "oca/gemini/ai/trader")', file=sys.stderr)
        return 2
    user = ('Context (JSON):\n' + open(a.context_file, encoding='utf-8').read() + inputs_text(a.context_file) +
            '\n\nAnswer with the decision JSON only.')
    body = {'systemInstruction': {'parts': [{'text': a.prompt}]},
            'contents': [{'role': 'user', 'parts': [{'text': user}]}],
            'generationConfig': {'responseMimeType': 'application/json'}}
    base = (os.environ.get('GEMINI_BASE_URL') or BASE).rstrip('/')
    req = urllib.request.Request('%s/models/%s:generateContent' % (base, a.model), data=json.dumps(body).encode(),
                                 headers={'content-type': 'application/json', 'x-goog-api-key': key,
                                          'user-agent': 'oca_agent_gemini'}, method='POST')
    waits = [float(x) for x in (os.environ.get('GEMINI_RETRY_WAITS') or '15,45').split(',') if x.strip()]
    try:
        for attempt in range(len(waits) + 1):     # Google's busy (503) and rate (429) answers and a timeout: retried twice (OSA 83eb65b)
            try:
                with urllib.request.urlopen(req, timeout=a.timeout) as r:
                    resp = json.loads(r.read().decode('utf-8', 'replace'))
                break
            except urllib.error.HTTPError as e:
                if e.code in (429, 503) and attempt < len(waits):
                    print('oca_agent_gemini: HTTP %d, retry in %gs' % (e.code, waits[attempt]), file=sys.stderr)
                    time.sleep(waits[attempt])
                    continue
                print('oca_agent_gemini: HTTP %d %s' % (e.code, e.read().decode('utf-8', 'replace')[:300]), file=sys.stderr)
                return 1
            except (urllib.error.URLError, OSError, ValueError) as e:
                timed_out = 'timed out' in str(e)
                if timed_out and attempt < len(waits):       # a slow answer (11/25 18:53: 60 s): retried like a busy one
                    print('oca_agent_gemini: timed out, retry in %gs' % waits[attempt], file=sys.stderr)
                    time.sleep(waits[attempt])
                    continue
                print('oca_agent_gemini: %s' % str(e)[:300], file=sys.stderr)
                return 1
    finally:
        key = None
    usage = resp.get('usageMetadata') or {}
    tin = int(usage.get('promptTokenCount') or 0)
    tout = int(usage.get('candidatesTokenCount') or 0) + int(usage.get('thoughtsTokenCount') or 0)
    out = {'model': a.model, 'tokens': {'in': tin, 'out': tout}}
    if a.price_in is not None and a.price_out is not None:
        out['total_cost_usd'] = round((tin * a.price_in + tout * a.price_out) / 1e6, 6)
    text = ''
    for c in (resp.get('candidates') or [])[:1]:
        for part in ((c.get('content') or {}).get('parts') or []):
            if isinstance(part.get('text'), str) and not part.get('thought'):
                text += part['text']
    try:
        doc = json.loads(decision_text(text))
    except ValueError as e:
        print(json.dumps(out))
        print('oca_agent_gemini: the reply is not JSON: %s' % e, file=sys.stderr)
        return 1
    with open(a.decision_file, 'w') as f:
        f.write(json.dumps(doc, indent=1) + '\n')
    print(json.dumps(out))
    return 0


if __name__ == '__main__':
    sys.exit(main())
