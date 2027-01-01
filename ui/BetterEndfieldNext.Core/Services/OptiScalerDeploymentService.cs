using System.Reflection;
using System.Security.Cryptography;
using System.Text.Json;

namespace BetterEndfieldNext.Core.Services;

internal enum OptiScalerDeploymentState
{
    /// <summary>缺少客户端路径、组件包或锁定清单，无法判断状态。</summary>
    Unavailable,
    NotInstalled,
    Installed,
    UpdateAvailable,
    /// <summary>客户端目录已有同名文件且不属于本软件，拒绝接管。</summary>
    Conflict
}

internal sealed record OptiScalerDeploymentStatus(
    OptiScalerDeploymentState State,
    string Message,
    bool CanInstall,
    bool CanUninstall,
    string? Version = null);

/// <summary>
/// 把 OptiScaler 部署到客户端目录。所有权模型与 <see cref="XInputDeploymentService"/>
/// 一致：SHA256 校验、JSON 清单、拒绝覆盖或删除非本软件安装的文件；区别是本功能
/// 为多文件部署，任一目标冲突即整体拒绝，不做部分部署。
///
/// 组件不随发布包分发。文件清单与哈希由 manifests/shared/optiscaler.lock.json 锁定，
/// 该文件在构建时内嵌进程序集，实际组件从 payloads/optiscaler/ 读取。锁定版本以外
/// 的文件一律不部署。
/// 背景与实测依据见 docs/ui/DISPLAY_PIPELINE.md。
/// </summary>
internal static class OptiScalerDeploymentService
{
    private const string ProductId = "BetterEndfieldNext.DisplayPipeline";
    private const string ManifestFileName = "BetterEndfieldNext.display.install.json";
    private const string PayloadDirectoryName = "optiscaler";
    private const string LockResourceName =
        "BetterEndfieldNext.Core.Assets.shared.optiscaler.lock.json";

    /// <summary>
    /// OptiScaler 主体的目标名。UnityPlayer.dll 静态导入 dxgi.dll，客户端目录下的
    /// 同名文件会在 UnityPlayer 加载时随即进入进程，早于图形设备创建。
    /// </summary>
    public const string PrimaryProxyName = "dxgi.dll";
    internal static readonly string[] ProxyNames = [PrimaryProxyName, "d3d12.dll", "winmm.dll", "version.dll",
        "dbghelp.dll", "wininet.dll", "winhttp.dll", "OptiScaler.dll"];

    private static bool IsProxy(string name) => ProxyNames.Any(proxy =>
        name.Equals(proxy, StringComparison.OrdinalIgnoreCase) || name.Equals(proxy + ".bak", StringComparison.OrdinalIgnoreCase));

    /// <summary>由生成器写出、不参与锁定哈希校验的受管配置文件。</summary>
    public const string ConfigFileName = "OptiScaler.ini";

    private static readonly JsonSerializerOptions JsonOptions = new()
    {
        WriteIndented = true,
        ReadCommentHandling = JsonCommentHandling.Skip,
        AllowTrailingCommas = true
    };

    private sealed record LockedFile(string Source, string Target, string Sha256);

    private sealed record LockFile(string Version, LockedFile[] Files, string? Notes);

    private sealed record DeployedFile(string Name, string Sha256);

    private sealed record DeploymentManifest(
        string Product,
        string OptiScalerVersion,
        DeployedFile[] Files,
        string[] PreexistingFiles,
        string InstallRoot,
        DateTimeOffset InstalledUtc,
        string? GameDirectory = null);

    private sealed record DeploymentPaths(
        string PayloadDirectory,
        string GameDirectory,
        string ManifestPath,
        string InstallRoot,
        LockFile Lock);

    public static async Task<OptiScalerDeploymentStatus> InspectAsync(
        string gameExecutablePath,
        string injectorPath)
    {
        DeploymentPaths paths;
        try
        {
            paths = await ResolvePathsAsync(gameExecutablePath, injectorPath, requirePayload: false);
        }
        catch (Exception exception) when (
            exception is InvalidOperationException or FileNotFoundException or
                InvalidDataException or JsonException)
        {
            return new OptiScalerDeploymentStatus(
                OptiScalerDeploymentState.Unavailable,
                exception.Message,
                false,
                false);
        }

        try
        {
            DeploymentManifest? manifest = await ReadManifestAsync(paths);
            if (File.Exists(paths.ManifestPath) && manifest is null)
                return new(OptiScalerDeploymentState.Conflict, "显示增强安装清单无法验证，已保留原文件。", false, false);
            if (!Directory.Exists(paths.PayloadDirectory))
                return new(OptiScalerDeploymentState.Unavailable, "组件包未随当前软件提供。", false, manifest is not null);
            var missing = new List<string>();
            var foreign = new List<string>();
            var stale = new List<string>();

            foreach (var file in DeploymentFiles(paths, manifest))
            {
                string target = Target(paths.GameDirectory, file.Target);
                if (!File.Exists(target))
                {
                    missing.Add(file.Target);
                    continue;
                }
                if (file.Target.Equals(ConfigFileName, StringComparison.OrdinalIgnoreCase))
                {
                    // 配置由生成器改写，内容必然偏离锁定哈希；存在即视为就绪。
                    // 所有权仍由清单记录，卸载时据此判断是否保留用户的手工改动。
                    continue;
                }
                string targetHash = await ComputeSha256Async(target);
                if (targetHash.Equals(file.Sha256, StringComparison.OrdinalIgnoreCase))
                {
                    continue;
                }
                if (IsOwnedFile(manifest, file.Target, targetHash))
                {
                    stale.Add(file.Target);
                }
                else
                {
                    foreign.Add(file.Target);
                }
            }

            bool isZh = LocalizationService.Instance.IsChinese;
            if (foreign.Count > 0)
            {
                return new OptiScalerDeploymentStatus(
                    OptiScalerDeploymentState.Conflict,
                    isZh
                        ? "客户端目录已有非本软件安装的同名文件（" + string.Join("、", foreign) + "）。为避免破坏其他加载器或客户端自带文件，不会覆盖或删除它们。"
                        : "Conflicting foreign files detected in game directory (" + string.Join(", ", foreign) + "). Will not overwrite or remove them.",
                    false,
                    manifest is not null,
                    manifest?.OptiScalerVersion);
            }

            bool anyOwned = manifest is not null;
            if (missing.Count == paths.Lock.Files.Length)
            {
                return new OptiScalerDeploymentStatus(
                    OptiScalerDeploymentState.NotInstalled,
                    isZh ? "尚未向客户端目录部署显示增强组件。" : "Display enhancement components are not yet deployed to game directory.",
                    true,
                    anyOwned);
            }
            if (missing.Count > 0 || stale.Count > 0)
            {
                return new OptiScalerDeploymentStatus(
                    OptiScalerDeploymentState.UpdateAvailable,
                    isZh
                        ? "客户端目录中的显示增强组件不完整或版本较旧，可更新或卸载。"
                        : "Display enhancement components in game directory are incomplete or outdated; can be updated or uninstalled.",
                    true,
                    anyOwned,
                    manifest?.OptiScalerVersion);
            }

            return new OptiScalerDeploymentStatus(
                OptiScalerDeploymentState.Installed,
                isZh ? $"显示增强组件已部署，版本 {paths.Lock.Version}。" : $"Display enhancement components deployed, version {paths.Lock.Version}.",
                false,
                anyOwned,
                paths.Lock.Version);
        }
        catch (Exception exception) when (
            exception is IOException or UnauthorizedAccessException or InvalidDataException)
        {
            bool isZh = LocalizationService.Instance.IsChinese;
            return new OptiScalerDeploymentStatus(
                OptiScalerDeploymentState.Unavailable,
                (isZh ? "无法检查显示增强状态：" : "Failed to inspect display enhancement: ") + exception.Message,
                false,
                false);
        }
    }

    public static async Task<OptiScalerDeploymentStatus> InstallAsync(
        string gameExecutablePath,
        string injectorPath)
    {
        DeploymentPaths paths = await ResolvePathsAsync(gameExecutablePath, injectorPath);
        OptiScalerDeploymentStatus status =
            await InspectAsync(gameExecutablePath, injectorPath);
        if (status.State is OptiScalerDeploymentState.Conflict
            or OptiScalerDeploymentState.Unavailable)
        {
            throw new IOException(status.Message);
        }

        var previous = await ReadManifestAsync(paths);
        var preexisting = new HashSet<string>(previous?.PreexistingFiles ?? [], StringComparer.OrdinalIgnoreCase);
        var staged = new List<(string Temporary, string Target, string? Original, string Written)>();
        var committed = new Stack<(string Target, string? Backup, string Written)>();
        var managed = new List<DeployedFile>();
        var tempFiles = new List<string>();
        try
        {
            foreach (var file in DeploymentFiles(paths, previous))
            {
                string target = Target(paths.GameDirectory, file.Target);
                string? original = File.Exists(target) ? await ComputeSha256Async(target) : null;
                if (original is not null)
                {
                    bool userFile = preexisting.Contains(file.Target) || !IsOwnedFile(previous, file.Target, original);
                    if (userFile)
                    {
                        // Existing templates and user edits are never overwritten.
                        if (!file.Target.Equals(ConfigFileName, StringComparison.OrdinalIgnoreCase) &&
                            !file.Sha256.Equals(original, StringComparison.OrdinalIgnoreCase))
                            throw new IOException($"显示组件目标文件已改变：{file.Target}");
                        preexisting.Add(file.Target);
                        continue;
                    }
                    if (file.Target.Equals(ConfigFileName, StringComparison.OrdinalIgnoreCase) ||
                        file.Sha256.Equals(original, StringComparison.OrdinalIgnoreCase))
                    {
                        managed.Add(new(file.Target, original));
                        continue;
                    }
                }

                string source = Target(paths.PayloadDirectory, file.Source);
                if (!File.Exists(source)) throw new FileNotFoundException($"组件包缺少 {file.Source}。", source);
                Directory.CreateDirectory(Path.GetDirectoryName(target)!);
                string temporary = target + "." + Guid.NewGuid().ToString("N") + ".tmp";
                File.Copy(source, temporary);
                tempFiles.Add(temporary);
                string hash = await ComputeSha256Async(temporary);
                if (!hash.Equals(file.Sha256, StringComparison.OrdinalIgnoreCase))
                    throw new InvalidDataException($"{file.Source} 的校验值与锁定清单不符，已中止部署。");
                staged.Add((temporary, target, original, hash));
                managed.Add(new(file.Target, hash));
                preexisting.Remove(file.Target);
            }

            foreach (var (temporary, target, original, written) in staged)
            {
                string? backup = null;
                if (original is null) File.Move(temporary, target);
                else
                {
                    if (!string.Equals(await ComputeSha256Async(target), original, StringComparison.OrdinalIgnoreCase))
                        throw new IOException("目标文件在安装期间发生变化，已取消部署。");
                    backup = temporary + ".bak";
                    File.Replace(temporary, target, backup);
                }
                committed.Push((target, backup, written));
            }
            await WriteManifestAsync(paths, managed.ToArray(), preexisting.ToArray());
        }
        catch (Exception failure)
        {
            var conflicts = new List<string>();
            foreach (var (target, backup, written) in committed)
            {
                try { await RestoreUnchangedAsync(target, backup, written); }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
                {
                    conflicts.Add(backup is null ? target : $"{target} ({backup})");
                }
            }
            if (conflicts.Count != 0)
                throw new IOException("部署未完成，以下文件已更改或被占用，未能回滚：" + string.Join("、", conflicts), failure);
            throw;
        }
        finally
        {
            foreach (string temporary in tempFiles) TryDelete(temporary);
        }
        foreach (var (_, backup, _) in committed) if (backup is not null) TryDelete(backup);
        return new(OptiScalerDeploymentState.Installed, $"显示增强组件已部署，版本 {paths.Lock.Version}。",
            false, managed.Count > 0, paths.Lock.Version);
    }

    internal static async Task RestoreUnchangedAsync(string path, string? backup, string written)
    {
        if (new FileInfo(path).LinkTarget is not null ||
            !string.Equals(written, await ComputeSha256Async(path), StringComparison.OrdinalIgnoreCase))
            throw new IOException($"回滚前文件已更改，已保留现有文件和备份。请检查 {path} {backup}");
        if (backup is null) File.Delete(path);
        else File.Move(backup, path, overwrite: true);
    }

    private static IEnumerable<LockedFile> DeploymentFiles(DeploymentPaths paths, DeploymentManifest? manifest)
    {
        string? proxy = manifest?.Files.FirstOrDefault(file => IsProxy(file.Name))?.Name;
        foreach (var file in paths.Lock.Files)
            yield return proxy is not null && file.Target == PrimaryProxyName ? file with { Target = proxy } : file;
    }

    public static async Task UninstallAsync(string gameExecutablePath, string injectorPath)
    {
        var paths = await ResolvePathsAsync(gameExecutablePath, injectorPath, requirePayload: false);
        if (!File.Exists(paths.ManifestPath)) return;
        var manifest = await ReadManifestAsync(paths) ??
            throw new IOException("显示增强安装清单无法验证，已保留原文件。");
        var retained = new List<string>();
        foreach (var file in manifest.Files)
        {
            if (manifest.PreexistingFiles.Contains(file.Name, StringComparer.OrdinalIgnoreCase)) continue;
            string target = Target(paths.GameDirectory, file.Name);
            if (!File.Exists(target)) continue;
            if (!string.Equals(await ComputeSha256Async(target), file.Sha256, StringComparison.OrdinalIgnoreCase))
            {
                retained.Add(file.Name);
                continue;
            }
            File.Delete(target);
            TryRemoveEmptyDirectory(paths.GameDirectory, file.Name);
        }
        if (retained.Count > 0)
            throw new IOException("已保留被改动的文件和安装清单：" + string.Join("、", retained));
        File.Delete(paths.ManifestPath);
    }

    internal static async Task RenameAsync(string executable, string injector, string from, string to)
    {
        if (!IsProxy(from) || !IsProxy(to)) throw new ArgumentException("不支持的组件文件名。");
        var paths = await ResolvePathsAsync(executable, injector, requirePayload: false);
        var manifest = await ReadManifestAsync(paths);
        string source = Target(paths.GameDirectory, from);
        string destination = Target(paths.GameDirectory, to);
        bool managed = manifest is not null && !manifest.PreexistingFiles.Contains(from, StringComparer.OrdinalIgnoreCase)
            && IsOwnedFile(manifest, from, await ComputeSha256Async(source));
        File.Move(source, destination);
        if (managed && manifest is not null)
        {
            try
            {
                var files = manifest.Files.Select(item => item.Name.Equals(from, StringComparison.OrdinalIgnoreCase)
                    ? item with { Name = to } : item).ToArray();
                await WriteManifestRawAsync(paths.ManifestPath, manifest with { Files = files });
            }
            catch { File.Move(destination, source); throw; }
        }
    }

    // Only update an ownership receipt if the previous bytes still belonged
    // to us. Applying some keys to a user's INI never transfers ownership.
    internal static async Task SaveConfigurationAsync(string executable, string injector, DisplayIni ini)
    {
        var paths = await ResolvePathsAsync(executable, injector, requirePayload: false);
        var manifest = await ReadManifestAsync(paths);
        string path = Target(paths.GameDirectory, ConfigFileName);
        if (manifest is null || !File.Exists(path) ||
            manifest.PreexistingFiles.Contains(ConfigFileName, StringComparer.OrdinalIgnoreCase) ||
            !IsOwnedFile(manifest, ConfigFileName, await ComputeSha256Async(path)))
        {
            ini.Save();
            return;
        }

        string backup = path + "." + Guid.NewGuid().ToString("N") + ".bak";
        // Record exactly what we wrote, even if an external editor saves
        // between the atomic replace and publication of the ownership manifest.
        string hash = Convert.ToHexString(SHA256.HashData(ini.Save(backup)));
        try
        {
            var files = manifest.Files.Select(item => item.Name.Equals(ConfigFileName, StringComparison.OrdinalIgnoreCase)
                ? item with { Sha256 = hash } : item).ToArray();
            await WriteManifestRawAsync(paths.ManifestPath, manifest with { Files = files });
        }
        catch { await RestoreUnchangedAsync(path, backup, hash); throw; }
        TryDelete(backup);
    }

    private static async Task<DeploymentPaths> ResolvePathsAsync(
        string gameExecutablePath,
        string injectorPath, bool requirePayload = true)
    {
        if (!RuntimePathDiscoveryService.IsGameExecutable(gameExecutablePath))
        {
            throw new FileNotFoundException("未找到有效的 Endfield.exe。", gameExecutablePath);
        }
        string installRoot = "";
        try { installRoot = ConfigurationService.ResolveInstallRoot(injectorPath); }
        catch (InvalidOperationException) when (!requirePayload) { }

        // 锁定清单是完整性来源，随程序集内嵌而非以散文件随安装目录分发，
        // 避免被替换后绕过哈希校验。
        LockFile? lockFile;
        await using (Stream? stream = Assembly.GetExecutingAssembly()
            .GetManifestResourceStream(LockResourceName))
        {
            if (stream is null)
            {
                throw new FileNotFoundException(
                    "缺少内嵌的 OptiScaler 锁定清单，无法确定要部署的文件与版本。",
                    LockResourceName);
            }
            lockFile = await JsonSerializer.DeserializeAsync<LockFile>(stream, JsonOptions);
        }
        if (lockFile is null || string.IsNullOrWhiteSpace(lockFile.Version))
        {
            throw new InvalidDataException("OptiScaler 锁定清单格式无效。");
        }
        if (lockFile.Files.Length == 0)
        {
            throw new InvalidDataException(
                "OptiScaler 锁定清单尚未固定版本与文件哈希，显示增强不可用。");
        }
        foreach (LockedFile file in lockFile.Files)
        {
            // 允许单层子目录（发布包的 D3D12_Optiscaler/ 与 Licenses/ 需要），
            // 但拒绝绝对路径与任何形式的向上穿越。
            if (!IsSafeRelativePath(file.Source) || !IsSafeRelativePath(file.Target))
            {
                throw new InvalidDataException(
                    $"锁定清单包含非法路径：{file.Source} -> {file.Target}。");
            }
        }

        string payloadDirectory = installRoot.Length == 0 ? "" : Path.Combine(installRoot, "payloads", PayloadDirectoryName);
        if (requirePayload && !Directory.Exists(payloadDirectory))
        {
            bool isZh = LocalizationService.Instance.IsChinese;
            throw new FileNotFoundException(
                isZh ? "组件包未随当前软件提供，请先获取 OptiScaler 组件。"
                     : "Payload package is not bundled with the current release. Please obtain OptiScaler payloads first.",
                payloadDirectory);
        }
        string gameDirectory = Path.GetDirectoryName(Path.GetFullPath(gameExecutablePath)) ??
            throw new InvalidOperationException(LocalizationService.Instance.IsChinese ? "客户端目录无效。" : "Invalid game directory.");

        return new DeploymentPaths(
            payloadDirectory,
            gameDirectory,
            Target(gameDirectory, ManifestFileName),
            installRoot,
            lockFile);
    }

    private static async Task WriteManifestAsync(
        DeploymentPaths paths,
        DeployedFile[] files,
        string[] preexisting)
    {
        var manifest = new DeploymentManifest(
            ProductId,
            paths.Lock.Version,
            files,
            preexisting,
            paths.InstallRoot,
            DateTimeOffset.UtcNow,
            paths.GameDirectory);
        await WriteManifestRawAsync(paths.ManifestPath, manifest);
    }

    private static async Task WriteManifestRawAsync(
        string manifestPath,
        DeploymentManifest manifest)
    {
        string temporary = manifestPath + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            await File.WriteAllTextAsync(
                temporary,
                JsonSerializer.Serialize(manifest, JsonOptions));
            File.Move(temporary, manifestPath, overwrite: true);
        }
        finally
        {
            TryDelete(temporary);
        }
    }

    private static async Task<DeploymentManifest?> ReadManifestAsync(DeploymentPaths paths)
    {
        string path = paths.ManifestPath;
        if (!File.Exists(path))
        {
            return null;
        }
        try
        {
            await using FileStream stream = File.OpenRead(path);
            DeploymentManifest? manifest =
                await JsonSerializer.DeserializeAsync<DeploymentManifest>(stream, JsonOptions);
            if (manifest?.Product != ProductId || manifest.Files is null || manifest.PreexistingFiles is null ||
                string.IsNullOrWhiteSpace(manifest.InstallRoot) || !Path.IsPathFullyQualified(manifest.InstallRoot) ||
                (manifest.GameDirectory is not null && !string.Equals(manifest.GameDirectory, paths.GameDirectory, StringComparison.OrdinalIgnoreCase)))
                return null;
            var allowed = paths.Lock.Files.Select(file => file.Target).ToHashSet(StringComparer.OrdinalIgnoreCase);
            var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach (var file in manifest.Files)
                if (file is null || !IsSafeRelativePath(file.Name) || !seen.Add(file.Name) ||
                    (!allowed.Contains(file.Name) && !IsProxy(file.Name)) ||
                    file.Sha256 is not { Length: 64 } || !file.Sha256.All(Uri.IsHexDigit)) return null;
            return manifest.Files.Count(file => IsProxy(file.Name)) > 1 ? null : manifest;
        }
        catch (JsonException)
        {
            return null;
        }
    }

    /// <summary>
    /// 相对路径合法性：非空、非绝对、不含盘符或根、且规范化后仍位于起点之下。
    /// 直接比较规范化结果而不是过滤 ".." 字符串，避免被编码或分隔符变体绕过。
    /// </summary>
    private static string Target(string directory, string name)
    {
        if (!IsSafeRelativePath(name)) throw new InvalidDataException("非法显示组件路径。");
        string path = Path.GetFullPath(Path.Combine(directory, name));
        for (string? item = path; item is not null && item.Length >= directory.Length; item = Path.GetDirectoryName(item))
            if ((File.Exists(item) || Directory.Exists(item)) && (File.GetAttributes(item) & FileAttributes.ReparsePoint) != 0)
                throw new InvalidDataException("不支持通过目录链接部署显示组件。");
        return path;
    }

    private static bool IsSafeRelativePath(string path)
    {
        if (string.IsNullOrWhiteSpace(path) ||
            Path.IsPathRooted(path) || path.Split(['/', '\\']).Any(part => part is "" or "." or "..") ||
            path.Contains(':', StringComparison.Ordinal))
        {
            return false;
        }
        string root = Path.GetFullPath("X:\\betterendfield-path-probe");
        string combined = Path.GetFullPath(Path.Combine(root, path));
        return combined.StartsWith(
            root + Path.DirectorySeparatorChar,
            StringComparison.OrdinalIgnoreCase);
    }

    /// <summary>删除部署时创建、现已为空的子目录，不触碰客户端自有目录。</summary>
    private static void TryRemoveEmptyDirectory(string gameDirectory, string relativePath)
    {
        string? relativeDirectory = Path.GetDirectoryName(relativePath);
        if (string.IsNullOrEmpty(relativeDirectory))
        {
            return;
        }
        string directory = Path.Combine(gameDirectory, relativeDirectory);
        try
        {
            if (Directory.Exists(directory) &&
                !Directory.EnumerateFileSystemEntries(directory).Any())
            {
                Directory.Delete(directory);
            }
        }
        catch (IOException)
        {
        }
        catch (UnauthorizedAccessException)
        {
        }
    }

    private static bool IsOwnedFile(
        DeploymentManifest? manifest,
        string name,
        string targetHash) =>
        manifest is not null &&
        manifest.Files.Any(file =>
            file.Name.Equals(name, StringComparison.OrdinalIgnoreCase) &&
            file.Sha256.Equals(targetHash, StringComparison.OrdinalIgnoreCase));

    private static async Task<string> ComputeSha256Async(string path)
    {
        await using FileStream stream = File.OpenRead(path);
        byte[] digest = await SHA256.HashDataAsync(stream);
        return Convert.ToHexString(digest);
    }

    private static void TryDelete(string path)
    {
        try
        {
            if (File.Exists(path))
            {
                File.Delete(path);
            }
        }
        catch (IOException)
        {
        }
        catch (UnauthorizedAccessException)
        {
        }
    }
}
