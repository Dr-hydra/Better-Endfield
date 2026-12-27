using System.Collections.Generic;
using System.Linq;
using UnityEngine;
using UnityEngine.Rendering;
using Row = System.Collections.Generic.Dictionary<string, object>;

namespace BetterEndfield.Bem
{
    // Only read serialized/shared state. Never instantiate materials on the
    // source renderer or attach bridge scripts to the author's objects.
    sealed class Hierarchy
    {
        readonly ExportSettings settings;
        readonly List<Row> issues, nodes = new List<Row>(), ops = new List<Row>(), colliders = new List<Row>();
        readonly Dictionary<Transform, string> paths = new Dictionary<Transform, string>();
        readonly List<string> roots = new List<string>();
        readonly string role;
        static readonly string[] Presets = { "", "accessory", "long_hair", "short_hair", "tail", "skirt", "cloth" };

        public Hierarchy(ExportSettings settings, List<Row> issues, string role)
        {
            this.settings = settings; this.issues = issues; this.role = role;
        }

        void Note(string path, string type, string field, string reason)
        {
            issues.Add(new Row { ["target"] = role, ["path"] = path, ["component"] = type,
                ["field"] = field, ["reason"] = reason });
        }

        static float[] V(Vector3 v) => new[] { v.x, v.y, v.z };
        static float[] V4(Vector4 v) => new[] { v.x, v.y, v.z, v.w };
        static string Join(string parent, string name) => parent.Length > 0 ? parent + "/" + name : name;

        void Walk(IEnumerable<Transform> siblings, string parent)
        {
            foreach (var set in siblings.GroupBy(t => t.name))
            {
                string path = Join(parent, set.Key);
                if (set.Count() > 1 || string.IsNullOrEmpty(set.Key) || set.Key.Contains("/") || set.Key == "." || set.Key == "..")
                {
                    Note(path, "Transform", "name", "同级重名或路径不可区分，略过该子树");
                    continue;
                }
                var t = set.First();
                paths.Add(t, path);
                var q = t.localRotation;
                var pose = new Row { ["position"] = V(t.localPosition), ["rotation"] = new[] { q.x, q.y, q.z, q.w },
                    ["scale"] = V(t.localScale) };
                if (settings.editExisting)
                {
                    pose["op"] = "set_transform"; pose["path"] = path;
                    ops.Add(pose);
                    ops.Add(new Row { ["op"] = "set_active", ["path"] = path, ["active"] = t.gameObject.activeSelf });
                }
                else
                {
                    pose["id"] = "unity." + role + "." + nodes.Count;
                    pose["parent"] = parent; pose["name"] = t.name; pose["active"] = t.gameObject.activeSelf;
                    nodes.Add(pose);
                }
                Walk(t.Cast<Transform>(), path);
            }
        }

        void RendererFields(Renderer renderer, string path, string kind)
        {
            void Property(string field, object value) => ops.Add(new Row { ["op"] = "set_property", ["path"] = path,
                ["component"] = kind, ["field"] = field, ["value"] = value });
            void Reference(string field, Transform target)
            {
                if (!target) return;
                if (paths.TryGetValue(target, out var name))
                    ops.Add(new Row { ["op"] = "set_reference", ["path"] = path, ["component"] = kind,
                        ["field"] = field, ["reference"] = name });
                else Note(path, kind, field, "引用在导出层级之外");
            }
            if (!(renderer is TrailRenderer)) Property("m_Enabled", renderer.enabled);
            Property("m_ReceiveShadows", renderer.receiveShadows);
            Property("m_SortingOrder", renderer.sortingOrder);
            Reference("m_ProbeAnchor", renderer.probeAnchor);
            if (renderer is SkinnedMeshRenderer skin)
            {
                Property("m_UpdateWhenOffscreen", skin.updateWhenOffscreen);
                Reference("m_RootBone", skin.rootBone);
                Note(path, kind, "sharedMesh, bones, bindposes", "网格与绑定表须另由模型工程提供");
            }
            if (!settings.editExisting) Note(path, kind, "*", "渲染器需要目标已有组件");
            var materials = renderer.sharedMaterials;
            for (int slot = 0; slot < materials.Length; ++slot)
            {
                var material = materials[slot];
                if (!material) continue;
                var shader = material.shader;
                string field = "sharedMaterials[" + slot + "]";
                if (!settings.materialValues || !shader)
                {
                    Note(path, kind, field, "未导出材质参数");
                    continue;
                }
                var numbers = new Row(); var colors = new Row(); var vectors = new Row();
                for (int i = 0; i < shader.GetPropertyCount(); ++i)
                {
                    var key = shader.GetPropertyName(i);
                    switch (shader.GetPropertyType(i))
                    {
                        case ShaderPropertyType.Range:
                        case ShaderPropertyType.Float: numbers[key] = material.GetFloat(key); break;
                        case ShaderPropertyType.Color: colors[key] = V4(material.GetColor(key)); break;
                        case ShaderPropertyType.Vector: vectors[key] = V4(material.GetVector(key)); break;
                        default: Note(path, kind, field + "." + key, "仅映射浮点、颜色和向量"); break;
                    }
                }
                ops.Add(new Row { ["op"] = "set_material", ["path"] = path, ["component"] = kind, ["slot"] = slot,
                    ["values"] = new Row { ["floats"] = numbers, ["colors"] = colors, ["vectors"] = vectors } });
            }
        }

        void Map(Component component, string path)
        {
            if (!component) { Note(path, "Missing script", "*", "工程缺少组件"); return; }
            string kind = component.GetType().Name;
            if (component is Transform) return;
            if (component is Light light && (light.type == LightType.Point || light.type == LightType.Spot))
            {
                var op = new Row { ["op"] = "set_light", ["path"] = path, ["enabled"] = light.enabled,
                    ["type"] = light.type == LightType.Point ? "point" : "spot", ["range"] = light.range,
                    ["color"] = V4(light.color), ["intensity"] = light.intensity };
                if (light.type == LightType.Spot) op["spot_angle"] = light.spotAngle;
                ops.Add(op);
                if (light.cookie || light.shadows != LightShadows.None) Note(path, kind, "cookie, shadows", "通用灯光未映射投影和 Cookie");
                return;
            }
            if (component is ParticleSystem system)
            {
                var main = system.main;
                var op = new Row { ["op"] = "set_particle", ["path"] = path, ["play_on_awake"] = main.playOnAwake };
                if (!main.startSize3D && main.startSize.mode == ParticleSystemCurveMode.Constant)
                    op["start_size"] = main.startSize.constant;
                else Note(path, kind, "startSize", "只支持统一常数尺寸");
                if (main.startColor.mode == ParticleSystemGradientMode.Color) op["start_color"] = V4(main.startColor.color);
                else Note(path, kind, "startColor", "只支持常量颜色");
                ops.Add(op);
                Note(path, kind, "emission, shape, modules", "发射器与其他模块由目标组件提供");
                return;
            }
            if (component is TrailRenderer trail)
            {
                ops.Add(new Row { ["op"] = "set_trail", ["path"] = path, ["enabled"] = trail.enabled,
                    ["time"] = trail.time, ["start_width"] = trail.startWidth, ["end_width"] = trail.endWidth });
                Note(path, kind, "widthCurve, colorGradient", "仅映射两端宽度、时长及开关");
            }
            if (component is MeshRenderer || component is SkinnedMeshRenderer ||
                component is TrailRenderer || component is ParticleSystemRenderer)
            {
                RendererFields((Renderer)component, path, kind);
                return;
            }
            if (roots.Count > 0 && component is Collider collider && collider.enabled)
            {
                if (collider is SphereCollider sphere)
                {
                    colliders.Add(new Row { ["shape"] = "sphere", ["parent"] = path,
                        ["center"] = V(sphere.center), ["size"] = new[] { sphere.radius, 0f, 0f } });
                    return;
                }
                if (collider is CapsuleCollider capsule)
                {
                    colliders.Add(new Row { ["shape"] = "capsule", ["parent"] = path, ["center"] = V(capsule.center),
                        ["size"] = new[] { capsule.radius, capsule.radius, capsule.height }, ["direction"] = capsule.direction,
                        ["alignedOnCenter"] = true, ["reverseDirection"] = false, ["radiusSeparation"] = false });
                    return;
                }
            }
            Note(path, kind, "*", "此组件未映射到通用计划");
        }

        public void Collect(GameObject[] objects, Row entry)
        {
            Walk(objects.Select(o => o.transform), settings.parent.Trim().Trim('/'));
            if (settings.physics != ClothPreset.None)
            {
                foreach (var obj in objects)
                {
                    if (!paths.TryGetValue(obj.transform, out string path)) continue;
                    var tip = obj.transform;
                    while (tip.childCount == 1 && paths.ContainsKey(tip.GetChild(0))) tip = tip.GetChild(0);
                    if (tip != obj.transform && tip.childCount == 0) roots.Add(path);
                    else Note(path, "Transform", "children", "仅连续无分叉的多节点链可创建物理组");
                }
            }
            foreach (var pair in paths)
                foreach (var component in pair.Key.GetComponents<Component>())
                {
                    try { Map(component, pair.Value); }
                    catch (System.Exception error)
                    {
                        Note(pair.Value, component ? component.GetType().Name : "Missing script", "*", error.Message);
                    }
                }
            if (nodes.Count > 0) entry["nodes"] = nodes;
            if (ops.Count > 0) entry["operations"] = ops;
            if (roots.Count > 0)
            {
                var group = new Row { ["id"] = "unity." + role + ".chain", ["roots"] = roots,
                    ["preset"] = Presets[(int)settings.physics] };
                if (colliders.Count > 0) group["colliders"] = colliders;
                entry["cloth"] = new[] { group };
            }
        }
    }
}
