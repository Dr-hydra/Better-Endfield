Partial Public Class FormMain
    Private Intro As Storyboard

    Friend Async Sub PlayStartup(preview As Boolean)
        EndStartup()
        Dim enabled = preview OrElse (Settings.Get(Of Boolean)("UiStartupAnimation") AndAlso SystemParameters.ClientAreaAnimation)
        Dim theme = PageTheme.ActiveResources
        If enabled AndAlso theme IsNot Nothing AndAlso theme.Contains("UiStartup") Then
            PanBack.RenderTransform = Nothing
            Dim scene As FrameworkElement = Nothing
            Try
                scene = DirectCast(DirectCast(theme("UiStartup"), DataTemplate).LoadContent(), FrameworkElement)
                StartupLayer.Content = scene
                StartupLayer.Visibility = Visibility.Visible
                If TypeOf scene Is BaStartupView Then
                    Await DirectCast(scene, BaStartupView).PlayAsync()
                    If StartupLayer.Content Is scene Then EndStartup()
                    Return
                End If
                Dim sequence = DirectCast(scene.Resources("Intro"), Storyboard).Clone()
                AddHandler sequence.Completed, Sub()
                                                   If Intro Is sequence Then EndStartup()
                                               End Sub
                Intro = sequence
                sequence.Begin(scene, True)
                Return
            Catch ex As OperationCanceledException When StartupLayer.Content IsNot scene
                Return
            Catch ex As Exception
                Logger.Warn(ex, "启动动画加载失败")
                If StartupLayer.Content Is scene Then EndStartup()
                Return
            End Try
        End If

        If Not enabled OrElse preview Then
            PanBack.RenderTransform = Nothing
            Return
        End If
        ' 原版保留窗口倾斜滑入。
        Dim targetOpacity = Opacity
        Opacity = 0
        AniStart({
            AaOpacity(Me, targetOpacity, 250, 100),
            AaDouble(Sub(i) TransformPos.Y += i, -TransformPos.Y, 600, 100, New AniEaseOutBack(AniEasePower.Weak)),
            AaDouble(Sub(i) TransformRotate.Angle += i, -TransformRotate.Angle, 500, 100, New AniEaseOutBack(AniEasePower.Weak)),
            AaCode(Sub() PanBack.RenderTransform = Nothing, , True)
        }, "Form Show")
    End Sub

    Private Sub SkipStartup(sender As Object, e As MouseButtonEventArgs)
        e.Handled = True
        EndStartup()
    End Sub

    Private Sub StartupKey(sender As Object, e As KeyEventArgs) Handles Me.PreviewKeyDown
        If StartupLayer.Content Is Nothing OrElse e.Key = Key.System Then Return
        e.Handled = True
        If e.Key = Key.Escape OrElse e.Key = Key.Enter OrElse e.Key = Key.Space Then EndStartup()
    End Sub

    Private Sub EndStartup() Handles Me.Closed
        Dim scene = TryCast(StartupLayer.Content, FrameworkElement)
        If scene Is Nothing Then Return
        StartupLayer.Visibility = Visibility.Collapsed
        StartupLayer.Content = Nothing
        Intro?.Remove(scene)
        Intro = Nothing
        TryCast(scene, BaStartupView)?.StopPlayback()
    End Sub
End Class
