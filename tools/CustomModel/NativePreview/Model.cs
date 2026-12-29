using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Hashing;
using System.Linq;
using System.Text;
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

	internal readonly List<NativeMeshData> MeshData = new List<NativeMeshData>();

	internal readonly List<NativeTextureSource> TextureSources = new List<NativeTextureSource>();

	private int vertices;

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

	private int Texture(Texture2D texture)
	{
		if (textureIds.TryGetValue(texture, out int index)) return index;

		var format = texture.m_TextureFormat;
		int block = AstcTexture.BlockSize(format);
		if (block > 0) astcSources.Add(texture);
		else if (format == TextureFormat.BC7) block = 4;
		else if (format != TextureFormat.RGBA32)
			throw new InvalidDataException($"Unsupported albedo {texture.m_Name} ({format}).");

		try
		{
			int width = texture.m_Width, height = texture.m_Height;
			// Keep just the selected mip after AssetsManager.Clear. Decode once during GLB export.
			var raw = AstcTexture.SelectMip(texture.image_data.GetData(), block, texture.m_MipCount, ref width, ref height);
			index = TextureSources.Count;
			TextureSources.Add(new NativeTextureSource(texture.m_Name, format, width, height, raw.ToArray()));
			textureIds.Add(texture, index);
			return index;
		}
		catch (Exception ex) when (ex is OverflowException or IOException or InvalidDataException)
		{
			throw new InvalidDataException("Cannot preview albedo " + texture.m_Name + ": " + ex.Message, ex);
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
			int texture = -1;
			if (num7 < renderer.m_Materials.Count && renderer.m_Materials[num7].TryGet(out var result))
			{
				foreach (var (text2, unityTexEnv2) in result.m_SavedProperties.m_TexEnvs)
				{
					if (text2 == "_BaseMap" && unityTexEnv2.m_Texture.TryGet(out var result2) && result2 is Texture2D t)
					{
						try
						{
							texture = Texture(t);
						}
						catch (InvalidDataException ex)
						{
							Warnings.Add(ex.Message);
						}
						break;
					}
				}
			}
			drawData.Add(new NativeDrawData(num6, num8, texture));
			num6 += num8;
		}
		float[]? normals = ((mesh.m_Normals?.Length == n * 3) ? mesh.m_Normals : null);
		MeshData.Add(new NativeMeshData
		{
			NodeIndex = nodeIndex,
			Name = name,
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
	}

	public Model(string character, AssetsManager reader)
	{
		Model model = this;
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
		if (MeshData.Count == 0)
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
		Console.WriteLine($"{character} — {Bones.Count} nodes, {MeshData.Count} meshes, {vertices} vertices, {TextureSources.Count} textures, {Clips.Count} animations{value4}");
		foreach (string warning in Warnings)
		{
			Console.WriteLine(warning);
		}
	}
}
