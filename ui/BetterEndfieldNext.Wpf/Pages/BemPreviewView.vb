Imports System.Text.Json
Imports BetterEndfieldNext.Core.Services
Imports Microsoft.Web.WebView2.Core
Imports Microsoft.Web.WebView2.Wpf

''' <summary>每个窗口只向离线预览页公开固定页面文件和本窗口生成的场景。</summary>
Friend Class BemPreviewView
    Inherits Grid
    Implements IDisposable

    Private Const HostName As String = "bem-preview.local"
    Private Const Headers As String = "Cache-Control: no-store" & vbCrLf & "X-Content-Type-Options: nosniff" & vbCrLf
    Private Shared ReadOnly PreviewAssets As String() = {
        "index.html", "preview.css", "renderer.js", "skinning.js", "motion.js", "game.js", "gltf.js", "rig.js",
        "preview.js", "bcn.js", "decode-worker.js", "THIRD_PARTY.md"
    }
    Private Shared ReadOnly LoadTimeout As TimeSpan = TimeSpan.FromSeconds(90)

    Private ReadOnly Backend As DesktopRpc
    Private ReadOnly PackageId As String
    Private ReadOnly Directory As String =
        Path.Combine(Path.GetTempPath(), "BetterEndfieldNext", "preview-" & Guid.NewGuid().ToString("N"))
    Private ReadOnly Lifetime As New CancellationTokenSource()
    Private ReadOnly Status As New TextBlock With {
        .Margin = New Thickness(16),
        .TextWrapping = TextWrapping.Wrap,
        .VerticalAlignment = VerticalAlignment.Center
    }

    Private View As WebView2
    Private LoadTask As Task = Task.CompletedTask
    Private Started As Boolean
    Private IsClosed As Boolean
    Private Ready As Boolean
    Private SceneId As String
    Private PreviousSceneId As String
    Private SceneFiles As BemPreviewFiles
    Private PreviousSceneFiles As BemPreviewFiles
    Private PackagePath As String
    Private Selection As String = ""
    Private ParameterValues As String = ""
    Private SourceStamp As Long()

    Public Event Saved()

    Public Sub New(backend As DesktopRpc, packageId As String)
        Me.Backend = backend
        Me.PackageId = packageId

        RowDefinitions.Add(New RowDefinition With {.Height = GridLength.Auto})
        RowDefinitions.Add(New RowDefinition With {.Height = New GridLength(1, GridUnitType.Star)})
        Grid.SetRow(Status, 1)
        Status.Text = TrSource("正在初始化预览…")
        Children.Add(Status)
        AddHandler Me.Loaded, AddressOf Initialize
    End Sub

    Public Sub Dispose() Implements IDisposable.Dispose
        If IsClosed Then Return
        IsClosed = True
        Lifetime.Cancel()
        Try
            If View IsNot Nothing Then View.Dispose()
        Catch ex As Exception
            Logger.Warn(ex, "关闭预览 WebView2 失败")
        End Try
        CleanupAsync()
    End Sub

    Private Async Sub CleanupAsync()
        Try
            Await LoadTask.ConfigureAwait(False)
        Catch ex As Exception
            Logger.Warn(ex, "关闭预览时加载任务失败")
        End Try
        Await DeleteTemporaryDirectoryAsync(Directory).ConfigureAwait(False)
        Lifetime.Dispose()
    End Sub

    Private Shared Async Function DeleteTemporaryDirectoryAsync(folder As String) As Task
        ' 断开预览管道后，后台转换器可能还在退出并释放文件句柄。
        For attempt As Integer = 0 To 4
            If attempt > 0 Then Await Task.Delay(150 * attempt).ConfigureAwait(False)
            Try
                If System.IO.Directory.Exists(folder) Then System.IO.Directory.Delete(folder, True)
                Return
            Catch ex As Exception When TypeOf ex Is IOException OrElse TypeOf ex Is UnauthorizedAccessException
                If attempt = 4 Then Logger.Warn(ex, "清理模型预览缓存失败")
            End Try
        Next
    End Function

    Private Shared Function LocalUri(url As String) As Uri
        Dim target As Uri = Nothing
        If Not Uri.TryCreate(url, UriKind.Absolute, target) OrElse target.Scheme <> "https" OrElse
           target.Host <> HostName OrElse Not target.IsDefaultPort OrElse target.UserInfo.Length <> 0 Then Return Nothing
        Return target
    End Function

    Private Shared Function ContentType(name As String) As String
        Select Case Path.GetExtension(name).ToLowerInvariant()
            Case ".html" : Return "text/html; charset=utf-8"
            Case ".css" : Return "text/css; charset=utf-8"
            Case ".js" : Return "text/javascript; charset=utf-8"
            Case ".json" : Return "application/json"
            Case ".webp" : Return "image/webp"
            Case ".png" : Return "image/png"
            Case ".jpg", ".jpeg" : Return "image/jpeg"
            Case Else : Return "application/octet-stream"
        End Select
    End Function

    Private Function FilesFor(id As String) As BemPreviewFiles
        If id.Length <> 32 Then Return Nothing
        If id = SceneId Then Return SceneFiles
        If id = PreviousSceneId Then Return PreviousSceneFiles
        Return Nothing
    End Function

    ' 不映射目录。网页只能获取固定的嵌入资源和当前两个场景明确允许的文件。
    Private Async Sub Serve(sender As CoreWebView2, args As CoreWebView2WebResourceRequestedEventArgs)
        Dim content As Stream = Nothing
        Try
            Dim env = sender.Environment
            args.Response = env.CreateWebResourceResponse(Nothing, 404, "Not Found", Headers)
            If IsClosed OrElse args.Request.Method <> "GET" Then Return
            Dim target = LocalUri(args.Request.Uri)
            If target Is Nothing Then Return
            Dim resource = target.AbsolutePath.Substring(1)
            Using deferral = args.GetDeferral()
                If PreviewAssets.Contains(resource, StringComparer.Ordinal) Then
                    content = GetType(BemPreviewView).Assembly.GetManifestResourceStream("BetterEndfieldNext.BemPreview." & resource)
                Else
                    Dim parts = resource.Split("/"c)
                    If parts.Length <> 3 OrElse parts(0) <> "data" Then Return
                    Dim files = FilesFor(parts(1))
                    If files Is Nothing Then Return
                    Dim input = Await Task.Run(Function() files.Open(parts(2)))
                    content = input
                    If IsClosed OrElse FilesFor(parts(1)) IsNot files OrElse input Is Nothing Then Return
                    resource = input.Name
                End If
                If content Is Nothing Then Return
                Dim responseHeaders = Headers & "Content-Type: " & ContentType(resource) &
                                      vbCrLf & "Content-Length: " & content.Length.ToString(CultureInfo.InvariantCulture)
                args.Response = env.CreateWebResourceResponse(content, 200, "OK", responseHeaders)
                content = Nothing ' WebView2 异步读取流，不能在事件返回时关闭。
            End Using
        Catch ex As Exception
            If Not IsClosed Then Logger.Warn(ex, "读取模型预览文件失败")
        Finally
            content?.Dispose()
        End Try
    End Sub

    Private Shared Function ThemeKey() As String
        Dim key = PageTheme.Current
        Return If(key = "Default", "wpf", key.ToLowerInvariant())
    End Function

    Friend Async Sub RefreshTheme()
        If IsClosed OrElse View Is Nothing Then Return
        Try
            Dim surface = TryCast(TryFindResource("UiHistorySurface"), SolidColorBrush)
            If surface IsNot Nothing Then
                Dim color = surface.Color
                View.DefaultBackgroundColor = System.Drawing.Color.FromArgb(color.R, color.G, color.B)
            End If
            If Ready Then
                ' 只更新页面配色，保留预览选项、相机和已上传的纹理。
                Await View.ExecuteScriptAsync("window.bemPreviewSetTheme(" & JsonSerializer.Serialize(ThemeKey()) & ");")
            End If
        Catch ex As Exception
            If Not IsClosed Then Logger.Warn(ex, "同步模型预览主题失败")
        End Try
    End Sub

    Private Async Sub Initialize(sender As Object, e As RoutedEventArgs)
        If Started OrElse IsClosed Then Return
        Started = True
        Try
            System.IO.Directory.CreateDirectory(Directory)
            View = New WebView2 With {.AllowExternalDrop = False}
            RefreshTheme()
            Grid.SetRow(View, 1)
            Children.Insert(0, View)

            Dim profile = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
                                       "BetterEndfieldNext", "BemPreviewWebView")
            Dim webViewEnvironment = Await CoreWebView2Environment.CreateAsync(Nothing, profile, Nothing)
            If IsClosed Then Return
            Await View.EnsureCoreWebView2Async(webViewEnvironment)
            If IsClosed Then Return

            Dim core = View.CoreWebView2
            core.AddWebResourceRequestedFilter("*", CoreWebView2WebResourceContext.All, CoreWebView2WebResourceRequestSourceKinds.All)
            AddHandler core.WebResourceRequested, AddressOf Serve
            AddHandler core.FrameNavigationStarting, Sub(frameSender, args) args.Cancel = True
            AddHandler core.LaunchingExternalUriScheme, Sub(schemeSender, args) args.Cancel = True
            core.Settings.AreDevToolsEnabled = False
            core.Settings.AreDefaultContextMenusEnabled = False
            core.Settings.IsStatusBarEnabled = False
            core.Settings.AreHostObjectsAllowed = False
            AddHandler core.PermissionRequested, Sub(permissionSender, args)
                args.State = CoreWebView2PermissionState.Deny
            End Sub
            AddHandler core.NewWindowRequested, Sub(windowSender, args) args.Handled = True
            AddHandler core.DownloadStarting, Sub(downloadSender, args) args.Cancel = True
            AddHandler core.NavigationStarting, Sub(navigationSender, args)
                args.Cancel = LocalUri(args.Uri)?.AbsolutePath <> "/index.html"
            End Sub
            AddHandler core.ProcessFailed, Sub(processSender, args)
                If Not IsClosed Then
                    Status.Visibility = Visibility.Visible
                    Status.Text = TrSource("预览进程已退出，请关闭后重新打开。")
                End If
            End Sub
            AddHandler core.WebMessageReceived, AddressOf MessageReceived
            Dim initialTheme = ThemeKey()
            AddHandler core.NavigationCompleted, Sub(completedSender, args)
                If IsClosed Then Return
                Ready = args.IsSuccess
                ' 导航过程中也可能切换主题，此时页面先前还不能执行脚本。
                If Ready AndAlso ThemeKey() <> initialTheme Then RefreshTheme()
                Status.Visibility = If(args.IsSuccess, Visibility.Collapsed, Visibility.Visible)
                If Not args.IsSuccess Then Status.Text = TrSource("预览页面加载失败：") & args.WebErrorStatus.ToString()
            End Sub

            View.Source = New Uri("https://" & HostName & "/index.html?lang=" & If(IsEnglish, "en", "zh") &
                                  "&theme=" & initialTheme)
        Catch ex As Exception
            If IsClosed Then Return
            If View IsNot Nothing Then
                Try
                    View.Dispose()
                Catch disposeError As Exception
                    Logger.Warn(disposeError, "销毁预览 WebView2 失败")
                End Try
                Children.Remove(View)
                View = Nothing
            End If
            Children.Remove(Status)
            Status.Margin = New Thickness(0)
            Status.Text = TrSource("无法打开预览。若缺少 Microsoft Edge WebView2 Runtime，请安装后重试。其他管理功能不受影响。") &
                          Environment.NewLine & Environment.NewLine & ex.Message
            Dim panel As New StackPanel With {.Margin = New Thickness(16)}
            panel.Children.Add(Status)
            Dim install As New Button With {.Content = TrSource("获取 WebView2 Runtime"), .Height = 34, .MinWidth = 160}
            install.SetResourceReference(StyleProperty, "UiActionButton")
            AddHandler install.Click, Sub(buttonSender, args)
                Try
                    System.Diagnostics.Process.Start(
                        New System.Diagnostics.ProcessStartInfo("https://developer.microsoft.com/microsoft-edge/webview2/") With
                        {.UseShellExecute = True})
                Catch openError As Exception
                    Hint(TrSource("打开链接失败：") & openError.Message, HintType.Red)
                End Try
            End Sub
            panel.Children.Add(install)
            Grid.SetRow(panel, 1)
            Children.Add(panel)
            Logger.Warn(ex, "初始化模型预览失败")
        End Try
    End Sub

    Private Sub MessageReceived(sender As CoreWebView2, args As CoreWebView2WebMessageReceivedEventArgs)
        If IsClosed Then Return
        If LocalUri(args.Source)?.AbsolutePath <> "/index.html" OrElse Not LoadTask.IsCompleted OrElse
           args.WebMessageAsJson.Length > 131072 Then Return
        Try
            Using document = JsonDocument.Parse(args.WebMessageAsJson)
                Dim root = document.RootElement
                Dim messageType = root.GetProperty("type").GetString()

                If messageType = "save" Then
                    If SceneId IsNot Nothing AndAlso root.GetProperty("id").GetString() = SceneId Then
                        LoadTask = SaveAsync()
                    End If
                    Return
                End If

                If messageType <> "load" Then Return
                Dim resource = root.GetProperty("resource").GetString()
                If resource Is Nothing OrElse resource.Length > 256 Then Return
                Dim selection As String = Nothing
                If root.TryGetProperty("selection", Nothing) Then selection = root.GetProperty("selection").GetString()
                Dim parameterValues As String = Nothing
                If root.TryGetProperty("parameters", Nothing) Then parameterValues = root.GetProperty("parameters").GetString()
                Dim gpu = If(root.TryGetProperty("gpu", Nothing), root.GetProperty("gpu").GetRawText(), "{}")
                LoadTask = LoadSceneAsync(resource, selection, parameterValues, gpu)
            End Using
        Catch ex As JsonException
        Catch ex As InvalidOperationException
        Catch ex As KeyNotFoundException
        End Try
    End Sub

    Private Async Function SaveAsync() As Task
        Dim failure As String = Nothing
        Try
            Await Backend.CallAsync("model.savePreview", New With {
                .packageId = PackageId, .selection = Selection, .parameters = ParameterValues,
                .path = PackagePath, .lastWrite = SourceStamp(1)
            })
        Catch ex As Exception
            failure = ex.Message
        End Try

        If failure Is Nothing Then RaiseEvent Saved()
        If IsClosed OrElse View Is Nothing Then Return
        If failure IsNot Nothing Then
            Await View.ExecuteScriptAsync("window.bemPreviewSaveError(" & JsonSerializer.Serialize(failure) & ")")
        Else
            Dim message = TrSource("设置已保存；游戏中的生效时机遵循当前热切换设置。")
            Await View.ExecuteScriptAsync("window.bemPreviewSaved(" & JsonSerializer.Serialize(message) & ")")
        End If
    End Function

    Private Async Function LoadSceneAsync(resource As String, selection As String,
                                          parameterValues As String, gpu As String) As Task
        Dim id = Guid.NewGuid().ToString("N")
        Dim destination = Path.Combine(Directory, "data", id)
        Dim failure As String = Nothing

        Using cancellation = CancellationTokenSource.CreateLinkedTokenSource(Lifetime.Token)
            cancellation.CancelAfter(LoadTimeout)
            Try
                Dim arguments As New Dictionary(Of String, Object) From {
                    {"packageId", PackageId},
                    {"outputDirectory", destination},
                    {"textureCache", Path.Combine(Directory, "texture-cache")},
                    {"resource", resource},
                    {"gpu", gpu}
                }
                If selection IsNot Nothing Then arguments("options") = selection
                If parameterValues IsNot Nothing Then arguments("parameters") = parameterValues
                Dim result = Await Backend.PreviewPackageAsync(arguments, cancellation.Token)
                If IsClosed OrElse View Is Nothing Then Return

                Dim localFiles = Await Task.Run(Function() New BemPreviewFiles(destination,
                    DesktopRpc.ValueText(result, "gameAssets")))
                If IsClosed OrElse View Is Nothing Then Return
                Dim resolved = DesktopRpc.ValueText(result, "packagePath")
                If Not String.IsNullOrWhiteSpace(resolved) Then PackagePath = resolved

                Dim source As New FileInfo(PackagePath)
                Dim stamp = {source.Length, source.LastWriteTimeUtc.Ticks}
                If SourceStamp IsNot Nothing AndAlso Not stamp.SequenceEqual(SourceStamp) Then
                    Throw New IOException(TrSource("源包已更新，请重新打开预览。"))
                End If
                ' 保存的是转换器实际加载的选项和参数，输入值可能为空或已被规范化。
                Me.Selection = DesktopRpc.ValueText(result, "selection")
                Me.ParameterValues = DesktopRpc.ValueText(result, "parameters")
                SourceStamp = stamp

                Dim expired = PreviousSceneId
                PreviousSceneId = SceneId
                PreviousSceneFiles = SceneFiles
                SceneId = id
                SceneFiles = localFiles
                If expired IsNot Nothing Then Await DeleteTemporaryDirectoryAsync(Path.Combine(Directory, "data", expired))
                Dim reuseScene = If(localFiles.CanReuseModel(PreviousSceneFiles), PreviousSceneId, "")
                If Not IsClosed Then Await View.ExecuteScriptAsync("window.bemPreviewLoad(" &
                    JsonSerializer.Serialize(id) & "," & JsonSerializer.Serialize(reuseScene) & ")")
            Catch ex As OperationCanceledException
                If IsClosed OrElse Lifetime.IsCancellationRequested Then Return
                failure = TrSource("预览读取超时，请重试。")
            Catch ex As Exception
                failure = ex.Message
            End Try
        End Using

        If failure Is Nothing OrElse IsClosed OrElse View Is Nothing Then Return
        Await DeleteTemporaryDirectoryAsync(destination)
        If Not IsClosed Then Await View.ExecuteScriptAsync("window.bemPreviewError(" & JsonSerializer.Serialize(failure) & ")")
    End Function
End Class

''' <summary>模型预览窗口：只包一层 <see cref="BemPreviewView"/>。</summary>
Friend Class BemPreviewWindow
    Inherits Window

    Private Shared ReadOnly Windows As New HashSet(Of BemPreviewWindow)()
    Private ReadOnly Preview As BemPreviewView

    Friend Shared Sub RefreshOpenThemes()
        For Each host In Windows.ToArray()
            PageTheme.Apply(host)
            host.Preview.RefreshTheme()
        Next
    End Sub

    Private Sub New(backend As DesktopRpc, packageId As String, packageName As String)
        PageTheme.Apply(Me)
        SetResourceReference(BackgroundProperty, "UiHistorySurface")
        Title = packageName & " · " & TrSource("模型预览")
        Width = Math.Min(1100, SystemParameters.WorkArea.Width * 0.94)
        Height = Math.Min(800, SystemParameters.WorkArea.Height * 0.94)
        MinWidth = 720
        MinHeight = 480
        WindowStartupLocation = WindowStartupLocation.CenterOwner
        Preview = New BemPreviewView(backend, packageId)
        Content = Preview
        AddHandler Me.Closed, Sub(sender, e)
            Preview.Dispose()
            Windows.Remove(Me)
        End Sub
    End Sub

    Public Shared Sub Open(backend As DesktopRpc, packageId As String, packageName As String,
                           Optional owner As Window = Nothing, Optional onSaved As Action = Nothing)
        Dim window As New BemPreviewWindow(backend, packageId, packageName)
        If owner IsNot Nothing Then window.Owner = owner
        If onSaved IsNot Nothing Then AddHandler window.Preview.Saved, Sub() onSaved()
        Windows.Add(window)
        window.Show()
    End Sub

    Public Shared Sub CloseAll()
        For Each window In Windows.ToArray()
            window.Close()
        Next
    End Sub
End Class
