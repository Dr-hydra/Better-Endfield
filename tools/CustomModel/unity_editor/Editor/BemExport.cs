// Editor-only. The portable output is plain BEM data. Only Unity builds
// AssetBundles and only BEM Tools creates a distributable .bem or ZIP.
using System;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.Serialization.Json;
using System.Text;
using System.Xml;
using UnityEditor;
using UnityEngine;
using Row = System.Collections.Generic.Dictionary<string, object>;

namespace BetterEndfield.Bem
{
    public enum ExportMode { Plan, Prefab, Combined }
    public enum ClothPreset { None, Accessory, LongHair, ShortHair, Tail, Skirt, Cloth }

    [Serializable]
    public sealed class ExportSettings
    {
        public string character = "", package = "creator.unity", title = "Unity Prefab", author = "Creator", version = "0.1.0";
        public string parent = "";
        public ExportMode mode;
        public ClothPreset physics;
        public bool editExisting, materialValues;
        public int priority;
    }

    public static class BemExport
    {
        // The .NET JSON writer handles escaping and invariant numbers without
        // adding a package dependency to the user's project.
        static void WriteValue(XmlDictionaryWriter writer, string key, object value)
        {
            if (key == "root" || key == "item") writer.WriteStartElement(key);
            else
            {
                // A Shader property can be a valid JSON key but not an XML name.
                writer.WriteStartElement("a", "item", "item");
                writer.WriteAttributeString("item", key);
            }
            if (value is Row map)
            {
                writer.WriteAttributeString("type", "object");
                foreach (var pair in map) WriteValue(writer, pair.Key, pair.Value);
            }
            else if (value is string text) writer.WriteString(text);
            else if (value is IEnumerable array)
            {
                writer.WriteAttributeString("type", "array");
                foreach (var element in array) WriteValue(writer, "item", element);
            }
            else
            {
                if (value is float f && (float.IsNaN(f) || float.IsInfinity(f)))
                    throw new InvalidDataException("Non-finite value at " + key);
                writer.WriteAttributeString("type", value is bool ? "boolean" : "number");
                writer.WriteValue(value);
            }
            writer.WriteEndElement();
        }

        static void Save(string file, Row data)
        {
            using var output = File.Create(file);
            using var writer = JsonReaderWriterFactory.CreateJsonWriter(output, new UTF8Encoding(false), false, true, "  ");
            WriteValue(writer, "root", data);
        }

        static GameObject[] TopLevel(GameObject[] input)
        {
            var roots = (input ?? Array.Empty<GameObject>()).Where(x => x).Distinct().ToArray();
            return roots.Where(x => !roots.Any(other => other != x && x.transform.IsChildOf(other.transform)))
                        .OrderBy(x => x.name, StringComparer.Ordinal).ToArray();
        }

        public static string Platform(BuildTarget target)
        {
            if (target == BuildTarget.StandaloneWindows64) return "windows-x64";
            if (target == BuildTarget.Android) return "android-arm64";
            return "";
        }

        // One self-contained archive per export. The same asset may serve
        // both targets without duplicating the archive or its dependencies.
        static string[] Build(string folder, ExportSettings settings, Dictionary<string, GameObject[]> roles,
                              List<Row> entries, Row report)
        {
            var target = EditorUserBuildSettings.activeBuildTarget;
            string platform = Platform(target);
            if (platform == "" || !BuildPipeline.IsBuildTargetSupported(BuildPipeline.GetBuildTargetGroup(target), target))
                throw new InvalidOperationException("请先在 Unity 选择已安装的 Windows x64 或 Android 构建目标。");
            var paths = new Dictionary<string, string>();
            foreach (var role in roles)
            {
                var path = AssetDatabase.GetAssetPath(role.Value[0]);
                if (role.Value.Length != 1 || !path.EndsWith(".prefab", StringComparison.OrdinalIgnoreCase)
                    || AssetDatabase.LoadAssetAtPath<GameObject>(path) != role.Value[0])
                    throw new ArgumentException("每个目标请选择一个保存在工程中的完整 Prefab 资源。");
                paths.Add(role.Key, path);
            }
            var assets = paths.Values.Distinct().ToArray();
            report["assets"] = assets;
            report["dependencies"] = AssetDatabase.GetDependencies(assets, true)
                .Except(assets).OrderBy(x => x, StringComparer.Ordinal).ToArray();
            var temp = Path.Combine("Library", "BEM-" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(temp);
            try
            {
                var build = new AssetBundleBuild {
                    assetBundleName = "bem-" + Guid.NewGuid().ToString("N") + ".ab",
                    assetNames = assets
                };
                var manifest = BuildPipeline.BuildAssetBundles(temp, new[] { build },
                    BuildAssetBundleOptions.ChunkBasedCompression | BuildAssetBundleOptions.StrictMode, target);
                if (!manifest) throw new InvalidOperationException("AssetBundle 构建失败，请查看 Unity Console。");
                var dependencies = manifest.GetAllDependencies(build.assetBundleName);
                report["bundle_dependencies"] = dependencies;
                if (dependencies.Length != 0)
                    throw new InvalidOperationException("归档依赖其他 AssetBundle，请将依赖放入同一归档。");
                Directory.CreateDirectory(Path.Combine(folder, "payloads"));
                const string relative = "payloads/0000.ab";
                File.Copy(Path.Combine(temp, build.assetBundleName), Path.Combine(folder, relative));
                foreach (var entry in entries)
                {
                    string path = paths[(string)entry["target"]].ToLowerInvariant();
                    entry["bundle"] = new Row { ["payload"] = 0, ["asset_path"] = path,
                        ["platform"] = platform, ["priority"] = settings.priority };
                }
                report["platform"] = platform;
                return new[] { relative };
            }
            finally { if (Directory.Exists(temp)) Directory.Delete(temp, true); }
        }

        // Export to a fresh child directory so earlier work is never overwritten.
        public static string Export(string directory, ExportSettings settings, GameObject[] world, GameObject[] ui)
        {
            var roles = new Dictionary<string, GameObject[]>();
            var worlds = TopLevel(world);
            var portraits = TopLevel(ui);
            if (worlds.Length > 0) roles["world"] = worlds;
            if (portraits.Length > 0) roles["ui"] = portraits;
            if (roles.Count == 0) throw new ArgumentException("请先选择对象或指定 Prefab 资源。");
            bool portable = settings.mode != ExportMode.Prefab;
            bool project = !string.IsNullOrWhiteSpace(settings.character);
            if (!project && settings.mode != ExportMode.Plan)
                throw new ArgumentException("构建预编译工程需要目标角色 ID。");
            string prefix = Path.Combine(Path.GetFullPath(directory), "BEM-" + DateTime.Now.ToString("yyyyMMdd-HHmmss"));
            string folder = prefix;
            for (int i = 2; Directory.Exists(folder); ++i) folder = prefix + "-" + i;
            var entries = new List<Row>();
            var issues = new List<Row>();
            var report = new Row { ["unity"] = Application.unityVersion, ["mode"] = settings.mode.ToString(),
                ["active_target"] = EditorUserBuildSettings.activeBuildTarget.ToString(),
                ["unmapped"] = issues, ["runtime_verified"] = false };
            foreach (var role in roles)
            {
                var entry = new Row { ["id"] = "unity." + role.Key, ["target"] = role.Key };
                if (portable)
                    new Hierarchy(settings, issues, role.Key).Collect(role.Value, entry);
                entries.Add(entry);
            }
            var plan = new Row { ["version"] = 1, ["entries"] = entries };
            Directory.CreateDirectory(folder);
            // Keep plan.json portable even when the project also has a bundle.
            if (portable) Save(Path.Combine(folder, "plan.json"), plan);
            string[] files = Array.Empty<string>();
            if (settings.mode != ExportMode.Plan)
            {
                try { files = Build(folder, settings, roles, entries, report); }
                catch (Exception ex)
                {
                    report["bundle_error"] = ex.Message;
                    Save(Path.Combine(folder, "export-report.json"), report);
                    if (!portable) throw;
                    Debug.LogWarning("BEM 已保留通用工程。预编译未完成。" + ex.Message);
                }
            }
            if (project)
            {
                var manifest = new Row {
                    ["schema"] = 2, ["package_id"] = settings.package, ["name"] = settings.title,
                    ["author"] = settings.author, ["version"] = settings.version,
                    ["target"] = new Row { ["character_id"] = settings.character.Trim() }, ["prefab_plan"] = plan
                };
                Save(Path.Combine(folder, "project.json"), new Row { ["manifest"] = manifest, ["payload_files"] = files });
            }
            Save(Path.Combine(folder, "export-report.json"), report);
            if (issues.Count > 0) Debug.LogWarning($"BEM 有 {issues.Count} 项未映射或需要目标组件。详见 {folder}/export-report.json");
            return folder;
        }
    }
}
