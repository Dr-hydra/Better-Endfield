Imports System.Windows.Threading

Public Class Application

    Public Shared ShowingTooltips As New List(Of Border)

    Private Sub Application_Startup(sender As Object, e As StartupEventArgs) Handles Me.Startup
        BetterEndfieldNext.Core.Services.DesktopStartup.RunIfRequested(e.Args)
        Encoding.RegisterProvider(CodePagesEncodingProvider.Instance)
        ToolTipService.InitialShowDelayProperty.OverrideMetadata(GetType(DependencyObject), New FrameworkPropertyMetadata(300))
        ToolTipService.BetweenShowDelayProperty.OverrideMetadata(GetType(DependencyObject), New FrameworkPropertyMetadata(400))
        ToolTipService.ShowDurationProperty.OverrideMetadata(GetType(DependencyObject), New FrameworkPropertyMetadata(9999999))
        ToolTipService.PlacementProperty.OverrideMetadata(GetType(DependencyObject), New FrameworkPropertyMetadata(Primitives.PlacementMode.Bottom))
        ToolTipService.HorizontalOffsetProperty.OverrideMetadata(GetType(DependencyObject), New FrameworkPropertyMetadata(8.0))
        ToolTipService.VerticalOffsetProperty.OverrideMetadata(GetType(DependencyObject), New FrameworkPropertyMetadata(4.0))

        ' 日志初始化失败不应阻止启动：此时 Logger.Instance 仍是 UiCore 的默认实现。
        Try
            BetterEndfieldNext.UiCore.Main.Init(
                New BetterEndfieldGuiLogger With {
                    .logFolder = Path.Combine(PathExeFolder, "logs"),
                    .MinLevel = If(ModeDebug, LogLevel.Trace, LogLevel.Info)
                })
        Catch ex As Exception
            System.Diagnostics.Debug.WriteLine($"日志初始化失败：{ex.Message}")
        End Try

        ' 必须在窗口创建前完成：它会设定 CurrentUICulture、装载 Strings.*.xaml
        ' 并注册 FrameworkElement.Loaded 的整树翻译处理器。
        LocalizationManager.Initialize()
        PageTheme.SelectForStartup()

        ' 启动期禁用控件动画，避免属性初始化时逐个触发动画。
        ' 必须在主窗口 Loaded 后配对减回去：AniControlEnabled 是全局计数器，
        ' 而 MyRadioBox / MyComboBox 等的视觉刷新条件是 AniControlEnabled = 0。
        ' 只加不减会让计数永久停在 1，所有控件状态改了但画面不刷新（点了没反应）。
        AniControlEnabled += 1
        AddHandler MainWindowLoaded, Sub() AniControlEnabled = Math.Max(0, AniControlEnabled - 1)

        '崩溃留痕：非 UI 线程的未处理异常不经过 DispatcherUnhandledException，
        '进程会直接消失且日志里什么都没有（动画线程 / 主时钟 / Task 续体都可能）。
        '这里用同步写文件兜住，下次闪退能拿到栈。
        AddHandler AppDomain.CurrentDomain.UnhandledException,
            Sub(unusedSender, args) WriteCrash("AppDomain.UnhandledException",
                                               TryCast(args.ExceptionObject, Exception), args.IsTerminating)
        AddHandler System.Threading.Tasks.TaskScheduler.UnobservedTaskException,
            Sub(unusedSender, args)
                WriteCrash("TaskScheduler.UnobservedTaskException", args.Exception, False)
                args.SetObserved()
            End Sub

        '区分「干净退出」与「硬崩溃」：进程消失时 crash.log 里若没有下面任何一行，
        '就说明它是被强杀或原生层崩溃（栈溢出 / 访问违例 / 内存耗尽），而不是谁调了 Close。
        AddHandler Me.Exit,
            Sub(unusedSender, unusedArgs) WriteCrash("Application.Exit（正常退出）", Nothing, False)
        AddHandler Me.SessionEnding,
            Sub(unusedSender, unusedArgs) WriteCrash("Application.SessionEnding（注销或关机）", Nothing, False)
        AddHandler AppDomain.CurrentDomain.ProcessExit,
            Sub(unusedSender, unusedArgs) WriteCrash("AppDomain.ProcessExit", Nothing, False)
    End Sub

    ''' <summary>把崩溃栈同步写进 logs/crash.log；日志系统本身不可靠时也能落盘。</summary>
    Private Shared Sub WriteCrash(source As String, ex As Exception, terminating As Boolean)
        Try
            Dim folder = Path.Combine(PathExeFolder, "logs")
            Directory.CreateDirectory(folder)
            Dim text =
                $"===== {DateTime.Now:yyyy-MM-dd HH:mm:ss} {source} terminating={terminating}{Environment.NewLine}" &
                If(ex IsNot Nothing, ex.ToString(), "(无异常对象)") & Environment.NewLine
            File.AppendAllText(Path.Combine(folder, "crash.log"), text)
        Catch
            '崩溃处理里再抛就没人接了
        End Try
        Try
            Logger.Error(ex, source, LogBehavior.None)
        Catch
        End Try
    End Sub

    ''' <summary>主窗口完成首次布局后触发；用于解除启动期的动画禁用。</summary>
    Public Shared Event MainWindowLoaded()

    Private Sub Application_DispatcherUnhandledException(sender As Object, e As DispatcherUnhandledExceptionEventArgs) Handles Me.DispatcherUnhandledException
        e.Handled = True
        Logger.Error(e.Exception, "未处理的界面异常", LogBehavior.None)
        MessageBox.Show(e.Exception.GetDisplay(True), "Better Endfield", MessageBoxButton.OK, MessageBoxImage.Error)
    End Sub

    Private Sub TooltipLoaded(sender As Border, e As EventArgs)
        ShowingTooltips.Add(sender)
    End Sub

    Private Sub TooltipUnloaded(sender As Border, e As RoutedEventArgs)
        ShowingTooltips.Remove(sender)
    End Sub

End Class
