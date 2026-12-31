using System.IO;
using System.IO.Compression;
using BetterEndfieldNext.Core.Services;
using System.Reflection;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;
using BetterEndfieldNext.Wpf;

internal static class Program
{
    static void CheckDesktopStorage(string root)
    {
        var settings = Path.Combine(root, "BetterEndfieldNext", "Setup.ini");
        Settings.Set("WindowWidth", 901);
        File.AppendAllText(settings, "External:preserve\r\n");
        using (File.Open(settings, FileMode.Open, FileAccess.Read, FileShare.Read))
        {
            Settings.Set("WindowWidth", 902);
            if (Settings.Get<int>("WindowWidth") != 901 || !File.ReadAllText(settings).Contains("WindowWidth:901"))
                throw new Exception("Failed save changed the cached or persisted width");
        }
        Settings.Set("WindowWidth", 902);
        var saved = File.ReadAllText(settings);
        if (Settings.Get<int>("WindowWidth") != 902 || !saved.Contains("WindowWidth:902") ||
            !saved.Contains("External:preserve")) throw new Exception("Lost setting after retry");

        var diagnostic = typeof(PclLogger).GetMethod("WriteDiagnostic", BindingFlags.NonPublic | BindingFlags.Static)!;
        diagnostic.Invoke(null, ["fixture", "accessToken=fixture-secret", new Exception("token: private-value"), false]);
        var report = File.ReadAllText(Path.Combine(root, "logs", "crash.log"));
        if (report.Contains("fixture-secret") || report.Contains("private-value") || !report.Contains("********"))
            throw new Exception("Crash log did not redact sensitive values");
        diagnostic.Invoke(null, ["exit-event", "", null, true]);
        diagnostic.Invoke(null, ["duplicate-exit", "", null, true]);
        var exit = File.ReadAllText(Path.Combine(root, "logs", "exit.log"));
        if (!exit.Contains("exit-event") || exit.Contains("duplicate-exit") || report.Contains("exit-event"))
            throw new Exception("Incorrect exit log separation");
    }

    static void CheckLogging(string root)
    {
        string ini = Path.Combine(root, "BetterEndfieldNext.ini");
        File.WriteAllText(ini, "[Logging]\nlevel=off\nmodule.manager=debug\n");
        DiagnosticLogs.Reload();
        DiagnosticLogs.Write("trace", "must be filtered");
        DiagnosticLogs.Write("debug", "uid=42221 input C:\\Users\\Player\\test");
        DiagnosticLogs.Write("error", "Authorization: Bearer hidden");
        string log = Path.Combine(root, "logs", "better_endfield_gui.log");
        string text = File.ReadAllText(log);
        if (!text.Contains("[DEBUG]") || !text.Contains("[ERROR]") || text.Contains("42221")
            || text.Contains("Player") || text.Contains("hidden") || text.Contains("filtered"))
            throw new Exception("Manager log level, immediate flush or masking failed");
        string unrelated = Path.Combine(root, "logs", "other.log");
        File.WriteAllText(unrelated, "private file");
        File.WriteAllText(Path.Combine(root,"logs","BetterEndfieldNext.log.1"),"account=secret&token=hidden");
        string zip = Path.Combine(root, "report.zip");
        if (DiagnosticLogs.Export(zip) < 2) throw new Exception("Missing export entries");
        using (var archive = ZipFile.OpenRead(zip))
        {
            var entry = archive.GetEntry("logs/BetterEndfieldNext.log.1") ?? throw new Exception("Rotated log missing");
            using var reader = new StreamReader(entry.Open());
            var content = reader.ReadToEnd();
            if (content.Contains("secret") || content.Contains("hidden") || archive.GetEntry("logs/other.log") != null)
                throw new Exception("Export contained private data");
        }
        if (DiagnosticLogs.Clear() != 0 || File.Exists(log) || !File.Exists(unrelated) || !File.Exists(zip))
            throw new Exception("Clearing affected unrelated files or kept managed logs");
    }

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
                ("日志级别", "logging#LogLevelCombo"), ("导出日志", "logging#ExportLogsButton"),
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
            ModBase.PathExeFolder = profile.FullName + Path.DirectorySeparatorChar;
            CheckDesktopStorage(profile.FullName);
            CheckLogging(profile.FullName);
            window.Close();
            Console.WriteLine($"Overview search and {targets.Count} navigation targets passed.");
        }
        finally { profile.Delete(true); }
        // Desktop controls start foreground workers normally stopped by the main window's exit path.
        Environment.Exit(0);
    }
}
