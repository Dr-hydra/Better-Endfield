using System.Text;
using System.Text.RegularExpressions;

namespace BetterEndfieldNext.Core.Services;

// Preserve the installed version's template, including comments and keys we do not manage.
internal sealed class DisplayIni
{
    private readonly string _path;
    private readonly byte[] _original;
    private readonly bool _existed;
    private readonly Encoding _encoding;
    private readonly string _newline;
    private string _text;

    private static readonly Regex Lines = new(@"^[^\r\n]*(?:\r\n|\n|$)", RegexOptions.Multiline);
    private static readonly Regex Entry = new(@"^\s*(?<key>[^;#=\s][^=]*?)\s*=[ \t]*(?<value>.*?)(?:[ \t]+[;#].*)?[ \t]*$");

    public DisplayIni(string path, string? template = null)
    {
        _path = path;
        if (new FileInfo(path).LinkTarget != null) throw new IOException("不支持编辑链接文件。");
        _existed = File.Exists(path);
        _original = _existed ? File.ReadAllBytes(path) : [];
        var source = !_existed && template is not null ? File.ReadAllBytes(template) : _original;
        using var reader = new StreamReader(new MemoryStream(source), new UTF8Encoding(false, true), true);
        _text = reader.ReadToEnd();
        _encoding = reader.CurrentEncoding;
        _newline = _text.Contains('\n') && !_text.Contains("\r\n") ? "\n" : "\r\n";
    }

    public bool UsesFfx => _text.Contains("ffx_12", StringComparison.OrdinalIgnoreCase);

    public Dictionary<string, string> Read(IEnumerable<string> keys)
    {
        var result = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        Visit((key, _, _, value) => result[key] = value);
        return keys.Where(result.ContainsKey).ToDictionary(key => key, key => result[key]);
    }

    private int Visit(Action<string, int, int, string> onEntry, string? target = null)
    {
        string section = "";
        int end = -1;
        foreach (Match line in Lines.Matches(_text))
        {
            string raw = line.Value.TrimEnd('\r', '\n');
            string trimmed = raw.TrimStart();
            int i = trimmed.IndexOf(']');
            if (trimmed.StartsWith('[') && i > 0)
                section = trimmed[1..i].Trim();
            else if (Entry.Match(raw) is { Success: true } entry)
            {
                Group value = entry.Groups["value"];
                onEntry(section + "." + entry.Groups["key"].Value.Trim(), line.Index + value.Index, value.Length, value.Value);
            }
            if (string.Equals(section, target, StringComparison.OrdinalIgnoreCase)) end = line.Index + line.Length;
        }
        return end;
    }

    public void Set(string key, string value)
    {
        if (value.IndexOfAny(['\r', '\n', '\0']) >= 0) throw new ArgumentException("配置值不能包含换行。");
        string[] parts = key.Split('.', 2);
        var matches = new List<(int Start, int Length)>();
        int end = Visit((name, start, length, _) =>
        {
            if (name.Equals(key, StringComparison.OrdinalIgnoreCase)) matches.Add((start, length));
        }, parts[0]);
        if (matches.Count > 0)
        {
            foreach (var match in matches.AsEnumerable().Reverse())
                _text = _text.Remove(match.Start, match.Length).Insert(match.Start, value);
            return;
        }
        string extra = $"{parts[1]}={value}{_newline}";
        if (end < 0)
        {
            end = _text.Length;
            extra = $"[{parts[0]}]{_newline}" + extra;
        }
        if (end > 0 && _text[end - 1] != '\n') extra = _newline + extra;
        _text = _text.Insert(end, extra);
    }

    public byte[] Save(string? backup = null)
    {
        string temp = _path + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            byte[] written = [.. _encoding.GetPreamble(), .. _encoding.GetBytes(_text)];
            File.WriteAllBytes(temp, written);
            if (File.Exists(_path))
            {
                if (!_existed || !File.ReadAllBytes(_path).AsSpan().SequenceEqual(_original))
                    throw new IOException("配置文件已更改，请刷新后重试。");
                File.Replace(temp, _path, backup);
            }
            else if (!_existed) File.Move(temp, _path);
            else throw new IOException("配置文件已更改，请刷新后重试。");
            return written;
        }
        finally { File.Delete(temp); }
    }
}
