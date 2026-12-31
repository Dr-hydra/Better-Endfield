namespace BetterEndfieldNext.Core.Services;

// Keep the previous files until both the registry and the corresponding native
// settings have committed. Staged data always resides on the destination volume.
internal static class VoicePublication
{
    internal static FileStream Acquire(string directory, string name)
    {
        Directory.CreateDirectory(directory);
        return new FileStream(Path.Combine(directory, name), FileMode.OpenOrCreate,
            FileAccess.ReadWrite, FileShare.None, 1, FileOptions.DeleteOnClose);
    }

    internal static async Task PublishAsync(IEnumerable<(string Path, string? Staged)> files, Func<Task>? saveSettings)
    {
        var committed = new Stack<(string Path, string? Backup)>();
        try
        {
            foreach (var (path, staged) in files)
            {
                if (File.Exists(path))
                {
                    string backup = path + "." + Guid.NewGuid().ToString("N") + ".old";
                    if (staged is null) File.Move(path, backup);
                    else File.Replace(staged, path, backup);
                    committed.Push((path, backup));
                }
                else if (staged is not null)
                {
                    File.Move(staged, path);
                    committed.Push((path, null));
                }
            }
            if (saveSettings is not null) await saveSettings();
        }
        catch (Exception error)
        {
            var failures = new List<Exception> { error };
            foreach (var (path, backup) in committed)
            {
                try
                {
                    if (backup is null) File.Delete(path);
                    else File.Move(backup, path, overwrite: true);
                }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { failures.Add(ex); }
            }
            if (failures.Count > 1) throw new AggregateException("语音目录回滚未完成，请检查保留的 .old 文件。", failures);
            throw;
        }
        foreach (var (_, backup) in committed) if (backup is not null) Clean(backup);
    }

    internal static bool Clean(string path, bool directory = false)
    {
        try
        {
            if (!directory) File.Delete(path);
            else if (Directory.Exists(path)) Directory.Delete(path, recursive: true);
            return true;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            System.Diagnostics.Trace.TraceWarning("未能清理语音临时文件 {0}。", path);
            return false;
        }
    }
}
