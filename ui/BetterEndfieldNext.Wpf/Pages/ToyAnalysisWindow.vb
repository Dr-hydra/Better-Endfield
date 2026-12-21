Imports System.Text
Imports System.Text.Json
Imports Microsoft.Web.WebView2.Core
Imports Microsoft.Web.WebView2.Wpf

''' <summary>
''' 进程内 WebView2 窗口：把战斗记录 / 寻访快照分片推给 B 站 Toy 页面解析。
''' <para>
''' 与 WinUI3 版 <c>Views/ToyAnalysisWindow.cs</c> 行为一致：链接里不带数据，页面加载完成后
''' 由页面发 <c>ready</c>，宿主再用 <c>PostWebMessageAsJson</c> 走 begin → chunk → end，
''' 每条等页面 ack（校验 id + step + index）。数据不进 URL，所以不受
''' <c>INTERNET_MAX_URL_LENGTH</c>（2,083）限制。
''' </para>
''' <para>
''' 注意这是 GUI 进程内的窗口，不能放到后端：WebView2 与页面握手都在客户端。
''' <c>CombatWebHandoff</c>（loopback + nonce）是另一套给系统浏览器用的设计，全仓从未接线。
''' </para>
''' </summary>
Public Class ToyAnalysisWindow
    Inherits Window

    Private Const Protocol As String = "better-endfield-desktop"
    Private Const MaxPayloadBytes As Integer = 64 * 1024 * 1024
    Private Const ChunkLength As Integer = 65536
    Private Shared ReadOnly AckTimeout As TimeSpan = TimeSpan.FromSeconds(20)
    Private Shared ReadOnly ConnectTimeout As TimeSpan = TimeSpan.FromSeconds(60)

    Private Shared ReadOnly Windows As New HashSet(Of ToyAnalysisWindow)()

    Private ReadOnly View As New WebView2()
    Private ReadOnly Status As New TextBlock With {
        .Margin = New Thickness(12),
        .TextWrapping = TextWrapping.Wrap
    }
    Private ReadOnly Lifetime As New CancellationTokenSource()
    Private ReadOnly Kind As String
    Private ReadOnly Payload As String
    Private ReadOnly Url As Uri

    Private Ack As TaskCompletionSource
    Private TransferId As String
    Private StepName As String
    Private ChunkIndex As Integer
    Private SendingFrame As CoreWebView2Frame
    Private IsClosed As Boolean
    Private Received As Boolean

    Public Sub New(baseUrl As String, kind As String, payload As String)
        If Encoding.UTF8.GetByteCount(payload) > MaxPayloadBytes Then
            Throw New InvalidDataException("记录超过 64 MiB")
        End If

        Kind = kind
        Payload = payload
        Url = New Uri(baseUrl & If(baseUrl.Contains("?"), "&", "?") & "mode=" & kind & "&desktop=1")

        Title = "Better Endfield Next · " & If(kind = "combat", "战斗数据解析", "寻访统计")
        Status.Text = "正在加载解析页面…"
        Width = 1280
        Height = 900
        MinWidth = 720
        MinHeight = 480
        WindowStartupLocation = WindowStartupLocation.CenterOwner

        Dim root As New Grid
        root.RowDefinitions.Add(New RowDefinition With {.Height = GridLength.Auto})
        root.RowDefinitions.Add(New RowDefinition With {.Height = New GridLength(1, GridUnitType.Star)})
        root.Children.Add(Status)
        Grid.SetRow(View, 1)
        root.Children.Add(View)
        Content = root

        AddHandler View.Loaded, AddressOf Initialize
        AddHandler Me.Closed, Sub(sender, e)
            IsClosed = True
            Lifetime.Cancel()
            If Ack IsNot Nothing Then Ack.TrySetCanceled()
            Try
                View.Dispose()
            Catch ex As Exception
                Logger.Warn(ex, "关闭分析窗口的 WebView2 失败")
            End Try
            Windows.Remove(Me)
        End Sub
    End Sub

    Public Shared Sub Open(baseUrl As String, kind As String, payload As String, Optional owner As Window = Nothing)
        Dim window As New ToyAnalysisWindow(baseUrl, kind, payload)
        If owner IsNot Nothing AndAlso Not ReferenceEquals(owner, window) Then window.Owner = owner
        Windows.Add(window)
        window.Show()
    End Sub

    Public Shared Sub CloseAll()
        For Each window In Windows.ToArray()
            window.Close()
        Next
    End Sub

    Private Async Sub Initialize(sender As Object, e As RoutedEventArgs)
        RemoveHandler View.Loaded, AddressOf Initialize
        Try
            '独立 profile：登录态与主界面的 WebView2 隔离，升级不会互相踢掉。
            Dim profile = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
                                       "BetterEndfieldNext", "WebViewProbe")
            Dim webViewEnvironment = Await CoreWebView2Environment.CreateAsync(Nothing, profile, Nothing)
            If IsClosed Then Return
            Await View.EnsureCoreWebView2Async(webViewEnvironment)
            If IsClosed Then Return

            AddHandler View.CoreWebView2.FrameCreated, Sub(frameSender, args) Attach(args.Frame)
            AddHandler View.CoreWebView2.NavigationCompleted, Sub(navSender, args)
                If Not args.IsSuccess AndAlso Not IsClosed Then
                    Status.Text = "页面加载失败，请检查网络后重新打开。"
                End If
            End Sub
            View.Source = Url

            Await Task.Delay(ConnectTimeout, Lifetime.Token)
            If Not IsClosed AndAlso Not Received AndAlso SendingFrame Is Nothing Then
                Status.Text = "页面尚未连接。请完成登录；若页面已打开，请确认 Toy 已更新至支持桌面直连的版本。"
            End If
        Catch ex As OperationCanceledException
        Catch ex As Exception
            If Not IsClosed Then
                Status.Text = "无法打开分析窗口，请确认已安装 Microsoft Edge WebView2 Runtime。"
                Logger.Warn(ex, "初始化分析窗口失败")
            End If
        End Try
    End Sub

    Private Sub Attach(frame As CoreWebView2Frame)
        AddHandler frame.NavigationStarting, Sub(sender, args)
            If SendingFrame Is frame AndAlso Ack IsNot Nothing Then
                Ack.TrySetException(New InvalidOperationException("navigation"))
            End If
        End Sub
        AddHandler frame.WebMessageReceived, Async Sub(sender, args)
            Await OnFrameMessageAsync(frame, args)
        End Sub
    End Sub

    Private Async Function OnFrameMessageAsync(frame As CoreWebView2Frame,
                                               args As CoreWebView2WebMessageReceivedEventArgs) As Task
        If IsClosed Then Return
        Dim source As Uri = Nothing
        If Not Uri.TryCreate(args.Source, UriKind.Absolute, source) Then Return
        '只认 Toy 应用 iframe：外层页面与第三方 frame 一律不接。
        If source.Scheme <> "https" OrElse source.Host <> "www.bilibilitoy.com" OrElse
           Not source.AbsolutePath.StartsWith("/toy/endfield/", StringComparison.Ordinal) Then Return

        Try
            Using document = JsonDocument.Parse(args.WebMessageAsJson)
                Dim message = document.RootElement
                If message.GetProperty("protocol").GetString() <> Protocol OrElse
                   message.GetProperty("version").GetInt32() <> 1 Then Return
                Dim type = message.GetProperty("type").GetString()

                If type = "ready" AndAlso SendingFrame Is Nothing Then
                    SendingFrame = frame
                    Try
                        Await SendAsync(frame)
                    Catch ex As Exception
                        If Not IsClosed Then
                            Status.Visibility = Visibility.Visible
                            Status.Text = "数据传入失败，请关闭此窗口后重试。"
                            Logger.Warn(ex, "向解析页面传入记录失败")
                        End If
                    Finally
                        SendingFrame = Nothing
                        Ack = Nothing
                    End Try
                ElseIf SendingFrame Is frame AndAlso type = "error" Then
                    If Ack IsNot Nothing Then Ack.TrySetException(New InvalidOperationException("receiver_error"))
                ElseIf SendingFrame Is frame AndAlso type = "ack" AndAlso
                       message.GetProperty("id").GetString() = TransferId AndAlso
                       message.GetProperty("step").GetString() = StepName AndAlso
                       (StepName <> "chunk" OrElse message.GetProperty("index").GetInt32() = ChunkIndex) Then
                    If Ack IsNot Nothing Then Ack.TrySetResult()
                End If
            End Using
        Catch ex As JsonException
        Catch ex As InvalidOperationException
        Catch ex As KeyNotFoundException
        End Try
    End Function

    Private Async Function PostAsync(frame As CoreWebView2Frame, phase As String, message As Object,
                                     Optional index As Integer = 0) As Task
        StepName = phase
        ChunkIndex = index
        Ack = New TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously)
        frame.PostWebMessageAsJson(JsonSerializer.Serialize(message))
        Await Ack.Task.WaitAsync(AckTimeout, Lifetime.Token)
    End Function

    Private Async Function SendAsync(frame As CoreWebView2Frame) As Task
        TransferId = Guid.NewGuid().ToString("N")
        Status.Visibility = Visibility.Visible
        Status.Text = "正在传入记录…"
        Await PostAsync(frame, "begin", New With {
            .protocol = Protocol, .version = 1, .id = TransferId, .type = "begin",
            .kind = Kind, .size = Encoding.UTF8.GetByteCount(Payload)
        })

        Dim index = 0
        Dim offset = 0
        While offset < Payload.Length
            Dim count = Math.Min(ChunkLength, Payload.Length - offset)
            '不要把代理对切成两半，否则页面侧 JSON 解析会失败。
            If offset + count < Payload.Length AndAlso Char.IsHighSurrogate(Payload(offset + count - 1)) Then
                count -= 1
            End If
            Await PostAsync(frame, "chunk", New With {
                .protocol = Protocol, .version = 1, .id = TransferId, .type = "chunk",
                .index = index, .text = Payload.Substring(offset, count)
            }, index)
            offset += count
            index += 1
        End While

        Await PostAsync(frame, "end", New With {
            .protocol = Protocol, .version = 1, .id = TransferId, .type = "end"
        })
        Received = True
        Status.Visibility = Visibility.Collapsed
    End Function
End Class
