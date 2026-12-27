using AnimeStudio;

namespace NativePreview;

/// <summary>Decoded-source description retained for the engine-neutral GLB exporter.</summary>
internal sealed record NativeTextureSource(string Name, TextureFormat Format, int Width, int Height, byte[] Raw);

internal sealed record NativeDrawData(int First, int Count, List<int> Textures, float[] UvTransform);

internal sealed class NativeMeshData
{
    public int Index { get; init; }
    public int NodeIndex { get; init; }
    public required string Name { get; init; }
    public bool Visible { get; init; }
    public int VertexCount { get; init; }
    public required float[] Positions { get; init; }
    public required float[] Uvs { get; init; }
    public float[]? Normals { get; init; }
    public required uint[] Indices { get; init; }
    public required int[] SkinBones { get; init; }
    public required float[][] Bindposes { get; init; }
    public required ushort[] Joints { get; init; }
    public required float[] Weights { get; init; }
    public required List<NativeDrawData> Draws { get; init; }
}
