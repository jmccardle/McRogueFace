"""Minimal JUnit XML writer shared by the test runners (CI publishes these per commit).

A case is (classname, name, seconds, status, detail) with status "pass", "fail",
"error" or "skip"; detail is the failure output / skip reason.
"""
import re
from pathlib import Path
from xml.sax.saxutils import escape, quoteattr

# XML 1.0 forbids most control characters; test output contains ANSI escapes.
_BAD = re.compile(r'[\x00-\x08\x0b\x0c\x0e-\x1f\x7f]')


def _clean(text):
    return _BAD.sub('', str(text))


def write_junit(path, suite, cases):
    cases = list(cases)
    n_fail = sum(1 for c in cases if c[3] == "fail")
    n_err = sum(1 for c in cases if c[3] == "error")
    n_skip = sum(1 for c in cases if c[3] == "skip")
    total = sum(c[2] for c in cases)
    out = ['<?xml version="1.0" encoding="UTF-8"?>',
           f'<testsuites><testsuite name={quoteattr(suite)} tests="{len(cases)}" '
           f'failures="{n_fail}" errors="{n_err}" skipped="{n_skip}" time="{total:.3f}">']
    for classname, name, secs, status, detail in cases:
        head = f'<testcase classname={quoteattr(_clean(classname))} name={quoteattr(_clean(name))} time="{secs:.3f}"'
        if status == "pass":
            out.append(head + '/>')
            continue
        tag = {"fail": "failure", "error": "error", "skip": "skipped"}[status]
        text = _clean(detail)
        out.append(f'{head}><{tag} message={quoteattr(text.strip().split(chr(10))[0][:200])}>'
                   f'{escape(text[:20000])}</{tag}></testcase>')
    out.append('</testsuite></testsuites>')
    p = Path(path)
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_text('\n'.join(out) + '\n', encoding='utf-8')
