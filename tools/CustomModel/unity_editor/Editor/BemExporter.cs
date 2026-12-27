using System;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace BetterEndfield.Bem
{
    public sealed class BemExporter : EditorWindow
    {
        [SerializeField] ExportSettings options = new ExportSettings();
        [SerializeField] GameObject world, ui;
        [SerializeField] int target, pack;
        Vector2 scroll;

        [MenuItem("Tools/Better Endfield/BEM 2.0 Exporter")]
        static void Open() => GetWindow<BemExporter>("BEM 2.0 Preview");

        void OnGUI()
        {
            scroll = EditorGUILayout.BeginScrollView(scroll);
            options.mode = (ExportMode)EditorGUILayout.Popup("导出内容", (int)options.mode,
                new[] { "通用计划", "预编译 Prefab", "通用计划 + 预编译" });
            target = EditorGUILayout.Popup("目标", target, new[] { "World", "UI", "World + UI" });
            bool portable = options.mode != ExportMode.Prefab;
            bool bundle = options.mode != ExportMode.Plan;
            if (bundle)
            {
                EditorGUILayout.LabelField("当前构建目标", EditorUserBuildSettings.activeBuildTarget.ToString());
                if (target != 1) world = (GameObject)EditorGUILayout.ObjectField("World Prefab", world, typeof(GameObject), false);
                if (target != 0) ui = (GameObject)EditorGUILayout.ObjectField("UI Prefab", ui, typeof(GameObject), false);
                if (portable) options.priority = EditorGUILayout.IntField("预编译优先级", options.priority);
                EditorGUILayout.HelpBox("预编译会替换整个目标根，仅适用于当前构建平台。负优先级先尝试通用计划。", MessageType.Warning);
            }
            else EditorGUILayout.LabelField("导出当前选择", string.Join(", ", Selection.gameObjects.Select(x => x.name)));
            if (portable)
            {
                options.parent = EditorGUILayout.TextField("父级挂点", options.parent);
                options.editExisting = EditorGUILayout.Toggle("按路径更新已有节点", options.editExisting);
                options.materialValues = EditorGUILayout.Toggle("导出材质数值", options.materialValues);
                options.physics = (ClothPreset)EditorGUILayout.EnumPopup("骨链预设", options.physics);
            }
            options.character = EditorGUILayout.TextField("角色 ID", options.character);
            bool project = !string.IsNullOrWhiteSpace(options.character);
            if (project)
            {
                options.package = EditorGUILayout.TextField("Package ID", options.package);
                options.title = EditorGUILayout.TextField("作品名称", options.title);
                options.author = EditorGUILayout.TextField("作者", options.author);
                options.version = EditorGUILayout.TextField("版本", options.version);
                pack = EditorGUILayout.Popup("调用 BEM 工具", pack, new[] { "只导出工程", "打包并验证 BEM", "打包并验证 BEM 与 ZIP" });
            }
            else if (!bundle) EditorGUILayout.HelpBox("角色 ID 留空时只导出通用计划及报告。", MessageType.Info);
            if (GUILayout.Button("选择输出目录并导出"))
            {
                string directory = EditorUtility.OpenFolderPanel("导出到新子目录", "", "");
                if (directory.Length > 0) try
                {
                    if (bundle && ((target != 1 && !world) || (target != 0 && !ui)))
                        throw new ArgumentException("请为各目标指定完整的 Prefab 资源。");
                    var selected = Selection.GetFiltered<GameObject>(SelectionMode.TopLevel);
                    string folder = BemExport.Export(directory, options,
                        target == 1 ? null : bundle ? new[] { world } : selected,
                        target == 0 ? null : bundle ? new[] { ui } : selected);
                    Debug.Log("BEM 导出目录 " + folder);
                    if (project && pack != 0)
                    {
                        string cli = EditorUtility.OpenFilePanel("选择 BetterEndfieldNext.BemConverter", "", "");
                        if (cli.Length > 0) Pack(folder, cli, pack == 2);
                    }
                    EditorUtility.RevealInFinder(folder);
                }
                catch (Exception error) { Debug.LogException(error); EditorUtility.DisplayDialog("BEM", error.Message, "确定"); }
            }
            EditorGUILayout.EndScrollView();
        }

        void OnSelectionChange() => Repaint();

        public static void Pack(string folder, string executable, bool zip)
        {
            void Run(string args)
            {
                using var process = System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo {
                    WorkingDirectory = folder, FileName = Path.GetFullPath(executable), Arguments = args,
                    UseShellExecute = false, CreateNoWindow = true, RedirectStandardError = true, RedirectStandardOutput = true
                });
                var errors = process.StandardError.ReadToEndAsync();
                var output = process.StandardOutput.ReadToEndAsync();
                process.WaitForExit();
                if (process.ExitCode != 0) throw new InvalidOperationException(args + "\n" + errors.Result + "\n" + output.Result);
            }
            Run("pack project.json -o model.bem");
            Run("validate model.bem --report validation.json");
            if (!zip) return;
            Run("pack-zip model.bem -o model.zip");
            Run("validate model.zip --report validation-zip.json");
        }
    }
}
