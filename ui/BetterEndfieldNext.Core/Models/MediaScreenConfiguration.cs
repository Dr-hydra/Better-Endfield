using System.Globalization;
using System.Text;
namespace BetterEndfieldNext.Core.Models;
internal sealed class MediaScreenConfiguration
{
    public const int MinDimension = 64, MaxDimension = 3840, MaxPixels = 3840 * 2160, MaxFps = 120;
    public const double MaxInterval = 3600, MaxGain = 2;
    public bool Enabled { get; set; }
    public bool WallScreenEnabled { get; set; } = true;
    public bool DeskScreenEnabled { get; set; } = true;
    public string DeskFitMode { get; set; } = "fit";
    public string Source { get; set; } = "image";
    public string SourcePath { get; set; } = "";
    public string ImagePaths { get; set; } = "";
    public string TargetObject { get; set; } = "ReceptionRoomImagePoster";
    public bool AudioEnabled { get; set; } = true;
    public bool PauseWindowBgm { get; set; } = true;
    public bool Loop { get; set; } = true;
    public double Gain { get; set; } = 1;
    public double SlideInterval { get; set; } = 10;
    public int Width { get; set; } = 1920;
    public int Height { get; set; } = 1080;
    public int Fps { get; set; } = 60;
    public string Hotkey { get; set; } = "-";
    public string PauseHotkey { get; set; } = "CTRL+-";
    public string ControlHotkey { get; set; } = "ALT+-";
    public ulong WindowHandle { get; set; }
    public uint WindowPid { get; set; }
    public bool RequiresAudio => Enabled && (WallScreenEnabled || DeskScreenEnabled) && AudioEnabled && Source == "video";
    public bool RequiresMusicModule => RequiresAudio || Enabled && (WallScreenEnabled || DeskScreenEnabled) && Source == "window" && PauseWindowBgm;
    internal void SetResolution(int width, int height)
    {
        if (width is < MinDimension or > MaxDimension || height is < MinDimension or > MaxDimension || (long)width * height > MaxPixels)
            throw new ArgumentException("媒体屏单边须在 64–3840 之间，像素总数不能超过 3840 × 2160。");
        Width = width;
        Height = height;
    }

    internal void SetImages(string paths)
    {
        var items = paths.Split(['|', '\r', '\n'], StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
        if (items.Length > 256) throw new ArgumentException("单次轮播最多可用 256 张图片。");
        ImagePaths = string.Join('|', items);
    }

    internal void ValidateBindings()
    {
        if (!Enabled) return;
        string? secondary = Source switch { "video" => PauseHotkey, "window" => ControlHotkey, _ => null };
        if (Services.HotkeyService.TryNormalize(Hotkey, out var primary) && primary != "NONE" &&
            Services.HotkeyService.TryNormalize(secondary, out var other) && primary == other)
            throw new ArgumentException("媒体屏快捷键重复。");
    }

    private bool? inspectReceivers;
    internal void ValidateCapacity()
    {
        Render(out int sectionLength);
        if (sectionLength > 1024 * 1024)
            throw new ArgumentException("媒体屏配置超出原生配置段容量，请缩短路径或减少轮播图片。");
    }

    public string ToIni() => Render(out _);
    private string Render(out int length)
    {
        var text = new StringBuilder("[betterendfieldnext.media_screen]\n");
        int sectionLength = 0;
        void Add(string key, object value) {
            var rendered = value is bool flag ? flag ? "true" : "false" : Convert.ToString(value, CultureInfo.InvariantCulture) ?? "";
            if (rendered.IndexOfAny(['\r', '\n', '\0']) >= 0) throw new InvalidDataException("Media setting contains a line break.");
            sectionLength += key.Length + rendered.Length + 2;
            text.Append(key).Append('=').AppendLine(rendered);
        }
        Add("enabled", Enabled); Add("source", Source); Add("source_path", SourcePath); Add("image_paths", ImagePaths);
        Add("wall_screen_enabled", WallScreenEnabled); Add("desk_screen_enabled", DeskScreenEnabled); Add("desk_fit_mode", DeskFitMode);
        Add("target_object", TargetObject); Add("audio_enabled", AudioEnabled); Add("loop", Loop);
        Add("pause_window_bgm", PauseWindowBgm);
        Add("gain", Gain); Add("slide_interval", SlideInterval); Add("width", Width); Add("height", Height);
        Add("fps", Fps); Add("toggle_hotkey", Hotkey); Add("pause_hotkey", string.IsNullOrWhiteSpace(PauseHotkey) ? "NONE" : PauseHotkey);
        Add("control_hotkey", string.IsNullOrWhiteSpace(ControlHotkey) ? "NONE" : ControlHotkey);
        Add("window_handle", WindowHandle); Add("window_pid", WindowPid);
        if (inspectReceivers is bool inspect) Add("inspect_receivers", inspect);
        // Native profiles count one terminating NUL per UTF-16 key=value line.
        length = sectionLength;
        return text.ToString();
    }
    public static MediaScreenConfiguration FromValues(IReadOnlyDictionary<string, string> values)
    {
        string Text(string key, string fallback) => values.TryGetValue(key, out var v) ? v : fallback;
        bool Flag(string key, bool fallback) => values.TryGetValue(key, out var v) ? v.Trim().ToLowerInvariant() is "true" or "1" or "on" or "yes" : fallback;
        double Number(string key, double fallback) => double.TryParse(Text(key, ""), NumberStyles.Float,
            CultureInfo.InvariantCulture, out var n) && double.IsFinite(n) ? n : fallback;
        ulong.TryParse(Text("window_handle", ""), out var handle); uint.TryParse(Text("window_pid", ""), out var pid);
        string LegacyHotkey() {
            if (!int.TryParse(Text("hotkey_vk", ""), out int key) || key == 0x77) return "-";
            if (key is >= 0x70 and <= 0x87) return "F" + (key - 0x70 + 1);
            return key == 0 ? "NONE" : "-";
        }
        return new() {
            inspectReceivers = values.ContainsKey("inspect_receivers") ? Flag("inspect_receivers", false) : null,
            Enabled = Flag("enabled", false), Source = Text("source", "image"), SourcePath = Text("source_path", ""),
            WallScreenEnabled = Flag("wall_screen_enabled", true), DeskScreenEnabled = Flag("desk_screen_enabled", true),
            DeskFitMode = Text("desk_fit_mode", "fit") is "crop" ? "crop" : Text("desk_fit_mode", "fit") is "stretch" ? "stretch" : "fit",
            ImagePaths = Text("image_paths", ""), TargetObject = Text("target_object", "ReceptionRoomImagePoster"),
            AudioEnabled = Flag("audio_enabled", true), PauseWindowBgm = Flag("pause_window_bgm", true), Loop = Flag("loop", true), Gain = Math.Clamp(Number("gain", 1), 0, MaxGain),
            SlideInterval = Math.Clamp(Number("slide_interval", 10), 1, MaxInterval), Width = (int)Math.Clamp(Number("width", 1920), MinDimension, MaxDimension),
            Height = (int)Math.Clamp(Number("height", 1080), MinDimension, MaxDimension), Fps = (int)Math.Clamp(Number("fps", 60), 1, MaxFps),
            Hotkey = Text("toggle_hotkey", LegacyHotkey()), PauseHotkey = Text("pause_hotkey", "CTRL+-"), ControlHotkey = Text("control_hotkey", "ALT+-"),
            WindowHandle = handle, WindowPid = pid
        };
    }
}
