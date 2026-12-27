using System.IO;
using System.Reflection;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;
using BetterEndfieldNext.Wpf;

internal static class Program
{
    [STAThread]
    static void Main()
    {
        var profile = Directory.CreateTempSubdirectory("BE-Search-");
        try
        {
            Environment.SetEnvironmentVariable("BE_HUD_SETTINGS_ROOT", profile.FullName);
            var app = new BetterEndfieldNext.Wpf.Application();
            app.InitializeComponent();
            LocalizationManager.Initialize();
            var form = new FormMain();
            // Only mount the right pane. Loading FormMain would connect to the host and check updates.
            var pane = (Border)form.FindName("PanMainRight");
            ((Border)pane.Parent).Child = null;
            var window = new Window { Content = pane, Width = 880, Height = 520, ShowInTaskbar = false,
                ShowActivated = false, Opacity = 0, Left = -12000, Top = -12000 };
            window.Show();
            var search = (TextBox)form.PageRight.FindName("FeatureSearch");
            var results = (ListBox)form.PageRight.FindName("SearchResults");
            static string Route(object item) => (string)item.GetType().GetProperty("Route")!.GetValue(item)!;
            foreach (var (query, expected) in new[] {
                ("隐藏uid", "ui#HideUidToggle"), ("hide UID", "ui#HideUidToggle"), ("ＭｍＤ", "mmd"),
                ("xInPuT", "loader#ModeXInput"), ("帧率", "display#OptOptions"), ("媒体屏", "media-screen"),
                ("模型校验", "model-settings#ExperimentalPanel"),
                ("战斗 悬浮窗", "combat#OverlayToggle"), ("相机", "free"), ("overlay", "model-settings#OverlayPanel"),
                ("模型预览", "packages"), ("动作预览", "packages"), ("model preview", "packages"),
                ("animation preview", "packages") })
            {
                search.Text = query;
                if (results.SelectedItem == null || Route(results.SelectedItem) != expected)
                    throw new Exception($"Unexpected first result for {query}, expected {expected}");
            }
            search.Text = "nonexistent_setting_12345";
            if (results.Items.Count != 0) throw new Exception("Stale search results");
            search.Text = "合并模型";
            if (results.Items.Count != 0) throw new Exception("Removed composer is still searchable");
            search.Clear();

            var index = typeof(FormMain).Assembly.GetType("BetterEndfieldNext.Wpf.OverviewSearch")!;
            var find = index.GetMethod("Find", BindingFlags.Static | BindingFlags.NonPublic)!;
            var navigate = typeof(FormMain).GetMethod("NavigateToAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
            var entries = (IEnumerable<object>)find.Invoke(null, [""])!;
            var targets = entries.Select(Route).Where(r => r.Contains('#')).ToList();
            if (targets.Count == 0) throw new Exception("Missing search targets");
            foreach (var route in targets)
            {
                var task = (Task)navigate.Invoke(form, [route])!;
                window.Dispatcher.Invoke(DispatcherPriority.Background, new Action(window.UpdateLayout));
                if (!task.IsCompleted) throw new Exception($"Navigation pending for {route}");
                task.GetAwaiter().GetResult();
                FrameworkElement scope = form.PageRight;
                if (scope is FeaturePage) scope = (FrameworkElement)((Grid)scope.FindName("Host")).Children[0];
                string name = route.Split('#')[1];
                var target = (FrameworkElement?)scope.FindName(name) ?? throw new Exception($"Unknown target {route}");
                if (!target.IsVisible)
                    target = (FrameworkElement)scope.FindName(name switch {
                        "FrameRateCombo" => "SourceCombo", "ThemePresetPanel" => "PageThemes",
                        "OptOptions" or "FrameGen" => "OptBar", _ => throw new Exception($"Hidden target {route}") });
                var y = target.TranslatePoint(new Point(), pane).Y;
                if (!target.IsVisible || y > pane.ActualHeight || y + target.ActualHeight < 0)
                    throw new Exception($"Target outside viewport for {route}");
            }
            window.Close();
            Console.WriteLine($"Overview search and {targets.Count} navigation targets passed.");
        }
        finally { profile.Delete(true); }
        // Desktop controls start foreground workers normally stopped by the main window's exit path.
        Environment.Exit(0);
    }
}
