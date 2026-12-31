namespace NativePreview;

/// <summary>One extraction per process. Keep large decoded images and clips bounded on mobile.</summary>
internal static class PreviewWork
{
    public static int Workers { get; } = Math.Min(Environment.ProcessorCount, OperatingSystem.IsAndroid() ? 4 : 8);

    // Publish on the caller in source order. No worker writes GLB indices, diagnostics or shared streams.
    public static void InOrder<T>(int count, int limit, Func<int, T> prepare, Action<int, T> publish)
    {
        int width = Math.Min(count, Math.Min(Workers, limit));
        if (width < 2)
        {
            for (int i = 0; i < count; i++) publish(i, prepare(i));
            return;
        }
        var items = new T[width];
        for (int first = 0; first < count; first += width)
        {
            int length = Math.Min(width, count - first);
            Parallel.For(0, length, i => items[i] = prepare(first + i));
            for (int i = 0; i < length; i++)
            {
                publish(first + i, items[i]);
                items[i] = default!;
            }
        }
    }
}
