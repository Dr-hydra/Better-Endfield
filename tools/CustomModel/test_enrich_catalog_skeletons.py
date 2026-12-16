import copy
import unittest

from enrich_catalog_skeletons import enrich_catalog


class CatalogSkeletonEnrichmentTests(unittest.TestCase):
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
            character_name="Fixture", world_resource=self.world, ui_resource=self.ui,
            components={"0": dict(
                mesh_name="S_actor_fixture_body_lod0", original_index_count=3,
                bone_names=["root"], materials=["body"], vertex_count=3,
                attributes=[[0, 0, 3, 0]], strides=[12],
                evidence=dict(mesh_id="mesh:1"))})

    def test_adds_skeleton_and_bind_space_without_changing_contract(self):
        result = enrich_catalog(self.catalog, self.database, "snapshot")
        for root in (self.world, self.ui):
            self.assertEqual(result["skeletons"][root]["names"], ["root"])
            bind_space = result["components"]["0"]["bind_space"][root]
            self.assertEqual(bind_space["bone_nodes"], [0])
            self.assertEqual(bind_space["bindposes"]["count"], 1)
        self.assertEqual(result["components"]["0"]["bone_names"], ["root"])
        self.assertNotIn("skeletons", self.catalog)

    def test_rejects_changed_native_contract(self):
        for mutate in (
            lambda db: db["renderers"][0].update(mesh_id="mesh:2"),
            lambda db: db["renderers"][0].update(original_index_count=4),
            lambda db: db["skeletons"].pop(self.ui),
        ):
            with self.subTest(mutate=mutate):
                database = copy.deepcopy(self.database)
                mutate(database)
                with self.assertRaises(ValueError):
                    enrich_catalog(self.catalog, database, "snapshot")

    def test_layout_change_drops_runtime_verification(self):
        self.mesh["serialized_layout"]["streams"][0]["aligned_storage_stride"] = 16
        result = enrich_catalog(self.catalog, self.database, "snapshot")
        component = result["components"]["0"]
        self.assertEqual(component["strides"], [16])
        self.assertFalse(component["layout_verified"])
        self.assertFalse(component["source_layout_supported"])

    def test_bone_palette_reorder_is_applied(self):
        self.database["renderers"][0]["bones"] = [dict(name="b", path=self.world + "/b"),
                                                 dict(name="a", path=self.world + "/a")]
        self.database["renderers"][1]["bones"] = [dict(name="b", path=self.ui + "/b"),
                                                 dict(name="a", path=self.ui + "/a")]
        self.mesh["bindposes"] = [self.pose, self.pose]
        self.catalog["components"]["0"].update(
            bone_names=["a", "b"], attributes=[[0, 0, 3, 0]], strides=[12], vertex_count=3)
        self.database["skeletons"] = {
            root: dict(root="Root", nodes=[
                dict(path="a", parent=-1, rest=[0] * 6 + [1, 1, 1, 1]),
                dict(path="b", parent=-1, rest=[0] * 6 + [1, 1, 1, 1])])
            for root in (self.world, self.ui)}
        result = enrich_catalog(self.catalog, self.database, "snapshot")
        self.assertEqual(result["components"]["0"]["bone_names"], ["b", "a"])

    def test_rejects_snapshot_mismatch(self):
        with self.assertRaisesRegex(ValueError, "snapshot differs"):
            enrich_catalog(self.catalog, self.database, "other")


if __name__ == "__main__":
    unittest.main()
