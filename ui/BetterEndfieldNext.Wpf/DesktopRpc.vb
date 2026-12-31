Imports System.Windows.Media.Imaging
Imports System.Text.Json
Imports BetterEndfieldNext.Core.Rpc

Friend NotInheritable Class DesktopRpc
    Friend Shared ReadOnly JsonOptions As New JsonSerializerOptions(JsonSerializerDefaults.Web)
    Private ReadOnly Lifetime As New CancellationTokenSource()
    Private ReadOnly ConnectGate As New SemaphoreSlim(1)
    Private PipeName As String
    Private Client As NamedPipeRpcClient
    Friend Event ResourceProgress(kind As String, received As Long, total As Long)
    Private ReadOnly Icons As New Dictionary(Of String, Task(Of ImageSource))(StringComparer.OrdinalIgnoreCase)


    Friend ReadOnly Property Connected As Boolean
        Get
            Return Client IsNot Nothing AndAlso Client.IsConnected
        End Get
    End Property

    Friend ReadOnly Property Disconnected As Boolean
        Get
            Return Client IsNot Nothing AndAlso Not Client.IsConnected
        End Get
    End Property

    Friend ReadOnly Property Closing As Boolean
        Get
            Return Lifetime.IsCancellationRequested
        End Get
    End Property

    Friend Async Function ConnectAsync() As Task
        Await ConnectGate.WaitAsync(Lifetime.Token)
        Try
            If Connected Then Return
            If Client IsNot Nothing Then
                RemoveHandler Client.NotificationReceived, AddressOf OnNotification
                ReleaseConnection(Client)
                Client = Nothing
                InvalidateResources()
            End If
            Dim host = If(Environment.GetEnvironmentVariable("BE_RPC_HOST_PATH"),
                          Path.Combine(AppContext.BaseDirectory, "BetterEndfieldNext.Host.exe"))
            If File.Exists(host) Then
                ' 同一个窗口的主请求和后台更新共用端点，独立安装的管理器互不影响。
                PipeName = $"BetterEndfieldNext.Desktop.{Environment.ProcessId}"
                Dim start As New ProcessStartInfo(host, $"--desktop --pipe {PipeName} --parent-pid {Environment.ProcessId}") With {.CreateNoWindow = True}
                Dim rootFile = Path.Combine(AppContext.BaseDirectory, "preview-install-root.txt")
                If Not start.Environment.ContainsKey("BE_HUD_INSTALL_ROOT") AndAlso File.Exists(rootFile) Then
                    start.Environment("BE_HUD_INSTALL_ROOT") = File.ReadAllText(rootFile).Trim()
                End If
                Using startedHost = Process.Start(start)
                End Using
            Else
                PipeName = NamedPipeRpcClient.SharedPipeName()
            End If
            Dim connectedClient = Await NamedPipeRpcClient.ConnectAsync(PipeName, Lifetime.Token)
            If Closing Then
                ReleaseConnection(connectedClient)
                Lifetime.Token.ThrowIfCancellationRequested()
            End If
            Client = connectedClient
            AddHandler Client.NotificationReceived, AddressOf OnNotification
        Finally
            ConnectGate.Release()
        End Try
    End Function

    Private Sub InvalidateResources()
        Icons.Clear()
        BetterEndfieldNext.Core.Models.CharacterNameCatalog.Refresh()
    End Sub

    Private Sub OnNotification(notification As RpcNotification)
        If notification.Method = "event.resourcesChanged" Then
            Application.Current.Dispatcher.InvokeAsync(AddressOf InvalidateResources)
            Return
        End If
        If notification.Method = "event.launchWarning" Then
            Application.Current.Dispatcher.InvokeAsync(Sub() Hint(Tr("Launch.NoInjection"), HintType.Blue))
            Return
        End If
        If notification.Method <> "event.resourceProgress" OrElse Not notification.Params.HasValue Then Return
        Dim data = notification.Params.Value
        Dim kind = ValueText(data, "packageType")
        Dim received = Field(data, "received").GetInt64()
        Dim total = Field(data, "total").GetInt64()
        Application.Current.Dispatcher.InvokeAsync(Sub() RaiseEvent ResourceProgress(kind, received, total))
    End Sub

    Friend Async Function CallAsync(method As String, Optional arguments As Object = Nothing) As Task(Of JsonElement)
        Dim payload As JsonElement? = Nothing
        If arguments IsNot Nothing Then payload = JsonSerializer.SerializeToElement(arguments, JsonOptions)
        If Not Connected Then Await ConnectAsync()
        If RpcRequest.IsPreparation(method, payload) Then
            Dim worker = Await NamedPipeRpcClient.ConnectAsync(PipeName, Lifetime.Token)
            Try
                Return Await worker.CallAsync(method, payload, Lifetime.Token)
            Finally
                ReleaseConnection(worker)
            End Try
        End If
        Dim connection = Client
        Try
            Return Await connection.CallAsync(method, payload, Lifetime.Token)
        Catch ex As Exception When Not Closing AndAlso Not connection.IsConnected AndAlso
            (TypeOf ex Is IOException OrElse TypeOf ex Is OperationCanceledException OrElse TypeOf ex Is ObjectDisposedException)
            ' An interrupted mutation may already have committed. Replay only
            ' stateless reads, never launch, import, patch, or uninstall.
            Select Case method
                Case "system.ping", "system.getCapabilities", "app.bootstrap", "config.get", "config.getDefaults",
                     "actions.listPresets", "assets.getIcon", "resources.getStatus", "game.getStatus", "mmd.list",
                     "deployment.getStatus", "combat.list", "combat.get", "combat.analyze", "gacha.webSnapshot"
                Case Else
                    Throw
            End Select
        End Try
        Await ConnectAsync()
        Return Await Client.CallAsync(method, payload, Lifetime.Token)
    End Function

    ' 每次预览独占管道，让冷读不会阻塞其他窗口。关闭连接也会取消后端的读取。
    Friend Async Function PreviewPackageAsync(arguments As Object, token As CancellationToken) As Task(Of JsonElement)
        Using request = CancellationTokenSource.CreateLinkedTokenSource(token, Lifetime.Token)
            Dim connection = Await NamedPipeRpcClient.ConnectAsync(PipeName, request.Token)
            Try
                Return Await connection.CallAsync("model.previewPackage",
                    JsonSerializer.SerializeToElement(arguments, JsonOptions), request.Token)
            Finally
                ReleaseConnection(connection)
            End Try
        End Using
    End Function

    Friend Async Function GetIconAsync(id As String) As Task(Of ImageSource)
        If String.IsNullOrWhiteSpace(id) OrElse Not (id.StartsWith("chr_", StringComparison.OrdinalIgnoreCase) OrElse
            id.StartsWith("wpn_", StringComparison.OrdinalIgnoreCase)) Then Return Nothing
        Dim cached As Task(Of ImageSource) = Nothing
        If Not Icons.TryGetValue(id, cached) Then
            cached = LoadIconAsync(id)
            Icons(id) = cached
        End If
        Dim result = Await cached
        If result Is Nothing Then
            Dim current As Task(Of ImageSource) = Nothing
            If Icons.TryGetValue(id, current) AndAlso current Is cached Then Icons.Remove(id)
        End If
        Return result
    End Function

    Private Async Function LoadIconAsync(id As String) As Task(Of ImageSource)
        Try
            Dim result = Await CallAsync("assets.getIcon", New With {.id = id})
            Dim data = DesktopRpc.ValueText(result, "pngBase64")
            If String.IsNullOrWhiteSpace(data) Then Return Nothing
            Using stream As New MemoryStream(Convert.FromBase64String(data))
                Dim icon As New BitmapImage()
                icon.BeginInit()
                icon.CacheOption = BitmapCacheOption.OnLoad
                icon.DecodePixelWidth = 80
                icon.StreamSource = stream
                icon.EndInit()
                icon.Freeze()
                Return icon
            End Using
        Catch ex As Exception
            If Not Closing Then Trace.TraceWarning(ex.Message)
            Return Nothing
        End Try
    End Function

    Friend Function PatchAsync(key As String, value As Object) As Task(Of JsonElement)
        Return CallAsync("config.patch", New With {.key = key, .value = value})
    End Function

    ' 版本查询可能等待网络超时，单独连接以免阻塞主窗口保存配置。
    Friend Function CheckSoftwareAsync(refresh As Boolean) As Task(Of JsonElement)
        Return CallAsync("updates.check", New With {.refresh = refresh})
    End Function

    ''' <summary>
    ''' 执行一次后端操作；失败时弹出提示而不抛异常。
    ''' <para>
    ''' <paramref name="control"/> 只用于**提交期间临时禁用**该控件防重复点击，结束时无条件恢复成
    ''' <c>True</c>。所以**不要**把它传给会被 <c>SyncEnabledState</c> 之类逻辑管理可用性的控件
    ''' ——那样 <c>Finally</c> 会覆盖掉正确状态（父开关关掉时子控件本该保持禁用）。
    ''' 页面级可用性一律自己管。
    ''' </para>
    ''' </summary>
    Friend Async Function RunAsync(operation As Func(Of Task), Optional control As UIElement = Nothing) As Task
        If Closing OrElse (control IsNot Nothing AndAlso Not control.IsEnabled) Then Return
        If control IsNot Nothing Then control.IsEnabled = False
        Try
            Await operation()
        Catch ex As OperationCanceledException When Closing
        Catch ex As Exception
            Hint(ex.Message, HintType.Red)
        Finally
            If control IsNot Nothing Then control.IsEnabled = True
        End Try
    End Function

    Friend Sub Close()
        Lifetime.Cancel()
        Dim connectedClient = Client
        Client = Nothing
        If connectedClient IsNot Nothing Then
            RemoveHandler connectedClient.NotificationReceived, AddressOf OnNotification
            ReleaseConnection(connectedClient)
        End If
    End Sub

    Private Shared Sub ReleaseConnection(connection As NamedPipeRpcClient)
        connection.DisposeAsync().AsTask().ContinueWith(Sub(fault) Trace.TraceError(fault.Exception.ToString()),
                                                       TaskContinuationOptions.OnlyOnFaulted)
    End Sub

    Friend Shared Function IsAppearanceFile(path As String) As Boolean
        Dim extension = IO.Path.GetExtension(path)
        Return String.Equals(extension, ".bem", StringComparison.OrdinalIgnoreCase) OrElse
               String.Equals(extension, ".zip", StringComparison.OrdinalIgnoreCase)
    End Function

    Friend Shared Function Field(value As JsonElement, key As String) As JsonElement
        Dim result As JsonElement
        If value.ValueKind = JsonValueKind.Object Then value.TryGetProperty(key, result)
        Return result
    End Function

    Friend Shared Function ValueText(value As JsonElement, key As String) As String
        Return Field(value, key).ToString()
    End Function

    Friend Shared Function Items(value As JsonElement, Optional key As String = Nothing) As IEnumerable(Of JsonElement)
        If key IsNot Nothing Then value = Field(value, key)
        If value.ValueKind <> JsonValueKind.Array Then Return Array.Empty(Of JsonElement)()
        Return value.EnumerateArray().ToArray()
    End Function
End Class
