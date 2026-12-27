using System.Runtime.InteropServices;

namespace NativePreview;

/// <summary>Android/arm64 entry point of the ACL sampler shared library.</summary>
internal static class BemAclNative
{
    [DllImport("bem_acl", CallingConvention = CallingConvention.Cdecl)]
    private static extern int bem_acl_decode(string input, string output, out int tracks, out int frames, out int width, out float rate, out int version);

    public static Motion.Decoded Decode(string input, string output)
    {
        int status = bem_acl_decode(input, output, out int tracks, out int frames, out int width, out float rate, out int version);
        if (status != 0) throw new InvalidDataException("ACL decode failed (" + status + ")");
        return new Motion.Decoded(tracks, frames, width, rate, version);
    }
}
