using System.Buffers.Binary;
using System.IO.Compression;
using System.IO.Hashing;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Text.Json.Serialization;
using AnimeStudio;
using Texture2DDecoder;

namespace NativePreview;

/// <summary>
/// Converts the extracted character UI model into a standard glTF 2.0 binary.
/// The existing BEM preview page already resolves glTF through the host's
/// opaque local-session files, so this unlocks skeleton, clips and native
/// parts without a separately downloaded preview pack.
/// </summary>
internal static class GlbExporter
{
    private static readonly int[] BindFlip = { 1, 2, 3, 4, 8, 12 };

    public static void Export(Model model, string output, string scratch, Action<string>? warn = null)
    {
        var builder = new Builder();
        var doc = builder.Build(model, scratch, warn);
        builder.Write(output, doc);
    }

    private sealed class Builder
    {
        private readonly MemoryStream binary = new();
        private readonly List<object> accessors = new();
        private readonly List<object> bufferViews = new();
        private readonly List<object> images = new();
        private readonly List<object> textures = new();
        private readonly List<object> materials = new();
        private readonly List<object> meshes = new();
        private readonly List<object> skins = new();
        private readonly List<object> animations = new();
        private readonly Dictionary<int, int> materialByTexture = new();
        private int materialWithoutTexture = -1;

        public Dictionary<string, object?> Build(Model model, string scratch, Action<string>? warn)
        {
            var bones = model.Bones;
            var nodeChildren = Enumerable.Range(0, bones.Count).Select(_ => new List<int>()).ToList();
            var roots = new List<int>();
            var nodes = new List<Dictionary<string, object?>>(bones.Count);
            for (int i = 0; i < bones.Count; i++)
            {
                var bone = bones[i];
                if (bone.parent < 0) roots.Add(i); else nodeChildren[bone.parent].Add(i);
                var r = bone.rest;
                var leaf = bone.name.Length == 0 ? model.Character + "_uimodel" : bone.name[(bone.name.LastIndexOf('/') + 1)..];
                nodes.Add(new Dictionary<string, object?>
                {
                    ["name"] = leaf,
                    ["rotation"] = new[] { r[0], -r[1], -r[2], r[3] },
                    ["translation"] = new[] { -r[4], r[5], r[6] },
                    ["scale"] = new[] { r[7], r[8], r[9] }
                });
            }
            var nodeMeshes = new Dictionary<int, List<int>>();

            var gltfTextureByProto = new Dictionary<int, int>();
            for (int proto = 0; proto < model.TextureSources.Count; proto++)
            {
                var source = model.TextureSources[proto];
                byte[]? rgba;
                int width = source.Width, height = source.Height;
                try { rgba = Decode(source, ref width, ref height); }
                catch (Exception error) when (error is IOException or InvalidDataException or OverflowException
                    or DllNotFoundException or EntryPointNotFoundException or BadImageFormatException or TypeInitializationException)
                {
                    warn?.Invoke($"Cannot preview albedo {source.Name}: {error.Message}");
                    continue;
                }
                if (rgba is null) { warn?.Invoke("Unsupported local texture format: " + source.Name); continue; }
                var png = Png.Encode(width, height, rgba);
                var view = AddView(png.Span, null);
                images.Add(new Dictionary<string, object?>
                {
                    ["name"] = source.Name,
                    ["bufferView"] = view,
                    ["mimeType"] = "image/png"
                });
                gltfTextureByProto[proto] = textures.Count;
                textures.Add(new Dictionary<string, object?> { ["source"] = images.Count - 1, ["sampler"] = 0 });
            }

            // Each mesh and its skin are appended together and share an index.
            foreach (var mesh in model.MeshData)
            {
                var vertexCount = mesh.VertexCount;
                var positions = (float[])mesh.Positions.Clone();
                for (int i = 0; i < positions.Length; i += 3) positions[i] = -positions[i];
                var attributes = new Dictionary<string, object>
                {
                    ["POSITION"] = AddFloatAccessor(positions, "VEC3", vertexCount, 34962, true),
                    ["TEXCOORD_0"] = AddFloatAccessor(mesh.Uvs, "VEC2", vertexCount, 34962, false),
                    ["JOINTS_0"] = AddAccessor(MemoryMarshal.AsBytes(mesh.Joints.AsSpan()), 5123, "VEC4", vertexCount, false, 34962),
                    ["WEIGHTS_0"] = AddFloatAccessor(mesh.Weights, "VEC4", vertexCount, 34962, false)
                };
                if (mesh.Normals is { Length: > 0 } rawNormals && rawNormals.Length == vertexCount * 3)
                {
                    var normals = (float[])rawNormals.Clone();
                    for (int i = 0; i < normals.Length; i += 3) normals[i] = -normals[i];
                    attributes["NORMAL"] = AddFloatAccessor(normals, "VEC3", vertexCount, 34962, false);
                }
                var bindposes = new float[mesh.SkinBones.Length * 16];
                for (int j = 0; j < mesh.SkinBones.Length; j++)
                {
                    var matrix = mesh.Bindposes[j];
                    for (int k = 0; k < 16; k++) bindposes[j * 16 + k] = matrix[k];
                    foreach (var index in BindFlip) bindposes[j * 16 + index] = -bindposes[j * 16 + index];
                }
                var inverseBind = AddAccessor(MemoryMarshal.AsBytes(bindposes.AsSpan()), 5126, "MAT4", mesh.SkinBones.Length, false, null);
                skins.Add(new Dictionary<string, object?>
                {
                    ["joints"] = mesh.SkinBones,
                    ["inverseBindMatrices"] = inverseBind
                });

                var primitives = new List<object>();
                foreach (var draw in mesh.Draws)
                {
                    var indices = mesh.Indices.AsSpan(draw.First, draw.Count);
                    var indexAccessor = AddAccessor(MemoryMarshal.AsBytes(indices), 5125, "SCALAR", draw.Count, false, 34963);
                    var material = Material(draw.Texture, gltfTextureByProto);
                    primitives.Add(new Dictionary<string, object?>
                    {
                        ["attributes"] = attributes,
                        ["indices"] = indexAccessor,
                        ["material"] = material,
                        ["mode"] = 4
                    });
                }
                meshes.Add(new Dictionary<string, object?> { ["name"] = mesh.Name, ["primitives"] = primitives });
                var meshIndex = meshes.Count - 1;
                if (!nodeMeshes.TryGetValue(mesh.NodeIndex, out var list)) nodeMeshes[mesh.NodeIndex] = list = new List<int>();
                list.Add(meshIndex);
            }

            // One renderer per transform is typical; keep additional renderers as
            // child nodes so skins can still address the prototype bone indices.
            foreach (var (nodeIndex, list) in nodeMeshes)
            {
                if (nodeIndex < 0 || nodeIndex >= nodes.Count) continue;
                nodes[nodeIndex]["mesh"] = list[0];
                nodes[nodeIndex]["skin"] = list[0];
                for (int extra = 1; extra < list.Count; extra++)
                {
                    var name = (string)((Dictionary<string, object?>)meshes[list[extra]])["name"]!;
                    var childIndex = nodes.Count;
                    nodes.Add(new Dictionary<string, object?>
                    {
                        ["name"] = "mesh:" + name,
                        ["mesh"] = list[extra],
                        ["skin"] = list[extra]
                    });
                    nodeChildren[nodeIndex].Add(childIndex);
                    nodeChildren.Add(new List<int>());
                }
            }
            for (int i = 0; i < nodes.Count; i++)
            {
                if (nodeChildren[i].Count == 0) continue;
                nodes[i]["children"] = nodeChildren[i];
            }

            BuildAnimations(model, scratch, warn);

            return new Dictionary<string, object?>
            {
                ["asset"] = new Dictionary<string, object?> { ["version"] = "2.0", ["generator"] = "BetterEndfield NativePreview" },
                ["scene"] = 0,
                ["scenes"] = new object[] { new Dictionary<string, object?> { ["nodes"] = roots } },
                ["nodes"] = nodes,
                ["meshes"] = meshes,
                ["materials"] = materials,
                ["textures"] = textures,
                ["images"] = images,
                ["samplers"] = new object[] { new Dictionary<string, object?> { ["magFilter"] = 9729, ["minFilter"] = 9987, ["wrapS"] = 10497, ["wrapT"] = 10497 } },
                ["skins"] = skins,
                ["animations"] = animations,
                ["accessors"] = accessors,
                ["bufferViews"] = bufferViews,
                ["buffers"] = new object[] { new Dictionary<string, object?> { ["byteLength"] = (int)binary.Length } }
            };
        }

        private int Material(int protoTexture, Dictionary<int, int> textureMap)
        {
            if (!textureMap.TryGetValue(protoTexture, out var texture))
            {
                if (materialWithoutTexture >= 0) return materialWithoutTexture;
                materials.Add(new Dictionary<string, object?>
                {
                    ["name"] = "untinted",
                    ["doubleSided"] = true,
                    ["pbrMetallicRoughness"] = new Dictionary<string, object?> { ["baseColorFactor"] = new[] { 1f, 1f, 1f, 1f } }
                });
                return materialWithoutTexture = materials.Count - 1;
            }
            if (materialByTexture.TryGetValue(texture, out var cached)) return cached;
            materials.Add(new Dictionary<string, object?>
            {
                ["name"] = "texture-" + texture,
                ["doubleSided"] = true,
                ["pbrMetallicRoughness"] = new Dictionary<string, object?>
                {
                    ["baseColorFactor"] = new[] { 1f, 1f, 1f, 1f },
                    ["baseColorTexture"] = new Dictionary<string, object?> { ["index"] = texture }
                }
            });
            return materialByTexture[texture] = materials.Count - 1;
        }

        private void BuildAnimations(Model model, string scratch, Action<string>? warn)
        {
            var boneCount = model.Bones.Count;
            foreach (var clip in model.Clips)
            {
                var output = Path.Combine(scratch, "motion-" + Guid.NewGuid().ToString("N") + ".bin");
                try
                {
                    var decoded = clip.Decode(scratch, output, model.Bones);
                    if (decoded.frames <= 0 || decoded.rate <= 0 || decoded.width != 10) throw new InvalidDataException("Invalid decoded motion dimensions.");
                    var bytes = File.ReadAllBytes(output);
                    if (bytes.Length != (long)decoded.frames * boneCount * 10 * sizeof(float)) throw new InvalidDataException("Truncated decoded motion.");
                    var times = new float[decoded.frames];
                    for (int f = 0; f < times.Length; f++) times[f] = f / decoded.rate;
                    int? fullTime = null, endpointTime = null;
                    var values = new float[decoded.frames * 4]; // Reuse one channel buffer for the whole clip.
                    var samplers = new List<object>();
                    var channels = new List<object>();

                    void AddChannel(string path, int bone, int offset, ReadOnlySpan<float> signs)
                    {
                        var frames = MemoryMarshal.Cast<byte, float>(bytes);
                        int width = signs.Length;
                        for (int frame = 0; frame < times.Length; frame++)
                        {
                            int source = (frame * boneCount + bone) * 10 + offset;
                            for (int c = 0; c < width; c++)
                                values[frame * width + c] = frames[source + c] * signs[c];
                        }

                        // Compare exact bits, including signed zero. Both endpoints keep the
                        // duration even if every channel in the clip is constant.
                        var bits = MemoryMarshal.Cast<float, int>(values.AsSpan(0, times.Length * width));
                        bool constant = times.Length > 2 && bits[width..].SequenceEqual(bits[..^width]);
                        int input = constant
                            ? endpointTime ??= AddTimeAccessor([times[0], times[^1]])
                            : fullTime ??= AddTimeAccessor(times);
                        int outputAccessor = AddFloatAccessor(values, width == 4 ? "VEC4" : "VEC3",
                            constant ? 2 : times.Length, null, false);
                        samplers.Add(new { input, output = outputAccessor, interpolation = "LINEAR" });
                        channels.Add(new { sampler = samplers.Count - 1, target = new { node = bone, path } });
                    }

                    for (int track = 0; track < clip.Tracks.Length; track++)
                    {
                        var bone = clip.Tracks[track];
                        if (bone < 0 || bone >= boneCount) continue;
                        var flags = clip.Channels[track];
                        if ((flags & 2) != 0) AddChannel("rotation", bone, 0, [1f, -1f, -1f, 1f]);
                        if ((flags & 1) != 0) AddChannel("translation", bone, 4, [-1f, 1f, 1f]);
                        if ((flags & 4) != 0) AddChannel("scale", bone, 7, [1f, 1f, 1f]);
                    }
                    if (channels.Count == 0) continue;
                    animations.Add(new Dictionary<string, object?>
                    {
                        ["name"] = clip.Name,
                        ["samplers"] = samplers,
                        ["channels"] = channels
                    });
                }
                catch (Exception error) when (error is IOException or InvalidDataException or TimeoutException)
                {
                    warn?.Invoke(clip.Name + ": " + error.Message);
                }
                finally { try { File.Delete(output); } catch (IOException) { } }
            }
        }

        private int AddTimeAccessor(float[] times)
        {
            accessors.Add(new
            {
                bufferView = AddView(MemoryMarshal.AsBytes(times.AsSpan()), null),
                componentType = 5126, count = times.Length, type = "SCALAR",
                min = new[] { times[0] }, max = new[] { times[^1] }
            });
            return accessors.Count - 1;
        }

        private int AddFloatAccessor(float[] values, string type, int count, int? target, bool withBounds)
        {
            var bytes = MemoryMarshal.AsBytes(values.AsSpan(0, count * ComponentCount(type)));
            var accessor = new Dictionary<string, object?>
            {
                ["bufferView"] = AddView(bytes, target),
                ["componentType"] = 5126,
                ["count"] = count,
                ["type"] = type
            };
            if (withBounds)
            {
                var min = new float[3] { float.PositiveInfinity, float.PositiveInfinity, float.PositiveInfinity };
                var max = new float[3] { float.NegativeInfinity, float.NegativeInfinity, float.NegativeInfinity };
                for (int i = 0; i < count * 3; i += 3)
                    for (int k = 0; k < 3; k++)
                    {
                        min[k] = Math.Min(min[k], values[i + k]);
                        max[k] = Math.Max(max[k], values[i + k]);
                    }
                accessor["min"] = min; accessor["max"] = max;
            }
            accessors.Add(accessor);
            return accessors.Count - 1;
        }

        private static int ComponentCount(string type) => type switch
        {
            "SCALAR" => 1, "VEC2" => 2, "VEC3" => 3, "VEC4" => 4, "MAT4" => 16,
            _ => throw new ArgumentException("Unsupported accessor type " + type)
        };

        private int AddAccessor(ReadOnlySpan<byte> bytes, int componentType, string type, int count, bool normalized, int? target)
        {
            accessors.Add(new Dictionary<string, object?>
            {
                ["bufferView"] = AddView(bytes, target),
                ["componentType"] = componentType,
                ["count"] = count,
                ["type"] = type
            });
            return accessors.Count - 1;
        }

        private int AddView(ReadOnlySpan<byte> bytes, int? target)
        {
            while (binary.Position % 4 != 0) binary.WriteByte(0);
            var offset = (int)binary.Position;
            binary.Write(bytes);
            var view = new Dictionary<string, object?>
            {
                ["buffer"] = 0,
                ["byteOffset"] = offset,
                ["byteLength"] = bytes.Length
            };
            if (target is int value) view["target"] = value;
            bufferViews.Add(view);
            return bufferViews.Count - 1;
        }

        public void Write(string output, Dictionary<string, object?> doc)
        {
            while (binary.Position % 4 != 0) binary.WriteByte(0);
            var json = JsonSerializer.SerializeToUtf8Bytes(doc, new JsonSerializerOptions
            {
                DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull
            });
            var jsonLength = (json.Length + 3) & ~3;
            int binLength = checked((int)binary.Length);
            var directory = Path.GetDirectoryName(Path.GetFullPath(output));
            if (!string.IsNullOrEmpty(directory)) Directory.CreateDirectory(directory);
            using var stream = new FileStream(output, FileMode.Create, FileAccess.Write, FileShare.None);
            using var writer = new BinaryWriter(stream);
            writer.Write(0x46546C67u);
            writer.Write(2u);
            writer.Write(checked((uint)(12 + 8 + jsonLength + 8 + binLength)));
            writer.Write(checked((uint)jsonLength));
            writer.Write(0x4E4F534Au);
            writer.Write(json);
            for (int i = json.Length; i < jsonLength; i++) writer.Write((byte)0x20);
            writer.Write(checked((uint)binLength));
            writer.Write(0x004E4942u);
            binary.WriteTo(stream);
        }
    }

    private static byte[]? Decode(NativeTextureSource source, ref int width, ref int height)
    {
        if (width <= 0 || height <= 0 || width > 8192 || height > 8192) return null;
        switch (source.Format)
        {
            case TextureFormat.RGBA32:
            {
                var expected = checked(width * height * 4);
                if (source.Raw.Length < expected) return null;
                return source.Raw;
            }
            case TextureFormat.BC7:
            {
                var result = new byte[checked(width * height * 4)];
                if (!TextureDecoder.DecodeBC7(source.Raw, width, height, result)) return null;
                for (int i = 0; i < result.Length; i += 4) (result[i], result[i + 2]) = (result[i + 2], result[i]);
                return result;
            }
            default:
            {
                var block = AstcTexture.BlockSize(source.Format);
                if (block == 0) return null;
                return AstcTexture.ToRgba32(source.Raw, block, ref width, ref height);
            }
        }
    }

    private static class Png
    {
        private static void Chunk(Stream stream, string type, ReadOnlySpan<byte> data)
        {
            Span<byte> length = stackalloc byte[4];
            BinaryPrimitives.WriteUInt32BigEndian(length, (uint)data.Length);
            stream.Write(length);
            var name = System.Text.Encoding.ASCII.GetBytes(type);
            stream.Write(name);
            stream.Write(data);
            Span<byte> number = stackalloc byte[4];
            var crc = new Crc32();
            crc.Append(name);
            crc.Append(data);
            BinaryPrimitives.WriteUInt32BigEndian(number, crc.GetCurrentHashAsUInt32());
            stream.Write(number);
        }

        public static ReadOnlyMemory<byte> Encode(int width, int height, byte[] rgba)
        {
            using var stream = new MemoryStream();
            stream.Write(new byte[] { 0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A });
            Span<byte> header = stackalloc byte[13];
            header.Clear();
            BinaryPrimitives.WriteInt32BigEndian(header[..4], width);
            BinaryPrimitives.WriteInt32BigEndian(header.Slice(4, 4), height);
            header[8] = 8; // bit depth
            header[9] = 6; // RGBA
            Chunk(stream, "IHDR", header);
            using var compressed = new MemoryStream();
            using (var zlib = new ZLibStream(compressed, CompressionLevel.Optimal, leaveOpen: true))
            {
                int stride = checked(width * 4);
                for (int y = 0; y < height; y++)
                {
                    zlib.WriteByte(0); // PNG filter: None
                    zlib.Write(rgba, y * stride, stride);
                }
            }
            Chunk(stream, "IDAT", compressed.GetBuffer().AsSpan(0, (int)compressed.Length));
            Chunk(stream, "IEND", ReadOnlySpan<byte>.Empty);
            return stream.GetBuffer().AsMemory(0, (int)stream.Length);
        }
    }
}
