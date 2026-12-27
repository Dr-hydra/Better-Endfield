"""Offline ACL sampler regression. Run build.ps1 first, or set BEM_ACL_EXE."""
import base64
import json
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest
import zlib


EXE = Path(os.environ.get("BEM_ACL_EXE") or
           Path(__file__).resolve().parents[4] / "output/native-preview-prototype/bin/bem_acl.exe")

# Synthetic ACL 2.1, produced by research/actions/1.5.3/Windows/aclprobe/encode.cpp
# with settings.keyframe_stripping.proportion = 0.45f. Three independent linear
# translations at 60 Hz, unchanged rotation and scale. No game data or encoder
# required at test time. Frame f and track i are defined in the assertion below.
LINEAR = zlib.decompress(base64.b64decode("""
eNq7yMzAIG+7v0NwjeAaLgYGHiCXYQ4DCBQ42bExMHACWcwMEACjkcF/IIgB0gKMDAwSUAwCQkCsAsRm
QOwOxBFAnAnEVUDcDdW3AmoGiE4A6XNgaEAWW4RF7BFUbClUDEQrMQGJBlSxJCxii7CIPYKKIduhxIzF
PKgYkjIwOHvmjC0Dw2x7BgZpB+RwQYjPxi7e8AIsLiQsDKJkZNBJbOD/lvq3AgzM/y7+v2XAwPg/4/9b
CYgJsrIMcnIoJKs1o98BBgaR101zCxgYuEoP+u1gYPj82ObHAQbm872VHxcwMD4/tufHBYh+a2uQHmSS
8a1DdQADA/tWhm8LgDF/qwHE+zB1j2oCA/OhsB9eFxgYH2rXqGYA9QsJM0REgKxFJtnTHW8CDZedy54O
9GdZGd+5Awzsdar3O4FiP6bXAZNG+aO4P14MEP0lJSA9yCS7XONxoMUyVexywDAvfMEHDDX26rv3vgP1
vy+vvgPUv/fd9z1Q/RMmgPQgk2xXG7cmACMljO0qUH9uBO9qoP7K6fdSGxhkn8VXTgPqn1n3WQ+qf80a
kB5kkq3n4GIDBgYpY7YeYDBmnOKVdGBgL/e/exmo/659uR9Qf8m/d/OgMXjiBEgPMsnmfHDCBwYGSX5m
xQfAbNXeCOK9W2i9woGBeVdLeUADA+NdJxAPbP+TJ6BYRybZDBt7gO6XOMZmCHR/sgRPMtD9226/3dbA
IHc7f9stBobq3PW5WzDTCACS5tVG
"""))


@unittest.skipUnless(EXE.is_file(), "Build bem_acl or set BEM_ACL_EXE")
class SamplerTests(unittest.TestCase):
    def test_stripped_keys_and_invalid_sizes(self):
        with tempfile.TemporaryDirectory(prefix="bem-acl-") as scratch:
            source = Path(scratch, "动作.bin")
            target = Path(scratch, "姿势.bin")
            aligned = LINEAR.ljust((len(LINEAR) + 15) & ~15, b"\x00")
            source.write_bytes(aligned)
            result = subprocess.run([EXE, source, target], capture_output=True, timeout=10)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(json.loads(result.stdout), dict(tracks=3, frames=156, width=10, rate=60, version=10))
            data = target.read_bytes()
            self.assertEqual(len(data), 156 * 3 * 40)
            for index, sample in enumerate(struct.iter_unpack("<10f", data)):
                f, i = divmod(index, 3)
                expected = (0, 0, 0, 1, f / 128, (i + 1) * f / 64, .1, 1, 1, 1)
                for value, reference in zip(sample, expected):
                    self.assertAlmostEqual(value, reference, delta=2e-6, msg=f"frame {f}, track {i}")
            self.assertEqual(source.read_bytes(), aligned)
            for payload, out in ((LINEAR, source), (LINEAR[:-1], target),
                                 (LINEAR[:16] + bytes(4) + LINEAR[20:], target)):
                source.write_bytes(payload)
                result = subprocess.run([EXE, source, out], capture_output=True, timeout=10)
                self.assertEqual(result.returncode, 1)
                self.assertEqual(source.read_bytes(), payload)
                self.assertEqual(target.read_bytes(), data)
            self.assertEqual(list(Path(scratch).glob("*.part")), [])


if __name__ == "__main__":
    unittest.main()
