using BetterEndfieldNext.Core.Models;

namespace BetterEndfieldNext.Core.Services;

// Patch the installed version in place. If there is no active INI yet,
// project onto the shipped template without inventing unsupported keys.
internal static class OptiScalerConfigurationService
{
    private const string TemplateFileName = "OptiScaler.ini";

    /// <summary>Windows 11 的首个内部版本号，用于区分 Win10 的 FSR4 额外要求。</summary>
    private const int Windows11Build = 22000;

    private static bool IsWindows10 => Environment.OSVersion.Version.Build < Windows11Build;

    public static async Task<IReadOnlyList<string>> ApplyAsync(
        string gameExecutablePath,
        string injectorPath,
        DisplayConfiguration configuration,
        GpuInfo gpu)
    {
        if (!configuration.Enabled || configuration.Backend == UpscalerBackend.Disabled)
            return ["显示增强设置已关闭，未改写游戏配置。已安装的组件可在显示增强页单独停用或卸载。"];
        if (!RuntimePathDiscoveryService.IsGameExecutable(gameExecutablePath))
            throw new FileNotFoundException("未找到有效的 Endfield.exe。", gameExecutablePath);
        string directory = Path.GetDirectoryName(Path.GetFullPath(gameExecutablePath))!;
        string target = Path.Combine(directory, TemplateFileName);
        string? template = null;
        if (!File.Exists(target))
        {
            template = Path.Combine(ConfigurationService.ResolveInstallRoot(injectorPath), "payloads", "optiscaler", TemplateFileName);
            if (!File.Exists(template)) throw new FileNotFoundException("组件包缺少 OptiScaler.ini 模板。", template);
        }
        var ini = new DisplayIni(target, template);
        var managed = BuildOverrides(configuration).ToDictionary(pair => $"{pair.Key.Section}.{pair.Key.Key}", pair => pair.Value);
        var existing = ini.Read(managed.Keys);
        if (!existing.ContainsKey("Upscalers.Dx11Upscaler") && !existing.ContainsKey("Upscalers.VulkanUpscaler"))
            throw new InvalidDataException("当前 OptiScaler.ini 缺少适用的超分后端配置，未改写文件。");
        foreach (var key in existing.Keys) ini.Set(key, managed[key]);
        await OptiScalerDeploymentService.SaveConfigurationAsync(gameExecutablePath, injectorPath, ini);
        var notes = DescribeNotes(configuration, gpu).ToList();
        var missing = managed.Keys.Except(existing.Keys, StringComparer.OrdinalIgnoreCase).ToArray();
        if (missing.Length > 0) notes.Add("当前组件不含以下选项，已跳过：" + string.Join("、", missing));
        return notes;
    }

    private static Dictionary<(string Section, string Key), string> BuildOverrides(
        DisplayConfiguration configuration)
    {
        bool fsr4 = configuration.Backend
            is UpscalerBackend.Fsr4Fp8 or UpscalerBackend.Fsr4Int8;

        // fsr31_12 是 FSR4 的选择值：DX11 走 dx11on12、Vulkan 走 VKon12，两者都经
        // DX12 interop。客户端无 DX12 后端，因此这两个键都要写。
        string upscaler = configuration.Backend switch
        {
            UpscalerBackend.Fsr4Fp8 or UpscalerBackend.Fsr4Int8 => "fsr31_12",
            UpscalerBackend.Fsr31 => "fsr31",
            UpscalerBackend.XeSS => "xess",
            _ => "auto"
        };

        var overrides = new Dictionary<(string, string), string>
        {
            [("Upscalers", "Dx11Upscaler")] = upscaler,
            [("Upscalers", "VulkanUpscaler")] = upscaler,

            // 客户端的 FSR3 为引擎内置，没有 FidelityFX API DLL 可挂，只能拦 DLSS 输入。
            [("Inputs", "EnableDlssInputs")] = "true",

            [("FSR", "Fsr4Update")] = Boolean(fsr4),
            [("FSR", "Fsr4ForceEnableInt8")] =
                Boolean(configuration.Backend == UpscalerBackend.Fsr4Int8),
            // Win10 上 FSR4 需要升级 Agility SDK，依赖随包部署的 D3D12_Optiscaler 目录。
            [("FSR", "FsrAgilitySDKUpgrade")] = Boolean(fsr4 && IsWindows10),

            [("Spoofing", "Dxgi")] = Boolean(configuration.GpuSpoofing),
            // 客户端走完整 Streamline 栈，DLSS 调用不经裸 NGX，需单独放开该层的欺骗。
            [("Spoofing", "StreamlineSpoofing")] = Boolean(configuration.GpuSpoofing),

            // 客户端已有原生 DLSS 帧生成，上游也建议 OptiFG 仅用于无原生 FG 的场景。
            [("FrameGen", "Enabled")] = "false",
            [("FrameGen", "FGInput")] = "nofg",
            [("FrameGen", "FGOutput")] = "nofg",

            [("Dx11withDx12", "UseDelayedInit")] = Boolean(fsr4),

            [("Log", "LogToFile")] = Boolean(configuration.Diagnostics),
            [("Log", "LogLevel")] = configuration.Diagnostics ? "0" : "auto"
        };
        return overrides;
    }

    private static IReadOnlyList<string> DescribeNotes(
        DisplayConfiguration configuration,
        GpuInfo gpu)
    {
        var notes = new List<string>();
        if (configuration.GpuSpoofing)
        {
            notes.Add(
                "已启用 GPU 欺骗。客户端的 FSR3 为引擎内置、无可拦截的 FidelityFX API，" +
                "只有让客户端暴露 DLSS 选项才能接管；请在客户端【画质提升】中选择 NVIDIA DLSS。");
        }
        if (configuration.RequiresInteropTuning)
        {
            notes.Add(
                "FSR4 经 DX12 interop 运行，客户端的 DX11 与 Vulkan 后端都会额外承担一层" +
                "同步开销，实际代价高于原生 DX12 游戏的公开实测数据。");
        }
        if (configuration.Backend == UpscalerBackend.Fsr4Int8 &&
            gpu.Architecture == GpuArchitecture.AmdRdna2)
        {
            notes.Add(
                "已为 RDNA2 强制启用 INT8 模型。该架构无 WMMA 指令，模型以 DP4a 模拟运行，" +
                "建议与客户端原生 FSR3 做等帧率画质对比后再决定是否保留。");
        }
        if (configuration.RequiresInteropTuning && IsWindows10)
        {
            notes.Add(
                "检测到 Windows 10，已启用 Agility SDK 升级；该选项依赖客户端目录下的 " +
                "D3D12_Optiscaler 文件夹，卸载时会一并移除。");
        }
        notes.Add("覆盖层默认由 Insert 键呼出，与战斗统计模块的 F11/F12 不冲突。");
        return notes;
    }

    private static string Boolean(bool value) => value ? "true" : "false";
}
