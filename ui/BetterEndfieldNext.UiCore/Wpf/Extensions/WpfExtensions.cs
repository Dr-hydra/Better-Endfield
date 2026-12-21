using System.Windows.Controls;

namespace BetterEndfieldNext.UiCore.Wpf.Extensions;
public static class WpfExtensions {

    public static bool Any(this UIElementCollection? arr)
        => arr?.Count > 0;

}
