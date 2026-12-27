using System.Buffers.Binary;
using System.IO.Compression;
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
            var nodeSkins = new Dictionary<int, int>();

            var usedTextures = model.MeshData
                .SelectMany(mesh => mesh.Draws)
                .SelectMany(draw => draw.Textures)
                .Distinct().Order().ToArray();
            var gltfTextureByProto = new Dictionary<int, int>();
            foreach (var proto in usedTextures)
            {
                if (proto < 0 || proto >= model.TextureSources.Count) continue;
                var source = model.TextureSources[proto];
                var rgba = Decode(source);
                if (rgba is null) { warn?.Invoke("Unsupported local texture format: " + source.Name); continue; }
                var png = Png.Encode(source.Width, source.Height, rgba);
                var view = AddView(png, null);
                images.Add(new Dictionary<string, object?>
                {
                    ["name"] = source.Name,
                    ["bufferView"] = view,
                    ["mimeType"] = "image/png"
                });
                gltfTextureByProto[proto] = textures.Count;
                textures.Add(new Dictionary<string, object?> { ["source"] = images.Count - 1, ["sampler"] = 0 });
            }

            foreach (var mesh in model.MeshData)
            {
                var vertexCount = mesh.VertexCount;
                var positions = (float[])mesh.Positions.Clone();
                for (int i = 0; i < positions.Length; i += 3) positions[i] = -positions[i];
                var attributes = new Dictionary<string, object>
                {
                    ["POSITION"] = AddFloatAccessor(positions, "VEC3", vertexCount, 34962, true),
                    ["TEXCOORD_0"] = AddFloatAccessor(mesh.Uvs, "VEC2", vertexCount, 34962, false),
                    ["JOINTS_0"] = AddAccessor(MemoryMarshal.AsBytes(mesh.Joints.AsSpan()).ToArray(), 5123, "VEC4", vertexCount, false, 34962),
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
                var inverseBind = AddAccessor(MemoryMarshal.AsBytes(bindposes.AsSpan()).ToArray(), 5126, "MAT4", mesh.SkinBones.Length, false, null);
                skins.Add(new Dictionary<string, object?>
                {
                    ["joints"] = mesh.SkinBones,
                    ["inverseBindMatrices"] = inverseBind
                });
                var skinIndex = skins.Count - 1;
                nodeSkins[mesh.Index] = skinIndex;

                var primitives = new List<object>();
                foreach (var draw in mesh.Draws)
                {
                    var indices = new uint[draw.Count];
                    Array.Copy(mesh.Indices, draw.First, indices, 0, draw.Count);
                    var indexAccessor = AddAccessor(MemoryMarshal.AsBytes(indices.AsSpan()).ToArray(), 5125, "SCALAR", draw.Count, false, 34963);
                    var textureProto = draw.Textures.Count > 0 ? draw.Textures[0] : -1;
                    var material = Material(textureProto, gltfTextureByProto);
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
                nodes[nodeIndex]["skin"] = nodeSkins[list[0]];
                for (int extra = 1; extra < list.Count; extra++)
                {
                    var name = (string)((Dictionary<string, object?>)meshes[list[extra]])["name"]!;
                    var childIndex = nodes.Count;
                    nodes.Add(new Dictionary<string, object?>
                    {
                        ["name"] = "mesh:" + name,
                        ["mesh"] = list[extra],
                        ["skin"] = nodeSkins[list[extra]]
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
                    if (bytes.Length != decoded.frames * boneCount * 10 * sizeof(float)) throw new InvalidDataException("Truncated decoded motion.");
                    var frames = MemoryMarshal.Cast<byte, float>(bytes);
                    var times = new float[decoded.frames];
                    for (int f = 0; f < times.Length; f++) times[f] = f / decoded.rate;
                    var timeAccessor = AddFloatAccessor(times, "SCALAR", times.Length, null, false);
                    var samplers = new List<object>();
                    var channels = new List<object>();
                    for (int track = 0; track < clip.Tracks.Length; track++)
                    {
                        var bone = clip.Tracks[track];
                        if (bone < 0 || bone >= boneCount) continue;
                        var flags = clip.Channels[track];
                        if ((flags & 2) != 0) AddChannel(samplers, channels, "rotation", bone, clip, frames, decoded, boneCount, 0, 4, new[] { 1f, -1f, -1f, 1f }, timeAccessor);
                        if ((flags & 1) != 0) AddChannel(samplers, channels, "translation", bone, clip, frames, decoded, boneCount, 4, 3, new[] { -1f, 1f, 1f }, timeAccessor);
                        if ((flags & 4) != 0) AddChannel(samplers, channels, "scale", bone, clip, frames, decoded, boneCount, 7, 3, new[] { 1f, 1f, 1f }, timeAccessor);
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

        private void AddChannel(List<object> samplers, List<object> channels, string path, int bone, Motion clip,
                                ReadOnlySpan<float> frames, Motion.Decoded decoded, int boneCount, int componentOffset,
                                int count, float[] signs, int timeAccessor)
        {
            var values = new float[decoded.frames * count];
            for (int frame = 0; frame < decoded.frames; frame++)
            {
                var source = (frame * boneCount + bone) * 10 + componentOffset;
                for (int c = 0; c < count; c++) values[frame * count + c] = frames[source + c] * signs[c];
            }
            var output = AddFloatAccessor(values, "VEC" + count, decoded.frames, null, false);
            samplers.Add(new Dictionary<string, object?>
            {
                ["input"] = timeAccessor,
                ["output"] = output,
                ["interpolation"] = "LINEAR"
            });
            channels.Add(new Dictionary<string, object?>
            {
                ["sampler"] = samplers.Count - 1,
                ["target"] = new Dictionary<string, object?> { ["node"] = bone, ["path"] = path }
            });
        }

        private int AddFloatAccessor(float[] values, string type, int count, int? target, bool withBounds)
        {
            var bytes = MemoryMarshal.AsBytes(values.AsSpan(0, count * ComponentCount(type))).ToArray();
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

        private int AddAccessor(byte[] bytes, int componentType, string type, int count, bool normalized, int? target)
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

        private int AddView(byte[] bytes, int? target)
        {
            while (binary.Position % 4 != 0) binary.WriteByte(0);
            var offset = (int)binary.Position;
            binary.Write(bytes, 0, bytes.Length);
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
            var bin = binary.ToArray();
            var binLength = (bin.Length + 3) & ~3;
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
            writer.Write(bin);
            for (int i = bin.Length; i < binLength; i++) writer.Write((byte)0);
        }
    }

    private static byte[]? Decode(NativeTextureSource source)
    {
        var width = source.Width;
        var height = source.Height;
        if (width <= 0 || height <= 0 || width > 8192 || height > 8192) return null;
        switch (source.Format)
        {
            case TextureFormat.RGBA32:
            {
                var expected = checked(width * height * 4);
                if (source.Raw.Length < expected) return null;
                return source.Raw.AsSpan(0, expected).ToArray();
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
                int w = width, h = height;
                try
                {
                    return AstcTexture.ToRgba32(source.Raw, block, ref w, ref h);
                }
                catch (InvalidDataException) { return null; }
            }
        }
    }

    private static class Png
    {
        private static readonly uint[] Table = BuildTable();

        private static uint[] BuildTable()
        {
            var table = new uint[256];
            for (uint i = 0; i < 256; i++)
            {
                uint value = i;
                for (int bit = 0; bit < 8; bit++) value = (value & 1) != 0 ? 0xEDB88320u ^ (value >> 1) : value >> 1;
                table[i] = value;
            }
            return table;
        }

        private static uint Crc(ReadOnlySpan<byte> data)
        {
            uint crc = 0xFFFFFFFFu;
            foreach (var b in data) crc = Table[(crc ^ b) & 0xFF] ^ (crc >> 8);
            return crc ^ 0xFFFFFFFFu;
        }

        private static void Chunk(Stream stream, string type, ReadOnlySpan<byte> data)
        {
            Span<byte> length = stackalloc byte[4];
            BinaryPrimitives.WriteUInt32BigEndian(length, (uint)data.Length);
            stream.Write(length);
            var name = System.Text.Encoding.ASCII.GetBytes(type);
            stream.Write(name);
            stream.Write(data);
            Span<byte> number = stackalloc byte[4];
            var crcInput = new byte[4 + data.Length];
            name.CopyTo(crcInput, 0);
            data.CopyTo(crcInput.AsSpan(4));
            BinaryPrimitives.WriteUInt32BigEndian(number, Crc(crcInput));
            stream.Write(number);
        }

        public static byte[] Encode(int width, int height, byte[] rgba)
        {
            using var stream = new MemoryStream();
            stream.Write(new byte[] { 0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A });
            Span<byte> header = stackalloc byte[13];
            BinaryPrimitives.WriteInt32BigEndian(header[..4], width);
            BinaryPrimitives.WriteInt32BigEndian(header.Slice(4, 4), height);
            header[8] = 8; // bit depth
            header[9] = 6; // RGBA
            Chunk(stream, "IHDR", header);
            var raw = new byte[checked(height * (1 + width * 4))];
            for (int y = 0; y < height; y++)
            {
                raw[y * (1 + width * 4)] = 0;
                Buffer.BlockCopy(rgba, y * width * 4, raw, y * (1 + width * 4) + 1, width * 4);
            }
            using var compressed = new MemoryStream();
            using (var zlib = new ZLibStream(compressed, CompressionLevel.Optimal, leaveOpen: true))
                zlib.Write(raw, 0, raw.Length);
            Chunk(stream, "IDAT", compressed.ToArray());
            Chunk(stream, "IEND", ReadOnlySpan<byte>.Empty);
            return stream.ToArray();
        }
    }
}
