Imports System.Windows.Threading
Imports Microsoft.Web.WebView2.Core
Imports Microsoft.Web.WebView2.Wpf

' The embedded page is the only trusted sender. Model content runs in the same
' sandboxed child frame as on Android; the host owns the model and its stamp.
Friend NotInheritable Class BemAuthorView
    Inherits Grid
    Implements IDisposable

    Private Const Headers As String = "Cache-Control: no-store" & vbCrLf & "X-Content-Type-Options: nosniff" & vbCrLf
    Private ReadOnly Backend As DesktopRpc
    Private ModelId As String
    Private Stamp As String
    Private Lang As String
    Private Theme As String
    Private ReadOnly Requests As New SemaphoreSlim(1)
    Private ReadOnly Deadline As New DispatcherTimer()
    Private ReadOnly Idle As New DispatcherTimer With {.Interval = TimeSpan.FromSeconds(30)}
    Private ReadOnly Status As New TextBlock With {
        .Text = TrSource("正在打开作者页面…"),
        .HorizontalAlignment = HorizontalAlignment.Center,
        .VerticalAlignment = VerticalAlignment.Center
    }
    Private Files As BemAuthorFiles
    Private Browser As WebView2CompositionControl
    Private PanelReady As Boolean
    Private FrameReady As Boolean
    Private FrameRequested As Boolean
    Private Inactive As Boolean = True
    Private Pending As Integer

    Friend Event Unavailable()

    Friend Sub New(backend As DesktopRpc)
        Me.Backend = backend
        Status.SetResourceReference(TextBlock.ForegroundProperty, "UiSecondaryForeground")
        Children.Add(Status)
        AddHandler Loaded, AddressOf Initialize
        AddHandler Deadline.Tick, AddressOf Fallback
        AddHandler Idle.Tick, AddressOf ReleaseBrowser
        AddHandler Dispatcher.ShutdownStarted, AddressOf Shutdown
    End Sub

    Friend Sub Bind(card As BemModelCard)
        Dim identity = DesktopRpc.ValueText(card.Package, "authorStamp")
        Dim language = If(IsEnglish, "en", "zh")
        Dim skin = PageTheme.Current.ToLowerInvariant()
        If Not Inactive AndAlso card.Id = ModelId AndAlso Stamp = identity AndAlso
           Lang = language AndAlso Theme = skin Then
            If PanelReady Then RefreshState()
            Return
        End If
        If Not Inactive Then Suspend()
        Idle.Stop()
        ModelId = card.Id
        Stamp = identity
        Lang = language
        Theme = skin
        Inactive = False
        Status.Visibility = Visibility.Visible
        FrameRequested = False
        FrameReady = False
        Try
            Files = New BemAuthorFiles(DesktopRpc.ValueText(card.Package, "assetDirectory"), Lang, Theme)
            Deadline.Interval = TimeSpan.FromSeconds(If(PanelReady, 5, 12))
            Deadline.Start()
            If PanelReady Then
                RefreshState()
            ElseIf IsLoaded Then
                Initialize()
            End If
        Catch ex As Exception
            Fallback()
        End Try
    End Sub

    Private Async Sub Initialize()
        If Browser IsNot Nothing OrElse Inactive Then Return
        Dim control As WebView2CompositionControl = Nothing
        Try
            control = New WebView2CompositionControl With {.AllowExternalDrop = False}
            Browser = control
            Children.Insert(0, control)
            Dim root = If(Environment.GetEnvironmentVariable("BE_HUD_SETTINGS_ROOT"),
                          Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "BetterEndfieldNext"))
            Dim env = Await CoreWebView2Environment.CreateAsync(Nothing, Path.Combine(root, "BemAuthorWebView"))
            If Browser IsNot control Then Return
            Dim options = env.CreateCoreWebView2ControllerOptions()
            options.IsInPrivateModeEnabled = True
            Await control.EnsureCoreWebView2Async(env, options)
            If Browser IsNot control Then Return
            Dim core = control.CoreWebView2
            With core.Settings
                .AreDevToolsEnabled = False
                .AreDefaultContextMenusEnabled = False
                .AreDefaultScriptDialogsEnabled = False
                .AreHostObjectsAllowed = False
                .AreBrowserAcceleratorKeysEnabled = False
                .IsGeneralAutofillEnabled = False
                .IsPasswordAutosaveEnabled = False
                .IsStatusBarEnabled = False
                .IsBuiltInErrorPageEnabled = False
            End With
            ' The older overload misses resources requested by out-of-process frames.
            core.AddWebResourceRequestedFilter("*", CoreWebView2WebResourceContext.All,
                                                CoreWebView2WebResourceRequestSourceKinds.All)
            AddHandler core.WebResourceRequested, AddressOf Serve
            AddHandler core.PermissionRequested, Sub(sender, args) args.State = CoreWebView2PermissionState.Deny
            AddHandler core.NewWindowRequested, Sub(sender, args) args.Handled = True
            AddHandler core.DownloadStarting, Sub(sender, args) args.Cancel = True
            AddHandler core.LaunchingExternalUriScheme, Sub(sender, args) args.Cancel = True
            AddHandler core.NavigationStarting, Sub(sender, args)
                args.Cancel = Inactive OrElse PanelReady OrElse args.Uri <> BemAuthorFiles.ManagerUrl
            End Sub
            AddHandler core.FrameNavigationStarting, Sub(sender, args)
                args.Cancel = Browser IsNot control OrElse Inactive OrElse FrameRequested OrElse
                              args.Uri <> Files.BaseUrl & "index.html"
                If Not args.Cancel Then FrameRequested = True
            End Sub
            AddHandler core.NavigationCompleted, Sub(sender, args)
                If Browser Is control AndAlso Not args.IsSuccess AndAlso Not PanelReady Then Fallback()
            End Sub
            AddHandler core.ProcessFailed, Sub()
                If Browser Is control Then Fallback()
            End Sub
            AddHandler core.WebMessageReceived, AddressOf Receive
            core.Navigate(BemAuthorFiles.ManagerUrl)
        Catch ex As Exception
            If Browser Is control Then
                Logger.Warn(ex, "BEM author page")
                Fallback()
            End If
        End Try
    End Sub

    Private Async Sub Serve(sender As CoreWebView2, args As CoreWebView2WebResourceRequestedEventArgs)
        Dim url = args.Request.Uri
        Dim env = sender.Environment
        args.Response = env.CreateWebResourceResponse(Nothing, 404, "Not Found", Headers)
        If Inactive OrElse Browser?.CoreWebView2 IsNot sender OrElse args.Request.Method <> "GET" Then Return
        Dim session = Files
        If url <> BemAuthorFiles.ManagerUrl AndAlso Not url.StartsWith(session.BaseUrl, StringComparison.Ordinal) Then Return
        Try
            Using deferral = args.GetDeferral()
                Dim response = Await Task.Run(Function() session.Open(url))
                If response.Data Is Nothing Then Return
                If Inactive OrElse Files IsNot session Then
                    response.Data.Dispose()
                Else
                    args.Response = env.CreateWebResourceResponse(response.Data, 200, "OK", Headers & response.Headers)
                End If
            End Using
        Catch ex As Exception
            ' A pending deferral can complete after the controller was released.
            If Files Is session AndAlso (url = BemAuthorFiles.ManagerUrl OrElse url = session.BaseUrl & "index.html") Then Fallback()
        End Try
    End Sub

    Private Async Sub Receive(sender As CoreWebView2, args As CoreWebView2WebMessageReceivedEventArgs)
        If Inactive OrElse Browser?.CoreWebView2 IsNot sender OrElse args.Source <> BemAuthorFiles.ManagerUrl OrElse Not IsVisible Then Return
        Try
            Dim raw = args.WebMessageAsJson
            If raw.Length > 65536 Then Return
            Using document = JsonDocument.Parse(raw)
                Dim msg = document.RootElement
                Dim command = DesktopRpc.ValueText(msg, "cmd")
                If command = "ready" AndAlso Not PanelReady Then
                    PanelReady = True
                    Deadline.Interval = TimeSpan.FromSeconds(5)
                    Await UpdateAsync()
                    Return
                End If
                If Not PanelReady OrElse DesktopRpc.ValueText(msg, "base") <> Files.BaseUrl Then Return
                Select Case command
                    Case "standard"
                        Fallback()
                    Case "loaded"
                        FrameReady = True
                        Deadline.Stop()
                        Status.Visibility = Visibility.Collapsed
                    Case "sdk"
                        Dim seq As Long
                        Dim seqField = DesktopRpc.Field(msg, "seq")
                        If Not FrameReady OrElse seqField.ValueKind <> JsonValueKind.Number OrElse
                           Not seqField.TryGetInt64(seq) OrElse seq < 1 OrElse seq > 9007199254740991L Then Return
                        Dim method = DesktopRpc.ValueText(msg, "method")
                        Dim patch = DesktopRpc.Field(msg, "args")
                        If method <> "apply" AndAlso method <> "reset" Then
                            Reply(seq, "Unknown driver")
                        ElseIf patch.ValueKind <> JsonValueKind.Object Then
                            Reply(seq, "Invalid request")
                        ElseIf Pending >= 17 Then
                            Reply(seq, "Busy")
                        Else
                            Await UpdateAsync(seq, method, patch)
                        End If
                End Select
            End Using
        Catch ex As Exception
            Fallback()
        End Try
    End Sub

    Private Async Sub RefreshState()
        If Inactive OrElse Not PanelReady Then Return
        Await UpdateAsync()
    End Sub

    Private Async Function UpdateAsync(Optional seq As Long = 0, Optional method As String = "",
                                       Optional patch As JsonElement = Nothing) As Task
        Dim session = Files
        Pending += 1
        Await Requests.WaitAsync()
        Try
            If Inactive OrElse Files IsNot session Then Return
            Dim result As JsonElement
            If seq = 0 Then
                result = Await Backend.CallAsync("model.authorState", New With {
                    .id = ModelId, .stamp = Stamp, .lang = Lang})
            Else
                result = Await Backend.CallAsync("model.authorApply", New With {
                    .id = ModelId, .stamp = Stamp, .lang = Lang, .operation = method, .args = patch})
            End If
            If Inactive OrElse Files IsNot session Then Return
            Dim snapshot = DesktopRpc.Field(result, "snapshot")
            If snapshot.ValueKind <> JsonValueKind.Object Then
                Fallback()
                Return
            End If
            Browser.CoreWebView2.PostWebMessageAsJson(JsonSerializer.Serialize(
                New With {.type = "state", .base = Files.BaseUrl, .snapshot = snapshot}))
            If seq <> 0 Then Reply(seq, Nothing)
        Catch ex As Exception
            If Inactive OrElse Files IsNot session Then Return
            If seq = 0 Then
                Fallback()
            Else
                ' Do not expose RPC errors or filesystem paths to the author page.
                Reply(seq, "Invalid selection or save failed")
            End If
        Finally
            Requests.Release()
            Pending -= 1
        End Try
    End Function

    Private Sub Reply(seq As Long, message As String)
        Browser.CoreWebView2.PostWebMessageAsJson(JsonSerializer.Serialize(
            New With {.type = "reply", .base = Files.BaseUrl, .seq = seq, .error = message}))
    End Sub

    Private Sub Fallback()
        If Inactive Then Return
        Inactive = True
        Deadline.Stop()
        ' Do not tear down the controller inside a WebView2 callback.
        Dim session = Files
        Dispatcher.BeginInvoke(New Action(Sub()
            If Files IsNot session Then Return
            ReleaseBrowser()
            RaiseEvent Unavailable()
        End Sub))
    End Sub

    ' The untrusted document is always torn down. Keep only the empty,
    ' trusted shell briefly so fast switches do not wait for Edge to shut down.
    Friend Sub Suspend()
        Inactive = True
        Deadline.Stop()
        Try
            If PanelReady AndAlso Files IsNot Nothing Then
                Browser.CoreWebView2.PostWebMessageAsJson(JsonSerializer.Serialize(
                    New With {.type = "suspend", .base = Files.BaseUrl}))
                Idle.Start()
            Else
                ReleaseBrowser()
            End If
        Catch ex As Exception
            ReleaseBrowser()
        End Try
        Files = Nothing
    End Sub

    Private Sub ReleaseBrowser()
        Idle.Stop()
        PanelReady = False
        If Browser Is Nothing Then Return
        Dim control = Browser
        Browser = Nothing
        Children.Remove(control)
        control.Dispose()
    End Sub

    Private Sub Shutdown(sender As Object, args As EventArgs)
        Dispose()
    End Sub

    Public Sub Dispose() Implements IDisposable.Dispose
        RemoveHandler Dispatcher.ShutdownStarted, AddressOf Shutdown
        Inactive = True
        Deadline.Stop()
        ReleaseBrowser()
    End Sub
End Class
