using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text.Json;
using AnimeStudio;

namespace NativePreview;

internal sealed record Motion(string Name, float Duration, bool Loop, byte[] Buffer, int[] Tracks, byte[] Channels, LegacyMotion? Legacy)
{
	public sealed record Decoded(int tracks, int frames, int width, float rate, int version);
	public sealed record Samples(int Frames, float Rate, float[] Values);

	public static Motion Bind(AnimationClip clip, Dictionary<uint, int> resolved)
	{
		AnimClipAclCompressedBuffer aclCompressedBuffer = clip.m_AclCompressedBuffer;
		LegacyMotion? legacyMotion = aclCompressedBuffer?.Version == -1 ? new LegacyMotion(clip) : null;
		if (legacyMotion == null && (aclCompressedBuffer == null || aclCompressedBuffer.Version != 10 || aclCompressedBuffer.TransformBufferData.Length == 0))
		{
			throw new InvalidDataException("Unsupported motion stream.");
		}
		IGrouping<uint, GenericBinding>[] array = (from b in clip.m_ClipBindingConstant.genericBindings.Where((GenericBinding b) => b.typeID == ClassIDType.Transform).ToArray()
			group b by b.path).ToArray();
		if ((legacyMotion == null && array.Length != aclCompressedBuffer?.OutputTrackCount) || array.Length == 0)
		{
			throw new InvalidDataException($"Unresolved track layout ({array.Length}/{aclCompressedBuffer?.OutputTrackCount}).");
		}
		int[] array2 = new int[array.Length];
		byte[] array3 = new byte[array.Length];
		int num = 0;
		for (int num2 = 0; num2 < array.Length; num2++)
		{
			if (!resolved.TryGetValue(array[num2].Key, out var value) || value < 0)
			{
				array2[num2] = -1;
				num++;
			}
			else
			{
				array2[num2] = value;
			}
			foreach (GenericBinding item in array[num2])
			{
				ref byte reference = ref array3[num2];
				int num3 = reference;
				reference = (byte)(num3 | (item.attribute switch
				{
					1u => (byte)1,
					2u => (byte)2,
					3u => (byte)4,
					_ => throw new InvalidDataException("Unsupported transform attribute."),
				}));
			}
		}
		if (num == array.Length)
		{
			throw new InvalidDataException("Avatar path mismatch.");
		}
		return new Motion(clip.m_Name, clip.m_MuscleClip.m_StopTime - clip.m_MuscleClip.m_StartTime, clip.m_MuscleClip.m_LoopTime, aclCompressedBuffer?.TransformBufferData ?? Array.Empty<byte>(), array2, array3, legacyMotion);
	}

	public Samples Decode(string scratch, List<Bone> bones)
	{
		if (Legacy != null)
		{
			return Legacy.Decode(bones, Tracks);
		}
		string text = Path.Combine(scratch, "clip-" + Guid.NewGuid().ToString("N") + ".acl");
		string output = Path.ChangeExtension(text, ".bin");
		try
		{
			File.WriteAllBytes(text, Buffer);
			Decoded decoded;
			if (OperatingSystem.IsAndroid())
			{
				decoded = BemAclNative.Decode(text, output);
			}
			else
			{
				string aclName = OperatingSystem.IsWindows() ? "bem_acl.exe" : "bem_acl";
				using Process process = Process.Start(new ProcessStartInfo(Path.Combine(AppContext.BaseDirectory, aclName))
				{
					UseShellExecute = false,
					CreateNoWindow = true,
					RedirectStandardOutput = true,
					RedirectStandardError = true,
					ArgumentList = { text, output }
				}) ?? throw new IOException("Could not start the ACL sampler.");
				if (!process.WaitForExit(30000))
				{
					process.Kill();
					throw new TimeoutException(Name);
				}
				if (process.ExitCode != 0)
				{
					throw new InvalidDataException(process.StandardError.ReadToEnd());
				}
				decoded = JsonSerializer.Deserialize<Decoded>(process.StandardOutput.ReadToEnd())
					?? throw new InvalidDataException("Missing ACL sampler result.");
			}
			if (decoded.tracks != Tracks.Length || decoded.width != 10 || decoded.frames <= 0 || decoded.rate <= 0f)
			{
				throw new InvalidDataException("Invalid ACL track count.");
			}
			ReadOnlySpan<float> readOnlySpan = MemoryMarshal.Cast<byte, float>(File.ReadAllBytes(output));
			int num = bones.Count * 10;
			float[] array;
			float[] array2;
			checked
			{
				if (readOnlySpan.Length != decoded.tracks * decoded.frames * 10)
				{
					throw new InvalidDataException("Truncated ACL output.");
				}
				array = new float[num * decoded.frames];
				array2 = bones.SelectMany((Bone b) => b.rest).ToArray();
			}
			for (int num2 = 0; num2 < decoded.frames; num2++)
			{
				array2.CopyTo(array, num2 * num);
				for (int num3 = 0; num3 < Tracks.Length; num3++)
				{
					if (Tracks[num3] >= 0)
					{
						ReadOnlySpan<float> readOnlySpan2 = readOnlySpan.Slice((num2 * decoded.tracks + num3) * 10, 10);
						Span<float> destination = array.AsSpan(num2 * num + Tracks[num3] * 10, 10);
						if ((Channels[num3] & 2) != 0) readOnlySpan2.Slice(0, 4).CopyTo(destination);
						if ((Channels[num3] & 1) != 0) readOnlySpan2.Slice(4, 3).CopyTo(destination.Slice(4));
						if ((Channels[num3] & 4) != 0) readOnlySpan2.Slice(7, 3).CopyTo(destination.Slice(7));
					}
				}
			}
			// The sampler still owns its file interface. Keep the expanded pose
			// in memory instead of writing and reading a second, larger file.
			return new Samples(decoded.frames, decoded.rate, array);
		}
		finally
		{
			try { File.Delete(text); } catch (IOException) { }
			try { File.Delete(output); } catch (IOException) { }
		}
	}
}
