using System;
using System.IO;
using System.Runtime.InteropServices;
using AnimeStudio;
using Texture2DDecoder;

namespace NativePreview;

internal static class AstcTexture
{
	private const int MaxSide = 2048;

	internal static int BlockSize(TextureFormat format)
	{
		switch (format)
		{
		case TextureFormat.ASTC_RGB_4x4:
		case TextureFormat.ASTC_4x4:
		case TextureFormat.ASTC_RGBA_4x4:
			return 4;
		case TextureFormat.ASTC_RGB_5x5:
		case TextureFormat.ASTC_5x5:
		case TextureFormat.ASTC_RGBA_5x5:
			return 5;
		case TextureFormat.ASTC_RGB_6x6:
		case TextureFormat.ASTC_6x6:
		case TextureFormat.ASTC_RGBA_6x6:
			return 6;
		case TextureFormat.ASTC_RGB_8x8:
		case TextureFormat.ASTC_8x8:
		case TextureFormat.ASTC_RGBA_8x8:
			return 8;
		case TextureFormat.ASTC_RGB_10x10:
		case TextureFormat.ASTC_10x10:
		case TextureFormat.ASTC_RGBA_10x10:
			return 10;
		case TextureFormat.ASTC_RGB_12x12:
		case TextureFormat.ASTC_12x12:
		case TextureFormat.ASTC_RGBA_12x12:
			return 12;
		default:
			return 0;
		}
	}

	internal static ReadOnlySpan<byte> SelectMip(ReadOnlySpan<byte> bytes, int block, int mips, ref int width, ref int height)
	{
		if (width <= 0 || height <= 0)
		{
			throw new InvalidDataException("Invalid texture dimensions.");
		}
		int num = Size(width, height);
		if (num > bytes.Length)
		{
			throw new InvalidDataException("Truncated texture base mip.");
		}
		for (int i = 1; i < mips; i++)
		{
			if (Math.Max(width, height) <= 2048)
			{
				break;
			}
			int num2 = Math.Max(1, width / 2);
			int num3 = Math.Max(1, height / 2);
			int num4 = Size(num2, num3);
			if (num4 > bytes.Length - num)
			{
				break;
			}
			bytes = bytes.Slice(num);
			width = num2;
			height = num3;
			num = num4;
		}
		return bytes.Slice(0, num);
		int Size(int w, int h)
		{
			checked
			{
				if (block != 0)
				{
					return (unchecked(checked(w - 1) / block) + 1) * (unchecked(checked(h - 1) / block) + 1) * 16;
				}
				return w * h * 4;
			}
		}
	}

	internal static bool CanUpload(int width, int height)
	{
		return Math.Max(width, height) <= 2048;
	}

	private static uint ToRgba(uint bgra)
	{
		return (bgra & 0xFF00FF00u) | ((bgra & 0xFF) << 16) | ((bgra >> 16) & 0xFF);
	}

	private static void Decode(ReadOnlySpan<byte> raw, int width, int height, int block, Span<byte> result)
	{
		if (!TextureDecoder.DecodeASTC(raw, width, height, block, block, result))
		{
			throw new InvalidDataException("ASTC decompression failed.");
		}
	}

	internal static byte[] ToRgba32(ReadOnlySpan<byte> raw, int block, ref int width, ref int height)
	{
		int num = width;
		int num2 = height;
		while (!CanUpload(width, height))
		{
			width = Math.Max(1, width / 2);
			height = Math.Max(1, height / 2);
		}
		byte[] array = new byte[checked(width * height * 4)];
		Span<uint> span = MemoryMarshal.Cast<byte, uint>(array.AsSpan());
		if (width == num && height == num2)
		{
			Decode(raw, width, height, block, array);
			for (int i = 0; i < span.Length; i++)
			{
				span[i] = ToRgba(span[i]);
			}
			return array;
		}
		int num3;
		byte[] array2;
		Span<uint> span2;
		int num4;
		checked
		{
			num3 = (unchecked(checked(num - 1) / block) + 1) * 16;
			array2 = new byte[num * block * 4];
			span2 = MemoryMarshal.Cast<byte, uint>(array2.AsSpan());
			num4 = -1;
		}
		for (int j = 0; j < height; j++)
		{
			int num5 = (int)((long)j * (long)num2 / height);
			int num6 = num5 / block;
			if (num4 != num6)
			{
				Decode(raw.Slice(num6 * num3, num3), num, block, block, array2);
				num4 = num6;
			}
			int num7 = num5 % block * num;
			for (int k = 0; k < width; k++)
			{
				span[j * width + k] = ToRgba(span2[num7 + (int)((long)k * (long)num / width)]);
			}
		}
		return array;
	}
}
