Imports System.Media
Imports SkiaSharp

' 两段什亭之匣转场使用原片的透明度和帧时长。播放时只保留当前合成帧。
Public NotInheritable Class BaStartupView
    Inherits Grid

    Private ReadOnly Lifetime As New CancellationTokenSource()
    Private Sound As SoundPlayer

    Private Shared Function ChooseClip() As String
        Dim choice = Settings.Get(Of String)("UiBaStartup")
        If choice = "Arona" OrElse choice = "Plana" Then Return choice
        Return If(System.Random.Shared.Next(2) = 0, "Arona", "Plana")
    End Function

    Friend Async Function PlayAsync() As Task
        Dim token = Lifetime.Token
        ' 先排版并显示底纹，首次启动的窗口布局不占用短片时长。
        Await System.Windows.Threading.Dispatcher.Yield(System.Windows.Threading.DispatcherPriority.Loaded)
        token.ThrowIfCancellationRequested()
        Dim prefix = "BetterEndfieldNext.Startup." & ChooseClip()
        Dim assembly = GetType(BaStartupView).Assembly
        Using stream = assembly.GetManifestResourceStream(prefix & ".webp"),
              codec = SKCodec.Create(stream)
            Dim info As New SKImageInfo(codec.Info.Width, codec.Info.Height, SKColorType.Bgra8888, SKAlphaType.Premul)
            Dim target As New WriteableBitmap(info.Width, info.Height, 96, 96, PixelFormats.Pbgra32, Nothing)
            Dim bounds As New Int32Rect(0, 0, info.Width, info.Height)
            Children.Add(New Border With {.Background = New ImageBrush(target) With {.Stretch = Stretch.UniformToFill}})
            Dim frames = codec.FrameInfo
            Using pixels As New SKBitmap(info)
                StartSound(assembly.GetManifestResourceStream(prefix & ".wav"))
                Dim clock = Stopwatch.StartNew()
                Dim due As Long = 0
                For index = 0 To frames.Length - 1
                    token.ThrowIfCancellationRequested()
                    Dim frame = frames(index)
                    Dim prior = If(frame.RequiredFrame < 0, -1, index - 1)
                    Dim options As New SKCodecOptions(index, prior)
                    ' 提前解下一帧，慢帧只追赶时钟，不积累音画延迟。
                    Dim result = Await Task.Run(Function() codec.GetPixels(info, pixels.GetPixels(), pixels.RowBytes, options), token)
                    If result <> SKCodecResult.Success Then Throw New InvalidDataException(result.ToString())
                    Dim delay = due - clock.ElapsedMilliseconds
                    If delay > 0 Then Await Task.Delay(CInt(delay), token)
                    token.ThrowIfCancellationRequested()
                    due += frame.Duration
                    ' 首次完整覆盖窗口后撤掉底纹，片尾透明区域自然露出当前页面。
                    If frame.AlphaType = SKAlphaType.Opaque Then Background = Brushes.Transparent
                    If clock.ElapsedMilliseconds < due Then
                        target.WritePixels(bounds, pixels.GetPixels(), pixels.ByteCount, pixels.RowBytes)
                    End If
                Next
                Dim remaining = due - clock.ElapsedMilliseconds
                If remaining > 0 Then Await Task.Delay(CInt(remaining), token)
            End Using
        End Using
    End Function

    Private Sub StartSound(stream As Stream)
        If stream Is Nothing Then Return
        Try
            Sound = New SoundPlayer(stream)
            Sound.Load()
            Sound.Play()
        Catch ex As Exception
            Logger.Warn(ex, "播放启动音效失败")
        End Try
    End Sub

    Friend Sub StopPlayback()
        Lifetime.Cancel()
        Lifetime.Dispose()
        If Sound Is Nothing Then Return
        Try
            Sound.Stop()
        Catch ex As Exception
            Logger.Warn(ex, "停止启动音效失败")
        Finally
            Sound.Stream?.Dispose()
            Sound.Dispose()
            Sound = Nothing
        End Try
    End Sub
End Class
