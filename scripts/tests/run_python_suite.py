#!/usr/bin/env python3
"""Reuse unittest discovery while reporting real skips and empty suites to the runner."""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import sys
import unittest

sys.dont_write_bytecode = True


def summarize(result):
    count = result.testsRun
    failures = len(result.failures) + len(result.errors) + len(result.unexpectedSuccesses)
    skipped = len(result.skipped)
    if failures:
        status, reason = "failed", "unittest failures/errors/unexpected successes"
    elif not count:
        status, reason = "blocked", "No unittest cases were discovered"
    elif skipped == count:
        status, reason = "skipped", "All discovered cases were skipped"
    else:
        status, reason = "passed", "unittest passed; inspect skipped/expected_failure counts for coverage"
    return {"status": status, "reason": reason, "tests_run": count,
            "passed": count - failures - skipped - len(result.expectedFailures),
            "failures": len(result.failures), "errors": len(result.errors), "unexpected_successes": len(result.unexpectedSuccesses),
            "expected_failures": len(result.expectedFailures), "skipped": skipped,
            "skips": [{"case": test.id(), "reason": reason} for test, reason in result.skipped]}


class ValidatorLoader(unittest.TestLoader):
    """Keep normal unittest import/fixture failures, select only native cross-checks."""

    def getTestCaseNames(self, testCaseClass):
        return [name for name in super().getTestCaseNames(testCaseClass)
                if getattr(getattr(testCaseClass, name), "uses_bem_validator", False)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--module", action="append", required=True)
    parser.add_argument("--result", type=Path, required=True)
    parser.add_argument("--validator-only", action="store_true")
    args = parser.parse_args()
    if args.validator_only and not Path(os.environ.get("BEM_VALIDATOR", "")).is_file():
        parser.error("--validator-only requires an existing BEM_VALIDATOR executable")
    sys.path.insert(0, os.getcwd())
    loader = ValidatorLoader() if args.validator_only else unittest.TestLoader()
    suite = unittest.TestSuite()
    for name in args.module:
        tests = loader.loadTestsFromName(name)
        if args.validator_only and not tests.countTestCases():
            parser.error(f"No validator checks in registered module {name}")
        suite.addTests(tests)
    result = unittest.TextTestRunner(verbosity=2).run(suite)
    report = summarize(result)
    args.result.parent.mkdir(parents=True, exist_ok=True)
    args.result.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    return 1 if report["status"] == "failed" else 0


if __name__ == "__main__":
    raise SystemExit(main())
