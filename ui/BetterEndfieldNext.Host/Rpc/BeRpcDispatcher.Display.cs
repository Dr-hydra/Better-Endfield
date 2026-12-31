using System.Diagnostics;
using System.Text.Json;
using BetterEndfieldNext.Core.Services;

namespace BetterEndfieldNext.Host.Rpc;

public sealed partial class BeRpcDispatcher
{
    private static readonly string[] OptiNames = OptiScalerDeploymentService.ProxyNames;
    private static readonly string[] ReShadeNames = ["dxgi.dll", "d3d11.dll", "ReShade64.dll", "d3d12-ReShade64.dll"];
    private static readonly string[] OptiKeys = ["Upscalers.Dx11Upscaler", "Upscalers.Dx12Upscaler",
        "Upscalers.VulkanUpscaler", "FrameGen.Enabled", "FrameGen.FGInput", "FrameGen.FGOutput",
        "Menu.OverlayMenu", "Menu.ShortcutKey", "Menu.ShowFps", "Log.LogToFile", "Plugins.LoadReshade", "Inputs.EnableDlssInputs",
        "Spoofing.Dxgi", "Spoofing.Vulkan", "Spoofing.StreamlineSpoofing", "Spoofing.SpoofedGPUName",
        "Spoofing.SpoofedVendorId", "Spoofing.SpoofedDeviceId"];
    private static readonly string[] ReShadeKeys = ["GENERAL.PresetPath", "GENERAL.StartupPresetPath", "GENERAL.PerformanceMode",
        "INPUT.KeyOverlay", "INPUT.KeyEffects", "OVERLAY.ShowFPS", "OVERLAY.ShowFrameTime", "GENERAL.SkipLoadingDisabledEffects"];

    private async Task<JsonElement> ManageDisplayAsync(string method, JsonElement? args, CancellationToken ct)
    {
        await _configurationGate.WaitAsync(ct);
        try
        {
            string exe = (await ConfigurationService.LoadAppSettingsAsync()).GameExecutablePath;
            string directory = File.Exists(exe) && Path.GetFileName(exe).Equals("Endfield.exe", StringComparison.OrdinalIgnoreCase)
                ? Path.GetDirectoryName(Path.GetFullPath(exe))! : "";
            if (method != "display.files")
            {
                if (directory.Length == 0 || !directory.Equals(RequiredText(args, "directory"), StringComparison.OrdinalIgnoreCase))
                    throw new IOException("游戏目录已变更，请刷新后重试。");
                string component = RequiredText(args, "component");
                bool opt = component switch { "OptiScaler" => true, "ReShade" => false, _ => throw new ArgumentException() };
                if (method == "display.rename")
                {
                    string from = RequiredText(args, "from"), to = RequiredText(args, "to");
                    var names = opt ? OptiNames : ReShadeNames;
                    if (!AllowedName(names, from) || !AllowedName(names, to) ||
                        IdentifyDll(directory, from).Component != component)
                        throw new IOException("无法确认 DLL 归属，请刷新后重试。");
                    string target = Path.Combine(directory, to);
                    if (File.Exists(target) || Directory.Exists(target))
                        throw new IOException("目标文件名已被占用，未覆盖任何文件。");
                    if (opt) await OptiScalerDeploymentService.RenameAsync(exe, _injectorPath, from, to);
                    else File.Move(Path.Combine(directory, from), target);
                }
                else
                {
                    string path = Path.Combine(directory, component + ".ini");
                    if (!File.Exists(path) && !(opt ? OptiNames : ReShadeNames).Any(name =>
                        IdentifyDll(directory, name).Component == component || IdentifyDll(directory, name + ".bak").Component == component))
                        throw new IOException("未找到组件，请先安装并刷新。");
                    var ini = new DisplayIni(path);
                    var keys = opt ? OptiKeys : ReShadeKeys;
                    var current = ini.Read(keys);
                    foreach (var change in RequiredParameter(args, "changes").EnumerateArray())
                    {
                        string key = RequiredText(change, "key");
                        if (!keys.Contains(key)) throw new ArgumentException();
                        if (current.GetValueOrDefault(key) != OptionalText(change, "previous"))
                            throw new IOException("配置文件已更改，请刷新后重试。");
                        ini.Set(key, OptionalText(change, "value") ?? throw new ArgumentException());
                    }
                    if (opt) await OptiScalerDeploymentService.SaveConfigurationAsync(exe, _injectorPath, ini);
                    else ini.Save();
                    return DesktopResult(new { ok = true });
                }
            }
            return DesktopResult(InspectDisplayFiles(directory));
        }
        finally { _configurationGate.Release(); }
    }

    private static bool AllowedName(string[] names, string file) => names.Any(name =>
        file.Equals(name, StringComparison.OrdinalIgnoreCase) || file.Equals(name + ".bak", StringComparison.OrdinalIgnoreCase));

    private static (string Component, string Version) IdentifyDll(string directory, string name)
    {
        string path = Path.Combine(directory, name);
        if (!File.Exists(path) || new FileInfo(path).LinkTarget != null) return ("", "");
        FileVersionInfo version;
        try { version = FileVersionInfo.GetVersionInfo(path); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { return ("", ""); }
        var identity = $"{version.ProductName} {version.FileDescription} {version.OriginalFilename}";
        if (string.IsNullOrWhiteSpace(identity)) identity = name;
        string product = identity.Contains("OptiScaler", StringComparison.OrdinalIgnoreCase) ? "OptiScaler" :
            identity.Contains("ReShade", StringComparison.OrdinalIgnoreCase) ? "ReShade" : "";
        return (product, version.ProductVersion ?? version.FileVersion ?? "");
    }

    private static DisplayFilesState InspectDisplayFiles(string directory)
    {
        var occupied = new List<string>();
        var opt = new List<DisplayDll>();
        var reshade = new List<DisplayDll>();
        if (directory.Length > 0)
        {
            foreach (var name in OptiNames.Union(ReShadeNames).SelectMany(n => new[] { n, n + ".bak" }))
            {
                var path = Path.Combine(directory, name);
                if (!File.Exists(path) && !Directory.Exists(path)) continue;
                occupied.Add(name);
                var (component, version) = IdentifyDll(directory, name);
                if (component == "OptiScaler" && AllowedName(OptiNames, name)) opt.Add(new(name, version));
                if (component == "ReShade" && AllowedName(ReShadeNames, name)) reshade.Add(new(name, version));
            }
        }

        DisplayComponentState Read(string component, List<DisplayDll> files, string[] names, string[] keys)
        {
            var path = Path.Combine(directory, component + ".ini");
            bool exists = directory.Length > 0 && File.Exists(path);
            try
            {
                var ini = exists ? new DisplayIni(path) : null;
                return new([.. files], names, exists, null, ini?.Read(keys) ?? [], ini?.UsesFfx ?? false);
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or System.Text.DecoderFallbackException)
            {
                return new([.. files], names, exists, ex.Message, [], false);
            }
        }

        return new(directory, [.. occupied], Read("OptiScaler", opt, OptiNames, OptiKeys),
            Read("ReShade", reshade, ReShadeNames, ReShadeKeys));
    }
}
