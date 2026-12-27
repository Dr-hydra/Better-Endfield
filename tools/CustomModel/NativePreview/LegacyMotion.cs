using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using AnimeStudio;

namespace NativePreview;

internal sealed class LegacyMotion
{
	private readonly record struct Binding(int Track, int Curve, int Offset, int Width);

	private readonly record struct Key(float Time, float A, float B, float C, float D);

	private readonly List<Binding> bindings = new List<Binding>();

	private readonly int[] denseRotations;

	private readonly uint[] stream;

	private readonly float[] dense;

	private readonly float[] constants;

	private readonly int trackCount;

	private readonly int streamCount;

	private readonly int denseCount;

	private readonly int denseFrames;

	private readonly int frames;

	private readonly float start;

	private readonly float stop;

	private readonly float rate;

	private readonly float denseBegin;

	private readonly float denseRate;

	public LegacyMotion(AnimationClip clip)
	{
		ClipMuscleConstant clipMuscleConstant = clip.m_MuscleClip ?? throw new InvalidDataException("Missing legacy motion data.");
		Clip clip2 = clipMuscleConstant.m_Clip ?? throw new InvalidDataException("Missing legacy clip.");
		ACLClip aCLClip = clip2.m_ACLClip;
		if (aCLClip == null || !aCLClip.IsSet)
		{
			AnimClipAclCompressedBuffer aclCompressedBuffer = clip.m_AclCompressedBuffer;
			if (aclCompressedBuffer == null || !(aclCompressedBuffer.TransformBufferData?.Length > 0))
			{
				DenseClip denseClip = clip2.m_DenseClip;
				dense = denseClip?.m_SampleArray ?? Array.Empty<float>();
				denseFrames = denseClip?.m_FrameCount ?? 0;
				denseBegin = denseClip?.m_BeginTime ?? 0f;
				denseRate = denseClip?.m_SampleRate ?? 0f;
				stream = clip2.m_StreamedClip?.data ?? Array.Empty<uint>();
				constants = clip2.m_ConstantClip?.data ?? Array.Empty<float>();
				StreamedClip streamedClip = clip2.m_StreamedClip;
				if ((streamedClip != null && streamedClip.curveCount > int.MaxValue) || (denseClip != null && denseClip.m_CurveCount > int.MaxValue))
				{
					throw new InvalidDataException("Invalid legacy curve count.");
				}
				streamCount = (int)(clip2.m_StreamedClip?.curveCount ?? 0);
				denseCount = (int)(denseClip?.m_CurveCount ?? 0);
				if (denseFrames < 0 || (long)denseFrames * (long)denseCount != dense.Length || (denseCount > 0 && (denseFrames == 0 || !float.IsFinite(denseBegin) || !float.IsFinite(denseRate) || denseRate <= 0f)))
				{
					throw new InvalidDataException("Invalid dense curve buffer.");
				}
				start = clipMuscleConstant.m_StartTime;
				stop = clipMuscleConstant.m_StopTime;
				rate = ((clip.m_SampleRate > 0f) ? clip.m_SampleRate : denseRate);
				double num = ((double)stop - (double)start) * (double)rate;
				if (!double.IsFinite(num) || num < 0.0 || rate <= 0f || num >= 2147483646.0)
				{
					throw new InvalidDataException("Invalid legacy clip timing.");
				}
				frames = (int)Math.Round(num) + 1;
				Dictionary<uint, int> dictionary = new Dictionary<uint, int>();
				HashSet<(uint, uint)> hashSet = new HashSet<(uint, uint)>();
				int num2 = 0;
				foreach (GenericBinding item in clip.m_ClipBindingConstant?.genericBindings ?? throw new InvalidDataException("Missing legacy curve bindings."))
				{
					if (item.isPPtrCurve != 0 || item.isIntCurve != 0)
					{
						throw new InvalidDataException("Unsupported discrete animation curve.");
					}
					if (item.typeID == ClassIDType.Animator)
					{
						num2++;
						continue;
					}
					if (item.typeID != ClassIDType.Transform)
					{
						throw new InvalidDataException($"Unsupported legacy binding {item.typeID}.");
					}
					int offset = item.attribute switch
					{
						1u => 4, 
						2u => 0, 
						3u => 7, 
						_ => throw new InvalidDataException($"Unsupported legacy Transform attribute {item.attribute}."), 
					};
					if (!hashSet.Add((item.path, item.attribute)))
					{
						throw new InvalidDataException("Duplicate transform curve.");
					}
					dictionary.TryAdd(item.path, dictionary.Count);
					int num3 = ((item.attribute == 2) ? 4 : 3);
					bindings.Add(new Binding(dictionary[item.path], num2, offset, num3));
					num2 += num3;
				}
				trackCount = dictionary.Count;
				if (trackCount == 0 || num2 != (long)streamCount + (long)denseCount + constants.Length)
				{
					throw new InvalidDataException($"Legacy curve count mismatch ({num2} vs {streamCount}+{denseCount}+{constants.Length}).");
				}
				denseRotations = (from b in bindings
					where b.Width == 4 && b.Curve >= streamCount && b.Curve + b.Width <= streamCount + denseCount
					select b.Curve - streamCount).ToArray();
				return;
			}
		}
		throw new InvalidDataException("Mixed ACL and legacy curves are unsupported.");
	}

	private List<Key>[] ReadKeys()
	{
		List<Key>[] array = new List<Key>[streamCount];
		int pos = 0;
		float num = float.NegativeInfinity;
		while (pos < stream.Length)
		{
			if (stream.Length - pos < 2)
			{
				throw new InvalidDataException("Truncated streamed frame.");
			}
			float num2 = Number();
			uint num3 = stream[pos++];
			if (float.IsNaN(num2) || num2 < num || num3 > (stream.Length - pos) / 5)
			{
				throw new InvalidDataException("Invalid streamed frame.");
			}
			num = num2;
			bool flag = num2 == float.MinValue || !float.IsFinite(num2);
			for (int i = 0; i < num3; i++)
			{
				uint num4 = stream[pos++];
				if (num4 >= streamCount)
				{
					throw new InvalidDataException("Invalid streamed curve index.");
				}
				if (flag)
				{
					pos += 4;
					continue;
				}
				Key item = new Key(num2, Number(), Number(), Number(), Number());
				List<Key>[] array2 = array;
				uint num5 = num4;
				(array2[num5] ?? (array2[num5] = new List<Key>())).Add(item);
			}
		}
		if (array.Any((List<Key> list) => list == null))
		{
			throw new InvalidDataException("Missing streamed curve samples.");
		}
		return array;
		float Number()
		{
			return BitConverter.UInt32BitsToSingle(stream[pos++]);
		}
	}

	private void SampleDense(double time, Span<float> values)
	{
		double num = Math.Clamp((time - (double)denseBegin) * (double)denseRate, 0.0, denseFrames - 1);
		int num2 = (int)num;
		Span<float> span = dense.AsSpan(num2 * denseCount, denseCount);
		Span<float> span2 = dense.AsSpan(Math.Min(num2 + 1, denseFrames - 1) * denseCount, denseCount);
		float num3 = (float)(num - (double)num2);
		if (num3 == 0f)
		{
			span.CopyTo(values);
			return;
		}
		for (int i = 0; i < denseCount; i++)
		{
			values[i] = float.Lerp(span[i], span2[i], num3);
		}
		int[] array = denseRotations;
		foreach (int num4 in array)
		{
			float num5 = 0f;
			for (int k = num4; k < num4 + 4; k++)
			{
				num5 += span[k] * span2[k];
			}
			if (num5 < 0f)
			{
				for (int l = num4; l < num4 + 4; l++)
				{
					values[l] = float.Lerp(span[l], 0f - span2[l], num3);
				}
			}
		}
	}

	public Motion.Decoded Decode(string output, List<Bone> bones, int[] tracks)
	{
		if (tracks.Length != trackCount || tracks.Any((int i) => i < -1 || i >= bones.Count) || bones.Count == 0 || (long)frames * (long)bones.Count > 53687091 || bones.Any((Bone b) => b.rest.Length != 10 || !b.rest.All(float.IsFinite)))
		{
			throw new InvalidDataException("Invalid legacy skeleton or frame dimensions.");
		}
		List<Key>[] array = ReadKeys();
		int[] array2 = new int[streamCount];
		float[] array3 = new float[streamCount + denseCount + constants.Length];
		constants.CopyTo(array3, streamCount + denseCount);
		float[] array4 = bones.SelectMany((Bone b) => b.rest).ToArray();
		string text = output + "." + Guid.NewGuid().ToString("N") + ".part";
		try
		{
			using (FileStream fileStream = File.Create(text))
			{
				for (int num = 0; num < frames; num++)
				{
					double num2 = ((num > 0 && num == frames - 1) ? ((double)stop) : ((double)start + (double)num / (double)rate));
					float num3 = (float)num2;
					for (int num4 = 0; num4 < streamCount; num4++)
					{
						List<Key> list = array[num4];
						int num5;
						for (num5 = array2[num4]; num5 + 1 < list.Count && list[num5 + 1].Time <= num3; num5++)
						{
						}
						array2[num4] = num5;
						Key key = list[num5];
						double num6 = (double)num3 - (double)key.Time;
						array3[num4] = ((num6 <= 0.0 || num5 == list.Count - 1) ? key.D : ((float)((((double)key.A * num6 + (double)key.B) * num6 + (double)key.C) * num6 + (double)key.D)));
					}
					if (denseCount > 0)
					{
						SampleDense(num2, array3.AsSpan(streamCount, denseCount));
					}
					foreach (Binding binding in bindings)
					{
						int num7 = tracks[binding.Track];
						if (num7 < 0)
						{
							continue;
						}
						Span<float> span = array3.AsSpan(binding.Curve, binding.Width);
						Span<float> destination = array4.AsSpan(num7 * 10 + binding.Offset, binding.Width);
						Span<float> span2 = span;
						for (int num8 = 0; num8 < span2.Length; num8++)
						{
							if (!float.IsFinite(span2[num8]))
							{
								throw new InvalidDataException("Non-finite legacy transform.");
							}
						}
						span.CopyTo(destination);
						if (binding.Width == 4)
						{
							float num9 = MathF.Sqrt(destination[0] * destination[0] + destination[1] * destination[1] + destination[2] * destination[2] + destination[3] * destination[3]);
							if (!float.IsFinite(num9) || num9 < 1E-08f)
							{
								throw new InvalidDataException("Invalid legacy rotation.");
							}
							for (int num10 = 0; num10 < 4; num10++)
							{
								destination[num10] /= num9;
							}
						}
					}
					fileStream.Write(MemoryMarshal.AsBytes(array4.AsSpan()));
				}
			}
			File.Move(text, output, overwrite: true);
		}
		finally
		{
			File.Delete(text);
		}
		return new Motion.Decoded(trackCount, frames, 10, rate, -1);
	}
}
