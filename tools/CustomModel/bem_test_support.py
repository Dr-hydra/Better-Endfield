"""Shared native assertions for the Python BEM cross-reader tests."""
import os
import subprocess
import unittest


def uses_validator(method):
    """Run the Python assertions even when a native reader is unavailable."""
    method.uses_bem_validator = True
    return method


def requires_validator(method):
    """Report native-only cases once, before entering any subtests."""
    enabled = bool(os.environ.get('BEM_VALIDATOR'))
    return uses_validator(unittest.skipUnless(enabled, 'BEM_VALIDATOR is not configured')(method))


def validate(case, path, *options, reject=None):
    validator = os.environ.get('BEM_VALIDATOR')
    if not validator:
        return None
    result = subprocess.run([validator, str(path), *options], capture_output=True,
                            text=True, encoding='utf-8', errors='replace', timeout=60)
    output = result.stdout + result.stderr
    if reject is None:
        case.assertEqual(result.returncode, 0, output)
        case.assertIn('BEMv1 package and resource routing accepted', result.stdout, output)
    else:
        # A usage error, crash or unrelated metadata failure is not the expected rejection.
        case.assertEqual(result.returncode, 1, output)
        case.assertIn(reject, result.stderr, output)
    return result
