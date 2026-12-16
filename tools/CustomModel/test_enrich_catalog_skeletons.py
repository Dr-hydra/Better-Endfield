import base64
import copy
import struct
import unittest

from enrich_catalog_skeletons import build_sidecar


class CatalogSkeletonSidecarTests(unittest.TestCase):
    def setUp(self):
        self.character = "chr_fixture"
        self.world = self.character + "_postmodel"
        self.ui = self.character + "_uimodel"
        self.pose = [1, 0, 0, 2, 0, 1, 0, 3, 0, 0, 1, 4, 0, 0, 0, 1]
        self.mesh = dict(
            vertex_count=3, bindposes=[self.pose],
            submeshes=[dict(index_count=3, vertex_count=3)],
            serialized_layout=dict(
                channels=[dict(attribute=0, stream=0, offset=0, format=0, dimension_raw=3)],
                streams=[dict(stream=0, minimum_stride=12, aligned_storage_stride=12)],
                issues=[]))

        def native(root):
            return dict(id=root + "/renderer", resource_root=root,
                        path=root + "/lod0/S_actor_fixture_body_lod0",
                        mesh_id="mesh:1", mesh_name="S_actor_fixture_body_lod0",
                        original_index_count=3,
                        bones=[dict(name="root", path=root + "/root")],
                        materials=[dict(id="material:1", name="body", textures=[])],
                        offline_references_complete=True)

        self.database = dict(
            source={"snapshot": {"manifest_version": "snapshot"}},
            renderers=[native(self.world), native(self.ui)],
            meshes={"mesh:1": self.mesh},
            skeletons={root: dict(root="Root", nodes=[
                dict(path="root", parent=-1, rest=[0, 0, 0, 0, 0, 0, 1, 1, 1, 1])])
                for root in (self.world, self.ui)})
        self.catalog = dict(
            schema=1, kind="bem-character-catalog", character_id=self.character,
            profile_id="chr_fixture-pc", platform="windows-x64",
            character_name="Fixture", world_resource=self.world, ui_resource=self.ui,
            revision="runtime-revision",
            components={"0": dict(
                mesh_name="S_actor_fixture_body_lod0", original_index_count=3,
                bone_names=["root"], materials=["body"], vertex_count=3,
                attributes=[[0, 0, 3, 0]], strides=[12],
                submeshes=[dict(index_count=3, vertex_count=3)],
                layout_verified=True, source_layout_supported=True,
                evidence=dict(mesh_id="mesh:1"))})

    def test_builds_separate_sidecar_without_modifying_catalog(self):
        snapshot = copy.deepcopy(self.catalog)
        sidecar, differences = build_sidecar(self.catalog, self.database, "snapshot")
        self.assertEqual(self.catalog, snapshot)
        self.assertEqual(sidecar["kind"], "bem-character-skeleton")
        self.assertEqual(sidecar["character_id"], self.character)
        self.assertEqual(sidecar["profile_id"], "chr_fixture-pc")
        self.assertEqual(differences, [])
        for root in (self.world, self.ui):
            self.assertEqual(sidecar["skeletons"][root]["names"], ["root"])
            bind_space = sidecar["components"]["0"]["bind_space"][root]
            self.assertEqual(bind_space["bone_nodes"], [0])
            self.assertEqual(bind_space["bindposes"]["count"], 1)
        self.assertNotIn("skeletons", self.catalog)
        self.assertNotIn("bind_space", self.catalog["components"]["0"])

    def test_offline_differences_are_reported_not_applied(self):
        component = self.catalog["components"]["0"]
        component.update(vertex_count=999, attributes=[[9, 9, 9, 9]], strides=[999],
                         submeshes=[{"index_count": 999}])
        original = copy.deepcopy(component)
        self.mesh["serialized_layout"]["streams"][0]["aligned_storage_stride"] = 40
        sidecar, differences = build_sidecar(self.catalog, self.database, "snapshot")
        self.assertEqual({item["field"] for item in differences},
                         {"vertex_count", "submeshes", "vertex_layout"})
        self.assertEqual(sidecar["components"]["0"]["bind_space"][self.world]["bone_nodes"], [0])
        for field in ("vertex_count", "attributes", "strides", "submeshes"):
            self.assertEqual(component[field], original[field], field)

    def test_bone_palette_reorder_is_reported_and_bind_space_follows_catalog_order(self):
        other_pose = [2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 1]
        self.database["renderers"][0]["bones"] = [dict(name="b", path=self.world + "/b"),
                                                 dict(name="a", path=self.world + "/a")]
        self.database["renderers"][1]["bones"] = [dict(name="b", path=self.ui + "/b"),
                                                 dict(name="a", path=self.ui + "/a")]
        self.mesh["bindposes"] = [other_pose, self.pose]
        self.catalog["components"]["0"]["bone_names"] = ["a", "b"]
        self.database["skeletons"] = {
            root: dict(root="Root", nodes=[
                dict(path="b", parent=-1, rest=[0] * 6 + [1, 1, 1, 1]),
                dict(path="a", parent=-1, rest=[0] * 6 + [1, 1, 1, 1])])
            for root in (self.world, self.ui)}
        sidecar, differences = build_sidecar(self.catalog, self.database, "snapshot")
        self.assertEqual(self.catalog["components"]["0"]["bone_names"], ["a", "b"])
        self.assertEqual([item["field"] for item in differences], ["bone_order"])
        component = sidecar["components"]["0"]
        for root in (self.world, self.ui):
            bind_space = component["bind_space"][root]
            self.assertEqual(bind_space["bone_nodes"], [1, 0])
            poses = base64.b64decode(bind_space["bindposes"]["data"])
            first = list(struct.unpack("<16f", poses[:64]))
            self.assertEqual(first, [self.pose[r * 4 + c] for c in range(4) for r in range(4)])

    def test_rejects_changed_native_contract(self):
        for mutate in (
            lambda db: db["renderers"][0].update(mesh_id="mesh:2"),
            lambda db: db["renderers"][0].update(original_index_count=4),
            lambda db: db["skeletons"].pop(self.ui),
            lambda db: db["renderers"][0]["bones"][0].update(name="other"),
        ):
            with self.subTest(mutate=mutate):
                database = copy.deepcopy(self.database)
                mutate(database)
                with self.assertRaises(ValueError):
                    build_sidecar(self.catalog, database, "snapshot")

    def test_rejects_snapshot_mismatch(self):
        with self.assertRaisesRegex(ValueError, "snapshot differs"):
            build_sidecar(self.catalog, self.database, "other")


if __name__ == "__main__":
    unittest.main()
