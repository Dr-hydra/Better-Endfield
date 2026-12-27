namespace NativePreview;

internal sealed record AndroidTarget(string Adb, string Serial, string Package, bool Root);
