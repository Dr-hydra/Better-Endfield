"""The publication contract runs without UnityPy, .NET or installed game resources."""
from pathlib import Path
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

import bem_projects
import prepare_prefab_cache as cache
from test_bem_v1 import fixture


class PrefabCacheTests(unittest.TestCase):
    def test_invalidate_publish_and_recover(self):
        def assemble(args, appearance, work):
            overlay = work / "overlay"
            overlay.mkdir()
            for name in ("world.ab", "ui.ab"):
                (overlay / name).write_bytes(b"test")
            return {"resources": [{"bundle": name, "size": 4} for name in ("world.ab", "ui.ab")]}

        with tempfile.TemporaryDirectory() as tmp, patch.object(cache, "version", return_value="test"), \
                patch.object(cache, "build", side_effect=assemble) as build:
            folder = Path(tmp)
            source = folder / "snapshot"
            source.mkdir()
            (source / "material.ab").write_bytes(b"source")
            args = SimpleNamespace(cache=folder/"cache", source=source, package=folder/"model.bem",
                                   reader=folder/"NativeAssetReader.dll", appearance=None, option=[],
                                   chain=None, rebuild=False)
            args.reader.touch()
            (folder / "AnimeStudio.dll").touch()
            fixture().write(args.package)
            status, first = cache.prepare(args)
            self.assertEqual("built", status)
            self.assertEqual(("hit", first), cache.prepare(args))
            self.assertEqual(build.call_count, 1)

            cache.write(source/"extraction.json", {"manifest_version": "next"})
            build.side_effect = ValueError("unresolved resource")
            with self.assertRaisesRegex(ValueError, "unresolved"):
                cache.prepare(args)
            self.assertEqual(first.name, cache.read(first.parent/"current.json")["generation"])
            self.assertIsNone(cache.cached(first.parent, cache.signature(args, "default")))
            build.side_effect = assemble
            status, second = cache.prepare(args)
            self.assertNotEqual(first, second)
            self.assertEqual(("hit", second), cache.prepare(args))
            (second/"overlay"/"world.ab").write_bytes(b"")
            self.assertEqual(cache.prepare(args)[0], "built")
            (source/"material.ab").write_bytes(b"new source")
            self.assertEqual(cache.prepare(args)[0], "built")
            args.cloth_plan = folder/"cloth.json"
            cache.write(args.cloth_plan, {"resources": {}})
            self.assertEqual(cache.prepare(args)[0], "built")
            self.assertEqual(cache.prepare(args)[0], "hit")
            cache.write(args.cloth_plan, {"resources": {"world": [{"roots": ["Arm/Cuff"]}]}})
            self.assertEqual(cache.prepare(args)[0], "built")

            # A ZIP installed under a .bem name must keep its own cache
            # identity, including when the selected appearance is unchanged.
            archive = folder/"copy.zip"
            bem_projects.pack_zip(args.package, archive)
            archive.replace(args.package)
            original = args.package.read_bytes()
            status, zipped = cache.prepare(args)
            self.assertEqual("built", status)
            self.assertEqual(("hit", zipped), cache.prepare(args))
            inputs = cache.read(zipped/"inputs.json")
            self.assertEqual(inputs["package_stamp"], cache.stamp(args.package))
            self.assertNotIn("overlays", inputs)
            # A previous build may contain edits from a second, now inactive package.
            cache.write(zipped/"inputs.json", dict(inputs, overlays=[{"source": "old.bem", "stamp": [1, 2]}]))
            self.assertEqual("built", cache.prepare(args)[0])
            self.assertEqual(original, args.package.read_bytes())

    def test_compact_rotation_preserves_source_and_unexpected_files(self):
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp)
            package = base / "actor.bem"
            package.write_bytes(b"installed")
            def generation(index):
                directory = base / ("gen-" + format(index, "032x"))
                (directory / "overlay").mkdir(parents=True)
                bundle = directory / "overlay" / (format(index, "024x") + ".ab")
                bundle.write_bytes(b"data")
                cache.write(directory / "inputs.json", dict(schema=2, compact=True, package=str(package), look=index))
                cache.write(directory / "index.json", dict(package_id="actor", entries=[dict(bundle="overlay/" + bundle.name)]))
                cache.write(directory / "report.json", dict(rotate=True, package_id="actor",
                            index_stamp=cache.stamp(directory / "index.json"),
                            outputs={bundle.name: cache.stamp(bundle)}, resources=[dict(bundle=bundle.name, size=4)]))
                return directory

            first, second = generation(1), generation(2)
            cache.publish(base, package, first, True)
            cache.publish(base, package, second, True)
            key = cache.read(first / "inputs.json")
            self.assertEqual(first, cache.cached(base, key, cache.current_pair(base)[1]))
            cache.publish(base, package, first, True)
            self.assertEqual((first.name, second.name), cache.current_pair(base))
            cache.publish(base, package, generation(3), True)
            self.assertFalse(second.exists())
            manual = first / "overlay" / "manual.ab"
            manual.write_bytes(b"mine")
            cache.publish(base, package, generation(4), True)
            self.assertEqual(b"mine", manual.read_bytes())
            self.assertEqual(b"installed", package.read_bytes())
