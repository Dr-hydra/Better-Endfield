using System.Runtime.CompilerServices;
using System.Text;

namespace BetterEndfieldNext.Core.Services;

internal sealed class SettingsChangedException(string path)
    : IOException($"配置已在其他窗口中修改，请刷新后重试。{Path.GetFileName(path)}");

// A default snapshot from an unreadable document is useful for display only.
// Keep source text outside the RPC contract so a stale edit can never replace it.
internal static class SettingsFile
{
    private sealed record Source(string? Text, Exception? Error);
    private static readonly ConditionalWeakTable<object, Source> Sources = new();
    private static readonly UTF8Encoding Utf8 = new(false, true);

    internal static T Remember<T>(T document, string? text, Exception? error = null) where T : class
    {
        Sources.AddOrUpdate(document, new(text, error));
        return document;
    }

    internal static bool Unreadable(object document) =>
        Sources.TryGetValue(document, out var source) && source.Error is not null;

    internal static string? Original(object document, string path)
    {
        if (!Sources.TryGetValue(document, out var source)) return null;
        if (source.Error is not null)
            throw new IOException($"无法读取 {Path.GetFileName(path)}，已保留原文件。请修复后重试。", source.Error);
        return source.Text;
    }

    internal static async Task<string?> ReadAsync(string path)
    {
        for (int attempt = 0; ; attempt++)
        {
            try
            {
                await using var file = new FileStream(path, FileMode.Open, FileAccess.Read,
                    FileShare.Read | FileShare.Delete, 4096, FileOptions.Asynchronous);
                using var reader = new StreamReader(file, Utf8, detectEncodingFromByteOrderMarks: true);
                return await reader.ReadToEndAsync().ConfigureAwait(false);
            }
            catch (Exception ex) when (ex is FileNotFoundException or DirectoryNotFoundException) { return null; }
            catch (IOException ex) when (attempt < 2 && (ex.HResult & 0xffff) is 32 or 33)
            {
                // Transient Windows sharing or lock violation while another program publishes its update.
                await Task.Delay(25).ConfigureAwait(false);
            }
        }
    }

    internal sealed record Edit(string Path, string? Original, string Updated, Encoding? Encoding = null)
    {
        internal string Temporary { get; } = Path + "." + Guid.NewGuid().ToString("N") + ".tmp";
        internal string Backup => Temporary + ".bak";
    }

    // All management processes, including the OmniMix CLI, share this short
    // publication lock. No asset preparation or network work runs under it.
    private static async Task<FileStream> LockAsync(string directory)
    {
        for (int attempt = 0; ; attempt++)
        {
            try
            {
                return new FileStream(Path.Combine(directory, ".settings.lock"), FileMode.OpenOrCreate,
                    FileAccess.ReadWrite, FileShare.None, 1, FileOptions.DeleteOnClose);
            }
            catch (IOException) when (attempt < 60) { await Task.Delay(25).ConfigureAwait(false); }
        }
    }

    internal static async Task CommitAsync(params Edit[] edits)
    {
        string directory = Path.GetDirectoryName(edits[0].Path)!;
        Directory.CreateDirectory(directory);
        int published = 0;
        try
        {
            foreach (var edit in edits)
            {
                await using var file = new FileStream(edit.Temporary, FileMode.CreateNew,
                    FileAccess.Write, FileShare.None, 4096, FileOptions.Asynchronous);
                await using var writer = new StreamWriter(file, edit.Encoding ?? Utf8);
                await writer.WriteAsync(edit.Updated).ConfigureAwait(false);
            }

            using var lease = await LockAsync(directory).ConfigureAwait(false);
            try
            {
                foreach (var edit in edits)
                {
                    if (await ReadAsync(edit.Path).ConfigureAwait(false) != edit.Original)
                        throw new SettingsChangedException(edit.Path);
                    if (edit.Original is null)
                        File.Move(edit.Temporary, edit.Path);
                    else
                        File.Replace(edit.Temporary, edit.Path, edits.Length > 1 ? edit.Backup : null);
                    published++;
                }
            }
            catch
            {
                while (published > 0)
                {
                    var edit = edits[--published];
                    if (await ReadAsync(edit.Path).ConfigureAwait(false) != edit.Updated)
                        throw new IOException($"配置在回滚前发生变化，请核对 {edit.Path} 和 {edit.Backup}。");
                    if (edit.Original is null) File.Delete(edit.Path);
                    else File.Replace(edit.Backup, edit.Path, null);
                }
                throw;
            }
            foreach (var edit in edits) DeleteIfPresent(edit.Backup);
        }
        finally
        {
            foreach (var edit in edits) DeleteIfPresent(edit.Temporary);
        }
    }

    private static void DeleteIfPresent(string path)
    {
        try { File.Delete(path); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            System.Diagnostics.Trace.TraceWarning("保存成功，未能清理临时文件 {0}。", path);
        }
    }
}
