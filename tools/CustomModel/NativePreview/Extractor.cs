namespace NativePreview;

/// <summary>Shared extraction pipeline used by the desktop CLI and the Android helper.</summary>
internal static class Extractor
{
    internal sealed record Outcome(long Bytes, int Nodes, int Meshes, int Textures, int Clips, IReadOnlyList<string> Warnings);

    public static Outcome Export(GameFiles source, string character, string output, string work, Action<string> log)
    {
        var model = source.Load(character);
        GlbExporter.Export(model, output, work, message =>
        {
            model.Warnings.Add(message);
            log(message);
        });
        var info = new FileInfo(output);
        return new Outcome(info.Length, model.Bones.Count, model.MeshData.Count,
            model.TextureSources.Count, model.Clips.Count, model.Warnings.ToArray());
    }
}
