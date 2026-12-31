using System.Runtime.InteropServices;
using Windows.System;

namespace BetterEndfieldNext.Core.Services;

public static class HotkeyService
{
    [DllImport("user32.dll")]
    private static extern short GetAsyncKeyState(int key);

    internal static bool IsModifier(VirtualKey key) => key is VirtualKey.Control or
        VirtualKey.Menu or VirtualKey.Shift or VirtualKey.LeftWindows or VirtualKey.RightWindows;

    internal static string Capture(VirtualKey key, bool extended)
    {
        var parts = new List<string>();
        if ((GetAsyncKeyState(0x11) & 0x8000) != 0) parts.Add("CTRL");
        if ((GetAsyncKeyState(0x12) & 0x8000) != 0) parts.Add("ALT");
        if ((GetAsyncKeyState(0x10) & 0x8000) != 0) parts.Add("SHIFT");
        if ((GetAsyncKeyState(0x5B) & 0x8000) != 0 || (GetAsyncKeyState(0x5C) & 0x8000) != 0) parts.Add("WIN");
        string name = GetKeyName((int)key, extended);
        if (name.Length == 0) return string.Empty;
        parts.Add(name);
        return string.Join('+', parts);
    }

    public static string GetKeyName(int code, bool extended) => code switch
        {
            >= 0x30 and <= 0x39 => ((char)code).ToString(),
            >= 0x41 and <= 0x5A => ((char)code).ToString(),
            >= 0x70 and <= 0x87 => "F" + (code - 0x70 + 1),
            >= 0x60 and <= 0x69 => "NUMPAD" + (code - 0x60),
            0x0D => extended ? "NUMPAD_ENTER" : "ENTER",
            0x20 => "SPACE", 0x09 => "TAB", 0x1B => "ESC",
            0x6B => "ADD", 0x6D => "SUBTRACT", 0x6A => "MULTIPLY", 0x6F => "DIVIDE", 0x6E => "DECIMAL",
            0xDC => "BACKSLASH",
            0xBB => "=", 0xBD => "-", 0x26 => "UP", 0x28 => "DOWN", 0x25 => "LEFT", 0x27 => "RIGHT",
            _ => string.Empty
        };

    public static bool TryNormalize(string? value, out string normalized)
    {
        normalized = (value ?? "").Trim().Replace(" ", string.Empty).ToUpperInvariant();
        if (normalized is "NONE" or "OFF" or "DISABLED") { normalized = "NONE"; return true; }
        if (normalized is "NUMPAD+" || normalized.EndsWith("+NUMPAD+", StringComparison.Ordinal))
            normalized = normalized[..^7] + "ADD";
        else if (normalized == "+") normalized = "PLUS";
        else if (normalized.EndsWith("++", StringComparison.Ordinal)) normalized = normalized[..^1] + "PLUS";
        string[] parts = normalized.Split('+');
        var modifiers = new HashSet<string>(StringComparer.Ordinal);
        foreach (string part in parts[..^1])
        {
            string modifier = part switch
            {
                "CTRL" or "CONTROL" => "CTRL", "ALT" or "MENU" => "ALT", "SHIFT" => "SHIFT",
                "WIN" or "WINDOWS" => "WIN", _ => ""
            };
            if (modifier.Length == 0) return false;
            modifiers.Add(modifier);
        }
        string key = parts[^1] switch
        {
            "\\" or "、" or "OEM_5" => "BACKSLASH",
            "MINUS" or "OEM_MINUS" => "-",
            "OEMPLUS" or "OEM_PLUS" or "=" => "PLUS",
            "NUMPAD_MINUS" or "NUMPADSUBTRACT" or "NUMPAD-" => "SUBTRACT",
            "NUMPAD_PLUS" or "NUMPADADD" => "ADD",
            "NUMPAD." => "DECIMAL", "NUMPAD*" => "MULTIPLY", "NUMPAD/" => "DIVIDE",
            "NUMPADENTER" or "NUMPAD_RETURN" => "NUMPAD_ENTER", "RETURN" => "ENTER", "ESCAPE" => "ESC",
            _ => parts[^1]
        };
        if (key.StartsWith('F') && key.Length > 1 && int.TryParse(key[1..], out int index) && index is >= 1 and <= 24)
            key = "F" + index;
        else if (!(key.Length == 1 && (char.IsAsciiLetterOrDigit(key[0]) || key == "-")) &&
            !(key.StartsWith("NUMPAD", StringComparison.Ordinal) && key.Length == 7 && key[^1] is >= '0' and <= '9') &&
            key is not ("ENTER" or "NUMPAD_ENTER" or "SPACE" or "TAB" or "ESC" or "BACKSLASH" or "PLUS" or
                "ADD" or "SUBTRACT" or "MULTIPLY" or "DIVIDE" or "DECIMAL" or "UP" or "DOWN" or "LEFT" or "RIGHT"))
            return false;
        string[] order = ["CTRL", "ALT", "SHIFT", "WIN"];
        normalized = string.Join('+', order.Where(modifiers.Contains).Append(key));
        return true;
    }
}
