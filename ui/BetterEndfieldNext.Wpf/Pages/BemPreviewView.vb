Imports System.Reflection
Imports System.Text.Json
Imports System.Text.Json.Nodes
Imports Microsoft.Web.WebView2.Core
Imports Microsoft.Web.WebView2.Wpf

''' <summary>
''' BEM 模型预览：本地 web 预览器（<c>resources/bem-preview/*</c>）+ <c>BetterEndfieldNext.BemCompose.exe preview</c>。
''' <para>
''' 与 WinUI3 版 <c>Views/BemPreviewWindow.cs</c> 的 <c>BemPreviewView</c> 行为一致，差别只在两处：
''' 一是子进程改由后端跑（<c>model.previewPackage</c>），二是保存走 <c>model.savePreview</c>，
''' 因为包元数据与 <c>BemPackageService</c> 都是 internal，客户端只能读 JSON。
''' </para>
''' <para>
''' 预览页面通过 <c>https://bem-preview.local/</c> 虚拟主机读临时目录里的场景数据，
''' 宿主只负责把目录准备好并执行脚本，页面自己 fetch。
''' </para>
''' </summary>
Friend Class BemPreviewView
    Inherits Grid
    Implements IDisposable

    Private Const HostName As String = "bem-preview.local"
    Private Shared ReadOnly PreviewAssets As String() = {
        "index.html", "renderer.js", "preview.js", "preview.css", "bcn.js", "decode-worker.js", "THIRD_PARTY.md"
    }
    Private Shared ReadOnly LoadTimeout As TimeSpan = TimeSpan.FromSeconds(25)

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
    Private LoadCancellation As CancellationTokenSource
    Private DraftLoadSuperseded As Boolean
    Private Started As Boolean
    Private IsClosed As Boolean
    Private Ready As Boolean
    Private SceneId As String
    Private DraftSource As String
    Private PackagePath As String
    Private PackageName As String
    Private Selection As String = ""
    Private ParameterValues As String = ""
    Private SourceStamp As Long()
    Private SaveDraft As Func(Of String, String, Task)
    Private DefaultSelection As String
    Private HighlightKeys As String() = Array.Empty(Of String)()
    Private Inspection As Boolean
    Private BodyEditDraws As String() = Array.Empty(Of String)()

    ''' <summary>组合窗口订阅：按住 Ctrl 点选可见三角形时回传（绘制段名, 三角形序号）。</summary>
    Public Event Saved()
    Public Event BodyTrianglePicked(draw As String, triangle As Integer)

    Public Sub New(backend As DesktopRpc, packageId As String, packageName As String)
        Me.Backend = backend
        Me.PackageId = packageId
        Me.PackageName = packageName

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
            Await LoadTask
        Catch ex As Exception
        End Try
        Try
            If System.IO.Directory.Exists(Directory) Then System.IO.Directory.Delete(Directory, True)
        Catch ex As IOException
        Catch ex As UnauthorizedAccessException
        End Try
        Lifetime.Dispose()
    End Sub

    Public Sub CancelDraftLoad()
        If SaveDraft IsNot Nothing AndAlso LoadCancellation IsNot Nothing Then
            DraftLoadSuperseded = True
            LoadCancellation.Cancel()
        End If
    End Sub

    ''' <summary>切换到组合草稿：<paramref name="save"/> 收到页面保存的选项，写回组合默认值。</summary>
    Public Async Function SetDraftAsync(file As String, save As Func(Of String, String, Task),
                                         Optional selection As String = "") As Task
        CancelDraftLoad()
        Await LoadTask
        If IsClosed Then Return

        Dim samePackage = String.Equals(DraftSource, file, StringComparison.Ordinal)
        PackagePath = file
        DraftSource = file
        SaveDraft = save
        DefaultSelection = selection
        SceneId = Nothing
        If Ready AndAlso Not IsClosed AndAlso View IsNot Nothing Then
            Await View.ExecuteScriptAsync(
                "window.bemPreviewCancelDraftLoad();window.bemPreviewRefreshDraft(" &
                If(samePackage, "true", "false") & ");")
        End If
    End Function

    Public Async Function HighlightSegmentAsync(id As String) As Task
        If Not IsClosed AndAlso Ready AndAlso View IsNot Nothing Then
            Await View.ExecuteScriptAsync("window.bemPreviewHighlightSegment(" & JsonSerializer.Serialize(id) & ")")
        End If
    End Function

    Public Async Function HighlightSegmentsAsync(ids As String(), inspection As Boolean) As Task
        HighlightKeys = If(ids, Array.Empty(Of String)())
        Inspection = inspection
        If Not IsClosed AndAlso Ready AndAlso View IsNot Nothing Then
            Await View.ExecuteScriptAsync(HighlightScript())
        End If
    End Function

    Public Async Function SetBodyEditAsync(draws As String()) As Task
        BodyEditDraws = If(draws, Array.Empty(Of String)())
        If Not IsClosed AndAlso Ready AndAlso View IsNot Nothing Then
            Await View.ExecuteScriptAsync(BodyEditScript())
        End If
    End Function

    Public Async Function ShowDraftErrorAsync(message As String) As Task
        If Not IsClosed AndAlso Ready AndAlso View IsNot Nothing Then
            Await View.ExecuteScriptAsync("window.bemPreviewError(" & JsonSerializer.Serialize(message) & ")")
        End If
    End Function

    Private Function HighlightScript() As String
        Return "window.bemPreviewHighlightSegments(" & JsonSerializer.Serialize(HighlightKeys) &
               "," & If(Inspection, "true", "false") & ");"
    End Function

    Private Function BodyEditScript() As String
        Return "window.bemPreviewBodyEdit(" & JsonSerializer.Serialize(BodyEditDraws) & ");"
    End Function

    Private Async Sub Initialize(sender As Object, e As RoutedEventArgs)
        If Started OrElse IsClosed Then Return
        Started = True
        Try
            System.IO.Directory.CreateDirectory(Directory)
            Dim currentAssembly As System.Reflection.Assembly = System.Reflection.Assembly.GetExecutingAssembly()
            For Each asset In PreviewAssets
                Using input = currentAssembly.GetManifestResourceStream("BetterEndfieldNext.BemPreview." & asset)
                    If input Is Nothing Then Throw New IOException(TrSource("缺少预览资源：") & asset)
                    Using output = File.Create(Path.Combine(Directory, asset))
                        input.CopyTo(output)
                    End Using
                End Using
            Next

            View = New WebView2()
            Grid.SetRow(View, 1)
            Children.Insert(0, View)

            Dim profile = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
                                       "BetterEndfieldNext", "BemPreviewWebView")
            Dim webViewEnvironment = Await CoreWebView2Environment.CreateAsync(Nothing, profile, Nothing)
            If IsClosed Then Return
            Await View.EnsureCoreWebView2Async(webViewEnvironment)
            If IsClosed Then Return

            Dim core = View.CoreWebView2
            core.SetVirtualHostNameToFolderMapping(HostName, Directory, CoreWebView2HostResourceAccessKind.DenyCors)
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
                Dim target As Uri = Nothing
                args.Cancel = Not Uri.TryCreate(args.Uri, UriKind.Absolute, target) OrElse
                              target.Scheme <> "https" OrElse target.Host <> HostName OrElse
                              target.AbsolutePath <> "/index.html"
            End Sub
            AddHandler core.ProcessFailed, Sub(processSender, args)
                If Not IsClosed Then
                    Status.Visibility = Visibility.Visible
                    Status.Text = TrSource("预览进程已退出，请关闭后重新打开。")
                End If
            End Sub
            AddHandler core.WebMessageReceived, AddressOf MessageReceived
            AddHandler core.NavigationCompleted, Sub(completedSender, args)
                If IsClosed Then Return
                Ready = args.IsSuccess
                Status.Visibility = If(args.IsSuccess, Visibility.Collapsed, Visibility.Visible)
                If Not args.IsSuccess Then Status.Text = TrSource("预览页面加载失败：") & args.WebErrorStatus.ToString()
            End Sub

            View.Source = New Uri("https://" & HostName & "/index.html?lang=" & If(IsEnglish, "en", "zh") &
                                  "&theme=" & If(PageTheme.Current = "Default", "wpf", PageTheme.Current.ToLowerInvariant()) &
                                  If(SaveDraft Is Nothing, "", "&mode=composition"))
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
        Dim source As Uri = Nothing
        If Not Uri.TryCreate(args.Source, UriKind.Absolute, source) Then Return
        If source.Scheme <> "https" OrElse source.Host <> HostName OrElse source.AbsolutePath <> "/index.html" Then Return

        Try
            Using document = JsonDocument.Parse(args.WebMessageAsJson)
                Dim root = document.RootElement
                If Not LoadTask.IsCompleted OrElse args.WebMessageAsJson.Length > 131072 Then Return
                Dim messageType = root.GetProperty("type").GetString()

                If messageType = "bodyPick" Then
                    If SaveDraft IsNot Nothing AndAlso Not Inspection AndAlso SceneId IsNot Nothing AndAlso
                       root.GetProperty("id").GetString() = SceneId AndAlso
                       root.TryGetProperty("bodyDraw", Nothing) AndAlso
                       root.GetProperty("bodyDraw").GetString() IsNot Nothing AndAlso
                       BodyEditDraws.Contains(root.GetProperty("bodyDraw").GetString()) AndAlso
                       root.TryGetProperty("triangle", Nothing) AndAlso
                       root.GetProperty("triangle").TryGetInt32(0) AndAlso
                       root.GetProperty("triangle").GetInt32() >= 0 Then
                        RaiseEvent BodyTrianglePicked(root.GetProperty("bodyDraw").GetString(),
                                                      root.GetProperty("triangle").GetInt32())
                    End If
                    Return
                End If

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
            If SaveDraft IsNot Nothing Then
                Await SaveDraft(Selection, ParameterValues)
            Else
                Await Backend.CallAsync("model.savePreview", New With {
                    .packageId = PackageId, .selection = Selection, .parameters = ParameterValues,
                    .path = PackagePath, .lastWrite = SourceStamp(1)
                })
            End If
        Catch ex As Exception
            failure = ex.Message
        End Try

        If failure Is Nothing AndAlso SaveDraft Is Nothing Then RaiseEvent Saved()
        If IsClosed OrElse View Is Nothing Then Return
        If failure IsNot Nothing Then
            Await View.ExecuteScriptAsync("window.bemPreviewSaveError(" & JsonSerializer.Serialize(failure) & ")")
        Else
            Dim message = If(SaveDraft IsNot Nothing,
                             TrSource("已应用到组合默认值；生成组合包后生效。"),
                             TrSource("设置已保存；游戏中的生效时机遵循当前热切换设置。"))
            Await View.ExecuteScriptAsync("window.bemPreviewSaved(" & JsonSerializer.Serialize(message) & ")")
        End If
    End Function

    Private Async Function LoadSceneAsync(resource As String, selection As String,
                                          parameterValues As String, gpu As String) As Task
        Dim id = Guid.NewGuid().ToString("N")
        Dim destination = Path.Combine(Directory, "data", id)
        Dim timeoutMessage As String = Nothing
        Dim failure As String = Nothing

        Using cancellation = CancellationTokenSource.CreateLinkedTokenSource(Lifetime.Token)
            DraftLoadSuperseded = False
            LoadCancellation = cancellation
            cancellation.CancelAfter(LoadTimeout)
            Dim token = cancellation.Token
            Try
                '页面给的 gpu 能力里补上客户端才知道的两项；原生资源目录由后端补。
                Dim capabilities = JsonNode.Parse(gpu).AsObject()
                capabilities("textureCache") = Path.Combine(Directory, "texture-cache")
                capabilities("compositionDraft") = SaveDraft IsNot Nothing

                Dim arguments As New Dictionary(Of String, Object) From {
                    {"outputDirectory", destination},
                    {"resource", resource},
                    {"gpu", capabilities.ToJsonString()}
                }
                If Not String.IsNullOrWhiteSpace(PackageId) Then
                    arguments("packageId") = PackageId
                Else
                    arguments("path") = PackagePath
                End If
                If selection IsNot Nothing Then arguments("options") = selection
                If parameterValues IsNot Nothing Then arguments("parameters") = parameterValues
                '草稿模式下页面可能不带 selection：沿用组合器算出来的默认选项。
                If selection Is Nothing AndAlso SaveDraft IsNot Nothing AndAlso DefaultSelection IsNot Nothing Then
                    arguments("options") = DefaultSelection
                End If

                Dim result = Await Backend.CallAsync("model.previewPackage", arguments).WaitAsync(token)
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

                Dim previous = SceneId
                SceneId = id
                Await View.ExecuteScriptAsync(BodyEditScript() & HighlightScript() &
                                              "window.bemPreviewLoad(" & JsonSerializer.Serialize(id) & ")")
                If previous IsNot Nothing Then
                    For Each folder In System.IO.Directory.GetDirectories(Path.Combine(Directory, "data"))
                        Dim folderName = Path.GetFileName(folder)
                        If folderName <> id AndAlso folderName <> previous Then
                            Try
                                System.IO.Directory.Delete(folder, True)
                            Catch deleteError As IOException
                            Catch deleteError As UnauthorizedAccessException
                            End Try
                        End If
                    Next
                End If
            Catch ex As OperationCanceledException
                If Not IsClosed AndAlso Not Lifetime.IsCancellationRequested AndAlso
                   cancellation.IsCancellationRequested AndAlso Not DraftLoadSuperseded Then
                    timeoutMessage = TrSource("预览读取超时，请减少绘制段或更换来源后重试。")
                End If
            Catch ex As Exception
                failure = ex.Message
                Try
                    If System.IO.Directory.Exists(destination) Then System.IO.Directory.Delete(destination, True)
                Catch deleteError As IOException
                Catch deleteError As UnauthorizedAccessException
                End Try
            Finally
                LoadCancellation = Nothing
            End Try
        End Using

        'VB 不允许在 Catch / Finally 里 Await，页面通知统一放到外面发。
        If IsClosed OrElse View Is Nothing Then Return
        If timeoutMessage IsNot Nothing Then
            Await ShowDraftErrorAsync(timeoutMessage)
        ElseIf failure IsNot Nothing Then
            Await View.ExecuteScriptAsync("window.bemPreviewError(" & JsonSerializer.Serialize(failure) & ")")
        End If
    End Function
End Class

''' <summary>模型预览窗口：只包一层 <see cref="BemPreviewView"/>。</summary>
Friend Class BemPreviewWindow
    Inherits Window

    Private Shared ReadOnly Windows As New HashSet(Of BemPreviewWindow)()
    Private ReadOnly Preview As BemPreviewView

    Private Sub New(backend As DesktopRpc, packageId As String, packageName As String)
        PageTheme.Apply(Me)
        SetResourceReference(BackgroundProperty, "UiHistorySurface")
        Title = packageName & " · " & TrSource("模型预览")
        Width = Math.Min(1100, SystemParameters.WorkArea.Width * 0.94)
        Height = Math.Min(800, SystemParameters.WorkArea.Height * 0.94)
        MinWidth = 720
        MinHeight = 480
        WindowStartupLocation = WindowStartupLocation.CenterOwner
        Preview = New BemPreviewView(backend, packageId, packageName)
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
