# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
import os
import tempfile
import time
import unittest

from oca_ops import check


class CheckTest(unittest.TestCase):
    def test_levels(self):
        with tempfile.TemporaryDirectory() as d:
            env = {'OCA_DATA': d}
            now = time.time()
            os.makedirs(os.path.join(d, 'proc'))
            open(os.path.join(d, 'proc', 'cip.last'), 'w').write(str(int(now - 60)))
            open(os.path.join(d, 'proc', 'trader.last'), 'w').write(str(int(now - 7200)))
            doc = check.check(env, now, jobs={'cip': (600, 3600), 'trader': (900, 3600), 'news': (1, 2)})
            by = {c['area']: c['level'] for c in doc['checks']}
            self.assertEqual((by['cip'], by['trader'], by['news']), ('PASS', 'FAIL', 'INFO'))
            self.assertEqual(doc['worst'], 'FAIL')
            os.makedirs(os.path.join(d, 'trading'))
            open(os.path.join(d, 'trading', 'KILL'), 'w').write('daily loss')
            os.makedirs(os.path.join(d, 'logs'))
            open(os.path.join(d, 'logs', 'cip_1.log'), 'w').write('x\nTraceback (most recent call last):\n')
            doc = check.check(env, time.time(), jobs={})
            by = {c['area']: (c['level'], c['text']) for c in doc['checks']}
            self.assertEqual(by['kill switch'][0], 'FAIL')
            self.assertEqual(by['logs'][0], 'WARN')
            self.assertTrue(os.path.exists(check.write(doc, env)))


class StampsTest(unittest.TestCase):
    def test_newest_stamp_of_an_area_and_log_filter(self):
        with tempfile.TemporaryDirectory() as d:
            env = {'OCA_DATA': d}
            now = time.time()
            os.makedirs(os.path.join(d, 'proc'))
            open(os.path.join(d, 'proc', 'trader.last'), 'w').write(str(int(now - 7200)))
            open(os.path.join(d, 'proc', 'trader_cycle.last'), 'w').write(str(int(now - 60)))
            open(os.path.join(d, 'proc', 'market_follow.last'), 'w').write(str(int(now - 1000)))
            open(os.path.join(d, 'proc', 'shorts_cycle.last'), 'w').write('garbage')
            os.makedirs(os.path.join(d, 'logs'))
            open(os.path.join(d, 'logs', 'news_1.log'), 'w').write('cryptopanic news 0 read ERROR not configured: x\n')
            doc = check.check(env, now)
            by = {c['area']: c for c in doc['checks']}
            self.assertEqual(doc['checks'][0]['area'], 'market_follow')
            self.assertEqual(by['market_follow']['level'], 'WARN')            # 16 min: over 15
            self.assertEqual(by['trader']['level'], 'PASS')                   # the newest of trader_cycle / trader
            self.assertEqual(by['shorts']['level'], 'FAIL')
            self.assertEqual(by['logs']['level'], 'PASS')


class OldLogLinesTest(unittest.TestCase):
    def test_old_lines_of_a_fresh_log_do_not_count(self):
        # 12/11/2026: a manager log appended every minute kept an 11/23 ALERT line as the "first" error for weeks
        with tempfile.TemporaryDirectory() as d:
            env = {'OCA_DATA': d}
            now = time.time()
            old = time.strftime('%Y-%m-%d %H:%M:%S', time.localtime(now - 86400 * 18))
            new = time.strftime('%Y-%m-%d %H:%M:%S', time.localtime(now - 60))
            os.makedirs(os.path.join(d, 'logs'))
            path = os.path.join(d, 'logs', 'oca_news_manager.log')
            open(path, 'w').write('%s,999 ERROR   ALERT sent: check failed 3 times in a row\n%s,001 INFO    ok\n' % (old, new))
            by = {c['area']: c for c in check.check(env, now, jobs={})['checks']}
            self.assertEqual(by['logs']['level'], 'PASS')
            # a run that started over an hour ago in a day log does not count either; a new run's error does
            day = os.path.join(d, 'logs', 'news_20261211.log')
            open(day, 'w').write('news start %s EST\nx ERROR y\nnews end rc=0\n' % old)
            by = {c['area']: c for c in check.check(env, now, jobs={})['checks']}
            self.assertEqual(by['logs']['level'], 'PASS')
            open(day, 'a').write('news start %s EST\nx ERROR new\n' % new)
            by = {c['area']: c for c in check.check(env, now, jobs={})['checks']}
            self.assertEqual(by['logs']['level'], 'WARN')
            self.assertIn('x ERROR new', by['logs']['text'])


class ManagerLinesTest(unittest.TestCase):
    def test_manager_lines(self):
        with tempfile.TemporaryDirectory() as d:
            env = {'OCA_DATA': d}
            now = time.time()
            for rel, age, stopped in (('oca_cip_manager', 30, False), ('oca_trader_manager/coinbase/virtual', 300, False),
                                      ('oca_hold_manager/tam', 900, False), ('oca_news_manager', None, False),
                                      ('oca_hold_manager/fam', 10, True)):
                p = os.path.join(d, 'var', rel)
                os.makedirs(p)
                open(os.path.join(p, 'state.json'), 'w').write('{}')
                if age is not None:
                    open(os.path.join(p, 'heartbeat'), 'w').close()
                    os.utime(os.path.join(p, 'heartbeat'), (now - age, now - age))
                if stopped:
                    open(os.path.join(p, 'stopped'), 'w').close()
            os.makedirs(os.path.join(d, 'var', 'oca_market'))
            open(os.path.join(d, 'var', 'oca_market', 'state.json'), 'w').write('{}')     # not a manager
            lines = {c['area']: (c['level'], c['text']) for c in check.manager_lines(env, now)}
            self.assertEqual(lines['oca_cip_manager'], ('PASS', 'heartbeat 30 seconds ago'))
            self.assertEqual(lines['oca_trader_manager/coinbase/virtual'][0], 'WARN')
            self.assertEqual(lines['oca_hold_manager/tam'][0], 'FAIL')
            self.assertEqual(lines['oca_news_manager'], ('WARN', 'no heartbeat yet'))
            self.assertEqual(lines['oca_hold_manager/fam'], ('INFO', 'stopped by hand (start it to resume)'))
            self.assertNotIn('oca_market', lines)
            areas = [c['area'] for c in check.check(env, now, jobs={})['checks']]
            self.assertLess(areas.index('oca_cip_manager'), areas.index('kill switch'))


if __name__ == '__main__':
    unittest.main()
