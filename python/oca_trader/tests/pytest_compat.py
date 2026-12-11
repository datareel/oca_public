# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Enough of pytest for open_crypto's trader and validation tests to run under unittest unchanged (no pytest on the
workstation): pytest.raises(match=), pytest.approx, @pytest.fixture, @pytest.mark.parametrize, and the fixtures
tmp_path and monkeypatch. `load_tests = collect(globals())` turns every test_ function into a unittest case.
"""

import inspect
import math
import re
import tempfile
import unittest
from pathlib import Path
from unittest import mock


class _Raises:
    def __init__(self, exc, match=None):
        self.exc, self.match = exc, match

    def __enter__(self):
        return self

    def __exit__(self, et, ev, tb):
        if et is None:
            raise AssertionError('%s not raised' % self.exc.__name__)
        if not issubclass(et, self.exc):
            return False
        if self.match and not re.search(self.match, str(ev)):
            raise AssertionError('%r does not match %r' % (str(ev), self.match))
        self.value = ev
        return True


class _Approx:
    def __init__(self, expected, rel=None, abs=None):
        self.expected, self.rel, self.abs = expected, rel, abs

    def __eq__(self, other):
        rel = 1e-6 if self.rel is None and self.abs is None else (self.rel or 0)
        tol = max(rel * abs(self.expected), self.abs or (1e-12 if self.rel is None and self.abs is None else 0))
        return other is not None and math.isclose(other, self.expected, rel_tol=0, abs_tol=tol)

    def __repr__(self):
        return 'approx(%r)' % self.expected


class _Mark:
    @staticmethod
    def parametrize(names, values):
        def deco(fn):
            fn._params = ([n.strip() for n in names.split(',')], values)
            return fn
        return deco


class _Pytest:
    mark = _Mark()

    @staticmethod
    def raises(exc, match=None):
        return _Raises(exc, match)

    @staticmethod
    def approx(expected, rel=None, abs=None):
        return _Approx(expected, rel, abs)

    @staticmethod
    def fixture(fn):
        fn._fixture = True
        return fn


pytest = _Pytest()


class MonkeyPatch:
    def __init__(self):
        self._patches = []

    def setattr(self, target, name, value=None, raising=True):
        p = mock.patch.object(target, name, value)
        p.start()
        self._patches.append(p)

    def setenv(self, name, value):
        p = mock.patch.dict('os.environ', {name: value})
        p.start()
        self._patches.append(p)

    def undo(self):
        for p in reversed(self._patches):
            p.stop()


def collect(ns):
    fixtures = {k: v for k, v in ns.items() if callable(v) and getattr(v, '_fixture', False)}
    tests = {k: v for k, v in ns.items() if k.startswith('test_') and callable(v)}

    def build(name, fn, params=None):
        def run(self):
            tmp = tempfile.TemporaryDirectory()
            mp = MonkeyPatch()
            made = {'tmp_path': Path(tmp.name), 'monkeypatch': mp}

            def value(arg):
                if arg in made:
                    return made[arg]
                f = fixtures[arg]
                made[arg] = f(*[value(a) for a in inspect.signature(f).parameters])
                return made[arg]
            try:
                kwargs = dict(params or {})
                for arg in inspect.signature(fn).parameters:
                    if arg not in kwargs:
                        kwargs[arg] = value(arg)
                fn(**kwargs)
            finally:
                mp.undo()
                tmp.cleanup()
        run.__name__ = name
        return run

    methods = {}
    for name, fn in tests.items():
        if hasattr(fn, '_params'):
            names, values = fn._params
            for i, v in enumerate(values):
                v = v if isinstance(v, (tuple, list)) else (v,)
                methods['%s_%d' % (name, i)] = build(name, fn, dict(zip(names, v)))
        else:
            methods[name] = build(name, fn)
    case = type('PortedTests', (unittest.TestCase,), methods)

    def load_tests(loader, tests_, pattern):
        return loader.loadTestsFromTestCase(case)
    return load_tests
