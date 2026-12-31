"""Ensure generated Windows/Android tables match the declared game batches."""
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

GENERATOR = Path(__file__).resolve().parents[2] / 'scripts' / 'GenerateBemBaselineTable.py'
spec = importlib.util.spec_from_file_location('baseline_generator', GENERATOR)
generator = importlib.util.module_from_spec(spec)
spec.loader.exec_module(generator)


class BaselineTableTests(unittest.TestCase):
    def test_generated_tables_match_the_declared_batches(self):
        subprocess.run([sys.executable, str(GENERATOR), '--check'], check=True, timeout=30)
        batches = json.loads(generator.SOURCE.read_text(encoding='utf-8-sig'))['batches']
        self.assertTrue(batches, 'the batch map must declare at least one revision')
        for batch in batches:
            with self.subTest(revision=batch['revision']):
                for field in ('revision', 'windows-x64', 'android-arm64'):
                    self.assertTrue(batch[field].strip(), field)
                self.assertGreaterEqual(int(batch['hotfix']), 0)

    def test_platforms_keep_their_own_column_in_both_outputs(self):
        batch = {'android-arm64': 'mobile', 'windows-x64': 'desktop', 'hotfix': 17, 'revision': 'example'}
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / 'map.json'
            source.write_text(json.dumps({'batches': [batch]}), encoding='utf-8')
            with patch.object(generator, 'SOURCE', source):
                rows = generator.load()
        self.assertIn('new("example", "desktop", "mobile", 17)', generator.csharp(rows))
        self.assertIn('{"example", "desktop", "mobile", 17}', generator.cpp(rows))


if __name__ == '__main__':
    unittest.main()
