namespace BetterEndfieldNext.Core.Services;

internal static class BemText
{
    internal static string Get(string value) => value;
    internal static string Format(string value, params object[] args) => string.Format(System.Globalization.CultureInfo.InvariantCulture, value, args);
    internal static string Colon => ": ";
}
