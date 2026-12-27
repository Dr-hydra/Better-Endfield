using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Hashing;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using AnimeStudio;

namespace NativePreview;

internal sealed class Model
{
	public readonly string Character;

	public readonly List<Bone> Bones = new List<Bone>();

	public readonly List<Motion> Clips = new List<Motion>();

	public readonly List<string> Warnings = new List<string>();

	private readonly Dictionary<Transform, int> nodes = new Dictionary<Transform, int>();

	private readonly Dictionary<string, int> paths = new Dictionary<string, int>(StringComparer.Ordinal);

	private readonly Dictionary<Texture2D, int> textureIds = new Dictionary<Texture2D, int>();

	private readonly HashSet<Texture2D> astcSources = new HashSet<Texture2D>();

	private readonly List<object> meshes = new List<object>();

	private readonly List<object> textures = new List<object>();

	internal readonly List<NativeMeshData> MeshData = new List<NativeMeshData>();

	internal readonly List<NativeTextureSource> TextureSources = new List<NativeTextureSource>();

	private readonly Dictionary<string, byte[]> blobs = new Dictionary<string, byte[]>();

	private readonly bool preferAstc;

	private int vertices;

	private int triangles;

	private static T Require<T>(PPtr<T> pointer) where T : AnimeStudio.Object
	{
		if (!pointer.TryGet(out T result))
		{
			throw new InvalidDataException($"Unresolved {typeof(T).Name} {pointer.m_PathID}");
		}
		return result;
	}

	private void Visit(Transform node, int parent, string path)
	{
		if (!nodes.TryAdd(node, Bones.Count))
		{
			throw new InvalidDataException("Invalid transform tree.");
		}
		int count = Bones.Count;
		if (!paths.TryAdd(path, count))
		{
			paths[path] = -1;
		}
		Vector3 localPosition = node.m_LocalPosition;
		Quaternion localRotation = node.m_LocalRotation;
		Vector3 localScale = node.m_LocalScale;
		Bones.Add(new Bone(path, parent, new float[10] { localRotation.X, localRotation.Y, localRotation.Z, localRotation.W, localPosition.X, localPosition.Y, localPosition.Z, localScale.X, localScale.Y, localScale.Z }));
		foreach (PPtr<Transform> child in node.m_Children)
		{
			Transform transform = Require(child);
			string name = Require(transform.m_GameObject).m_Name;
			Visit(transform, count, (parent < 0) ? name : (path + "/" + name));
		}
	}

	private static float[] Matrix(Matrix4x4 m)
	{
		if (Math.Abs(m.M03) + Math.Abs(m.M13) + Math.Abs(m.M23) > 0.0001f || Math.Abs(m.M33 - 1f) > 0.0001f)
		{
			throw new InvalidDataException("Unexpected bind matrix layout.");
		}
		return new float[16]
		{
			m.M00, m.M01, m.M02, m.M03, m.M10, m.M11, m.M12, m.M13, m.M20, m.M21,
			m.M22, m.M23, m.M30, m.M31, m.M32, m.M33
		};
	}

	private string Blob<T>(T[] data) where T : unmanaged
	{
		string text = $"buffer-{blobs.Count}.bin";
		blobs.Add(text, MemoryMarshal.AsBytes(data.AsSpan()).ToArray());
		return text;
	}

	private int Texture(Texture2D t)
	{
		if (textureIds.TryGetValue(t, out var value))
		{
			return value;
		}
		int num = AstcTexture.BlockSize(t.m_TextureFormat);
		if (num > 0)
		{
			astcSources.Add(t);
		}
		string text;
		switch (t.m_TextureFormat)
		{
		case TextureFormat.BC7:
			text = "bc7";
			break;
		case TextureFormat.RGBA32:
			text = "rgba32";
			break;
		default:
			if (num > 0)
			{
				text = "astc";
				break;
			}
			throw new InvalidDataException($"Unsupported albedo {t.m_Name} ({t.m_TextureFormat}).");
		}
		string text2 = text;
		int width = t.m_Width;
		int height = t.m_Height;
		try
		{
			ReadOnlySpan<byte> raw = AstcTexture.SelectMip(t.image_data.GetData(), (text2 == "bc7") ? 4 : num, t.m_MipCount, ref width, ref height);
			byte[] rawCopy = raw.ToArray();
			int sourceWidth = width, sourceHeight = height, sourceBlock = num;
			TextureFormat sourceFormat = t.m_TextureFormat;
			string sourceName = t.m_Name;
			bool flag = num > 0 && preferAstc && AstcTexture.CanUpload(width, height);
			byte[] value2;
			if (num > 0 && !flag)
			{
				value2 = AstcTexture.ToRgba32(raw, num, ref width, ref height);
				text2 = "rgba32";
			}
			else
			{
				value2 = raw.ToArray();
			}
			string text3 = $"buffer-{blobs.Count}.bin";
			blobs.Add(text3, value2);
			value = textures.Count;
			textures.Add(new
			{
				index = value,
				name = t.m_Name,
				sourceWidth = t.m_Width,
				sourceHeight = t.m_Height,
				width = width,
				height = height,
				family = text2,
				block = num,
				gpuCompressed = flag,
				srgb = true,
				blob = text3
			});
			textureIds.Add(t, value);
			TextureSources.Add(new NativeTextureSource(sourceName, sourceFormat, sourceWidth, sourceHeight, rawCopy));
			return value;
		}
		catch (Exception ex) when ((ex is OverflowException || ex is IOException || ex is InvalidDataException || ex is DllNotFoundException || ex is EntryPointNotFoundException || ex is BadImageFormatException || ex is TypeInitializationException) ? true : false)
		{
			throw new InvalidDataException("Cannot preview albedo " + t.m_Name + ": " + ex.Message, ex);
		}
	}

	private void AddMesh(SkinnedMeshRenderer renderer)
	{
		Mesh mesh = Require(renderer.m_Mesh);
		string name = mesh.m_Name;
		if (name.Contains("shadow", StringComparison.OrdinalIgnoreCase))
		{
			return;
		}
		object obj = Require(renderer.m_GameObject).ToType()?["m_IsActive"];
		object obj2 = renderer.ToType()?["m_Enabled"];
		bool visible = (!(obj is bool) || (bool)obj) && (!(obj2 is bool) || (bool)obj2);
		int[] array = renderer.m_Bones.Select((PPtr<Transform> b) => nodes[Require(b)]).ToArray();
		float[][] array2 = mesh.m_BindPose.Select(Matrix).ToArray();
		int n = mesh.m_VertexCount;
		if (n <= 0 || n != mesh.m_Skin?.Count || array.Length == 0 || array.Length != array2.Length || mesh.m_Vertices.Length != 3 * n || mesh.m_UV0.Length != 2 * n || mesh.m_Indices.Any((uint i) => i >= n))
		{
			throw new InvalidDataException("Invalid mesh layout for " + name + ".");
		}
		ushort[] array3 = new ushort[n * 4];
		float[] array4 = new float[n * 4];
		for (int num = 0; num < n; num++)
		{
			BoneWeights4 boneWeights = mesh.m_Skin[num];
			float num2 = 0f;
			for (int num3 = 0; num3 < 4; num3++)
			{
				float num4 = boneWeights.weight[num3];
				if (!float.IsFinite(num4) || num4 < -0.0001f || (num4 > 0f && (uint)boneWeights.boneIndex[num3] >= array.Length))
				{
					throw new InvalidDataException($"Invalid skin for {name} at {num}.");
				}
				if (!(num4 <= 0f))
				{
					array3[4 * num + num3] = checked((ushort)boneWeights.boneIndex[num3]);
					num2 += (array4[4 * num + num3] = num4);
				}
			}
			if (Math.Abs(num2 - 1f) > 0.01f)
			{
				throw new InvalidDataException($"Unnormalized skin for {name} at {num}.");
			}
			for (int num5 = 0; num5 < 4; num5++)
			{
				array4[4 * num + num5] /= num2;
			}
		}
		string indicesBlob = Blob(mesh.m_Indices.ToArray());
		List<object> list = new List<object>();
		List<NativeDrawData> drawData = new List<NativeDrawData>();
		int nodeIndex = nodes[Require(renderer.m_GameObject).m_Transform];
		int num6 = 0;
		for (int num7 = 0; num7 < mesh.m_SubMeshes.Count; num7++)
		{
			int num8 = checked((int)mesh.m_SubMeshes[num7].indexCount);
			if (num8 % 3 != 0 || num6 > mesh.m_Indices.Count - num8)
			{
				throw new InvalidDataException("Invalid draw range.");
			}
			float[] uvTransform = new float[4] { 1f, 1f, 0f, 0f };
			List<int> list2 = new List<int>();
			if (num7 < renderer.m_Materials.Count && renderer.m_Materials[num7].TryGet(out var result))
			{
				foreach (var (text2, unityTexEnv2) in result.m_SavedProperties.m_TexEnvs)
				{
					if (!(text2 != "_BaseMap") && unityTexEnv2.m_Texture.TryGet(out var result2) && result2 is Texture2D t)
					{
						uvTransform = new float[4]
						{
							unityTexEnv2.m_Scale.X,
							unityTexEnv2.m_Scale.Y,
							unityTexEnv2.m_Offset.X,
							unityTexEnv2.m_Offset.Y
						};
						try
						{
							list2.Add(Texture(t));
						}
						catch (InvalidDataException ex)
						{
							Warnings.Add(ex.Message);
						}
						break;
					}
				}
			}
			list.Add(new
			{
				indicesBlob = indicesBlob,
				count = num8,
				first = num6,
				textures = list2,
				uvTransform = uvTransform,
				when = true
			});
			drawData.Add(new NativeDrawData(num6, num8, list2, uvTransform));
			num6 += num8;
		}
		float[]? normals = ((mesh.m_Normals?.Length == n * 3) ? mesh.m_Normals : null);
		meshes.Add(new
		{
			index = meshes.Count,
			name = name,
			visible = visible,
			vertexCount = n,
			indexSize = 4,
			draws = list,
			positionsBlob = Blob(mesh.m_Vertices),
			uvsBlob = Blob(mesh.m_UV0),
			normalsBlob = ((normals != null) ? Blob(normals) : null),
			skin = new
			{
				jointsBlob = Blob(array3),
				weightsBlob = Blob(array4),
				bones = array,
				bindposes = array2
			}
		});
		MeshData.Add(new NativeMeshData
		{
			Index = meshes.Count - 1,
			NodeIndex = nodeIndex,
			Name = name,
			Visible = visible,
			VertexCount = n,
			Positions = mesh.m_Vertices,
			Uvs = mesh.m_UV0,
			Normals = normals,
			Indices = mesh.m_Indices.ToArray(),
			SkinBones = array,
			Bindposes = array2,
			Joints = array3,
			Weights = array4,
			Draws = drawData
		});
		vertices += n;
		triangles += num6 / 3;
	}

	public Model(string character, AssetsManager reader, bool preferAstc = false)
	{
		Model model = this;
		this.preferAstc = preferAstc;
		Character = character;
		AnimeStudio.Object[] source = reader.assetsFileList.SelectMany((SerializedFile f) => f.Objects).ToArray();
		Animator animator = source.OfType<Animator>().Single((Animator a) => Require(a.m_GameObject).m_Name.Equals(character + "_uimodel", StringComparison.OrdinalIgnoreCase));
		Transform transform = Require(animator.m_GameObject).m_Transform;
		Visit(transform, -1, "");
		foreach (SkinnedMeshRenderer item in (from r in source.OfType<SkinnedMeshRenderer>()
			where model.nodes.ContainsKey(Require(r.m_GameObject).m_Transform)
			select r).OrderBy((SkinnedMeshRenderer r) => Require(r.m_Mesh).m_Name, StringComparer.Ordinal))
		{
			AddMesh(item);
		}
		if (meshes.Count == 0)
		{
			throw new InvalidDataException("No skinned renderers on the selected UI prefab.");
		}
		Avatar avatar = Require(animator.m_Avatar);
		Dictionary<uint, int> dictionary = new Dictionary<uint, int>();
		string key2;
		foreach (KeyValuePair<uint, string> tO in avatar.m_TOS)
		{
			tO.Deconstruct(out var key, out key2);
			uint key3 = key;
			string key4 = key2;
			if (paths.TryGetValue(key4, out var value) && value >= 0)
			{
				dictionary[key3] = value;
			}
		}
		foreach (KeyValuePair<string, int> path in paths)
		{
			path.Deconstruct(out key2, out var value2);
			string s = key2;
			int value3 = value2;
			uint key5 = Crc32.HashToUInt32(Encoding.UTF8.GetBytes(s));
			if (!avatar.m_TOS.ContainsKey(key5) && !dictionary.TryAdd(key5, value3))
			{
				dictionary[key5] = -1;
			}
		}
		IGrouping<string, AnimationClip>[] array = source.OfType<AnimationClip>().ToArray().GroupBy((AnimationClip c) => c.m_Name.Split('_').ElementAtOrDefault(2), StringComparer.OrdinalIgnoreCase)
			.ToArray();
		IGrouping<string, AnimationClip>? obj = ((array.Length == 1) ? array[0] : array.SingleOrDefault((IGrouping<string, AnimationClip> g) => string.Equals(g.Key, character.Substring(9), StringComparison.OrdinalIgnoreCase)));
		if (obj == null)
		{
			Warnings.Add("No unique set of actor clips.");
		}
		foreach (AnimationClip item2 in (((obj != null) ? obj.AsEnumerable() : null) ?? Array.Empty<AnimationClip>()).OrderBy((AnimationClip c) => c.m_Name, StringComparer.Ordinal))
		{
			try
			{
				Clips.Add(Motion.Bind(item2, dictionary));
			}
			catch (InvalidDataException ex)
			{
				Warnings.Add(item2.m_Name + ": " + ex.Message);
			}
		}
		string value4 = ((astcSources.Count == 0) ? "" : (" | source " + string.Join(", ", from t in astcSources
			group t by t.m_TextureFormat into g
			orderby g.Key
			select $"{g.Key}={g.Count()}")));
		astcSources.Clear();
		textureIds.Clear();
		nodes.Clear();
		Console.WriteLine($"{character} — {Bones.Count} nodes, {meshes.Count} meshes, {vertices} vertices, {textures.Count} textures, {Clips.Count} animations{value4}");
		foreach (string warning in Warnings)
		{
			Console.WriteLine(warning);
		}
	}

	public void Write(string dir, string title, object resources)
	{
		Directory.CreateDirectory(dir);
		foreach (var (path, bytes) in blobs)
		{
			File.WriteAllBytes(Path.Combine(dir, path), bytes);
		}
		var value = new
		{
			package = new
			{
				name = title,
				formatVersion = "Unity"
			},
			nativeGame = true,
			resource = Character,
			resources = resources,
			selection = "",
			parameters = "",
			controls = new
			{
				composable = false,
				appearances = Array.Empty<int>(),
				parameters = Array.Empty<int>()
			},
			channels = Array.Empty<int>(),
			skeleton = Bones,
			skeletonMirrored = true,
			meshes = meshes,
			textures = textures,
			clips = Clips.Select((Motion c, int i) => new
			{
				id = i,
				name = c.Name,
				duration = c.Duration,
				loop = c.Loop,
				unbound = c.Tracks.Count((int t) => t < 0)
			}),
			stats = new
			{
				vertices = vertices,
				triangles = triangles,
				bones = Bones.Count
			},
			warnings = Warnings
		};
		File.WriteAllBytes(Path.Combine(dir, "scene.json"), JsonSerializer.SerializeToUtf8Bytes(value));
	}
}
