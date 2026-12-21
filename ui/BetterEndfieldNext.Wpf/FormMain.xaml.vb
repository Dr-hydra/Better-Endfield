Imports System.Windows.Interop

Public Class FormMain

    Private IsSizeSaveable As Boolean = False

    Public PageLeft As MyPageLeft
    Public PageRight As MyPageRight
    Public Property Hidden As Boolean

    Public Sub New()
        ApplicationStartTick = GetTimeMs()
        FrmMain = Me
        ThemeCheckAll(False)
        ThemeRefresh(Settings.Get(Of Integer)("UiLauncherTheme"))

        InitializeComponent()
        Opacity = 0
        ShowPrimary(0)
    End Sub

    Private Sub FormMain_Loaded(sender As Object, e As RoutedEventArgs) Handles Me.Loaded
        Handle = New WindowInteropHelper(Me).Handle
        UpdateBackgroundAndTitleBar()
        BtnExtraBack.ShowCheck = AddressOf BtnExtraBack_ShowCheck

        Dim Resizer As New MyResizer(Me)
        Resizer.addResizerDown(ResizerB)
        Resizer.addResizerLeft(ResizerL)
        Resizer.addResizerLeftDown(ResizerLB)
        Resizer.addResizerLeftUp(ResizerLT)
        Resizer.addResizerRight(ResizerR)
        Resizer.addResizerRightDown(ResizerRB)
        Resizer.addResizerRightUp(ResizerRT)
        Resizer.addResizerUp(ResizerT)

        ThemeRefreshMain()
        BtnTitleSelect0.SetChecked(True, False, False)
        Height = Math.Max(Settings.Get(Of Integer)("WindowHeight"), MinHeight)
        Width = Math.Max(Settings.Get(Of Integer)("WindowWidth"), MinWidth)
        Top = (GetWPFSize(System.Windows.Forms.Screen.PrimaryScreen.WorkingArea.Height) - Height) / 2
        Left = (GetWPFSize(System.Windows.Forms.Screen.PrimaryScreen.WorkingArea.Width) - Width) / 2
        IsSizeSaveable = True
        ShowWindowToTop()

        AniStart({
            AaCode(Sub() AniControlEnabled = 0, 50),
            AaOpacity(Me, (Settings.Get(Of Integer)("UiLauncherTransparent") / 100.0) * 0.6 + 0.4, 250, 100),
            AaDouble(Sub(i) TransformPos.Y += i, -TransformPos.Y, 600, 100, New AniEaseOutBack(AniEasePower.Weak)),
            AaDouble(Sub(i) TransformRotate.Angle += i, -TransformRotate.Angle, 500, 100, New AniEaseOutBack(AniEasePower.Weak)),
            AaCode(Sub()
                       PanBack.RenderTransform = Nothing
                   End Sub, , True)
        }, "Form Show")

        '必须起动画线程：上面的 AniStart(组) 只是把动画放进 AniGroups 队列，
        '没有这个后台线程消费，入场动画（PanBack 的 -4° 旋转与 Y=60 位移归零）和所有控件的
        'hover / 勾选动画都不会执行 —— 窗口会停在歪着的初始态。OmniMix 原版就在这一行。
        AniStart()

    End Sub

    Public Shared Sub UpdateBackgroundAndTitleBar(value)
        If FrmMain Is Nothing OrElse Not FrmMain.IsLoaded Then Return
        FrmMain.UpdateBackgroundAndTitleBar()
    End Sub

    Public Sub UpdateBackgroundAndTitleBar()
        LoadBackgroundImage()
        UpdateWindowOpacity()
        UpdateControlOpacity()
    End Sub

    ''' <summary>当前已解码进 ImgBack 的图片来源键；路径没变就不重新解码。</summary>
    Private BackgroundKey As String = Nothing

    Public Sub LoadBackgroundImage()
        Dim opacityVal = Settings.Get(Of Integer)("UiBackgroundOpacity")

        If opacityVal <= 0 Then
            ImgBack.Visibility = Visibility.Collapsed
            ImgBack.Source = Nothing
            ImgBack.Effect = Nothing
            BackgroundKey = Nothing
            Return
        End If

        '只有来源变了才重新解码。拖滑条时本方法每帧都会被调到，
        '而 2048×1024 的图完整解码约 8 MB（CacheOption.OnLoad 会真的解到内存），
        '不缓存的话一秒能解二十来张——既卡顿又会吃爆内存。
        Dim path = Settings.Get(Of String)("UiBackgroundImagePath")
        Dim useCustom = Not String.IsNullOrWhiteSpace(path) AndAlso IO.File.Exists(path)
        Dim key = If(useCustom, path, "<default>")

        If key <> BackgroundKey Then
            Try
                Dim image As New BitmapImage()
                image.BeginInit()
                image.CacheOption = BitmapCacheOption.OnLoad
                If useCustom Then
                    image.UriSource = New Uri(path)
                Else
                    '内置默认背景图。webp 走 WIC 解码（Win10 1809+ / Win11 自带编解码器），
                    '与 WinUI3 的 BitmapImage 同一条链路，不需要转成 png/jpg。
                    image.UriSource = New Uri("pack://application:,,,/BetterEndfieldNext.Wpf;component/Images/Backgrounds/default.webp")
                End If
                image.EndInit()
                image.Freeze()
                ImgBack.Source = image
                BackgroundKey = key
            Catch ex As Exception
                Logger.Warn(ex, "加载背景图失败")
                ImgBack.Source = Nothing
                ImgBack.Visibility = Visibility.Collapsed
                ImgBack.Effect = Nothing
                BackgroundKey = Nothing
                Return
            End Try
        End If

        ImgBack.Visibility = Visibility.Visible
        ImgBack.Opacity = opacityVal / 100.0

        '清晰度（模糊半径的倒数）。模糊半径为 0 时直接摘掉 Effect，避免无谓的离屏渲染。
        Dim clarityVal = Settings.Get(Of Integer)("UiBackgroundClarity")
        Dim blurRadius = (100 - clarityVal) * 0.3
        If blurRadius > 0 Then
            Dim blur As New System.Windows.Media.Effects.BlurEffect()
            blur.Radius = blurRadius
            blur.KernelType = System.Windows.Media.Effects.KernelType.Gaussian
            ImgBack.Effect = blur
        Else
            ImgBack.Effect = Nothing
        End If
    End Sub

    Public Sub UpdateWindowOpacity()
        Dim transparentVal = Settings.Get(Of Integer)("UiLauncherTransparent")
        Me.Opacity = (transparentVal / 100.0) * 0.6 + 0.4
    End Sub

    ''' <summary>已应用的控件不透明度；值没变就不重写资源（替换全局画刷会让整棵视觉树重算）。</summary>
    Private AppliedControlOpacity As Integer = -1

    Public Sub UpdateControlOpacity()
        Try
            Dim opacityVal = Settings.Get(Of Integer)("UiControlOpacity")
            If opacityVal = AppliedControlOpacity Then Return
            AppliedControlOpacity = opacityVal
            Dim alphaVal As Byte = CByte((opacityVal / 100.0) * 255)

            ' Update sidebar background opacity
            Dim sidebarBrush = New SolidColorBrush(Color.FromArgb(alphaVal, 255, 255, 255))
            sidebarBrush.Freeze()
            Application.Current.Resources("ColorBrushBackgroundTransparentSidebar") = sidebarBrush

            ' Update card background opacity
            Dim cardBrush = New SolidColorBrush(Color.FromArgb(alphaVal, 255, 255, 255))
            cardBrush.Freeze()
            Application.Current.Resources("ColorBrushCardBackground") = cardBrush
        Catch ex As Exception
            Logger.Error(ex, "更新控件不透明度失败")
        End Try
    End Sub

    Private Sub BtnTitleClose_Click(sender As Object, e As EventArgs) Handles BtnTitleClose.Click
        Close()
    End Sub

    Private Sub BtnTitleMin_Click(sender As Object, e As EventArgs) Handles BtnTitleMin.Click
        WindowState = WindowState.Minimized
    End Sub

    Private Sub FormDragMove(sender As Object, e As MouseButtonEventArgs) Handles PanTitle.MouseLeftButtonDown, PanMsg.MouseLeftButtonDown
        If e.ClickCount >= 2 Then
            WindowState = If(WindowState = WindowState.Maximized, WindowState.Normal, WindowState.Maximized)
        ElseIf sender.IsMouseDirectlyOver Then
            DragMove()
        End If
    End Sub

    Private Sub FormMain_SizeChanged() Handles Me.SizeChanged, Me.Loaded
        If IsSizeSaveable Then
            Settings.Set("WindowHeight", CInt(Height))
            Settings.Set("WindowWidth", CInt(Width))
        End If
        RectForm.Rect = New Rect(0, 0, BorderForm.ActualWidth, BorderForm.ActualHeight)
        PanForm.Width = BorderForm.ActualWidth + 0.001
        PanForm.Height = BorderForm.ActualHeight + 0.001
        PanMain.Width = PanForm.Width
        PanMain.Height = Math.Max(0, PanForm.Height - PanTitle.ActualHeight)
        If WindowState = WindowState.Maximized Then WindowState = WindowState.Normal
    End Sub

    Private Sub PanMainLeft_SizeChanged(sender As Object, e As SizeChangedEventArgs) Handles PanMainLeft.SizeChanged
        If Not e.WidthChanged Then Return
        RectLeftBackground.Width = e.NewSize.Width
        RectLeftShadow.Opacity = If(e.NewSize.Width > 0, 1, 0)
    End Sub

    Public Sub ShowWindowToTop()
        Visibility = Visibility.Visible
        ShowInTaskbar = True
        WindowState = WindowState.Normal
        Topmost = True
        Topmost = False
        Activate()
        Focus()
    End Sub

    Public Sub BackToTop() Handles BtnExtraBack.Click
        Dim scroll = TryCast(PageRight?.FindName(PageRight.PanScroll), MyScrollViewer)
        If scroll IsNot Nothing Then scroll.PerformVerticalOffsetDelta(-scroll.VerticalOffset)
    End Sub

    Private Function BtnExtraBack_ShowCheck() As Boolean
        Dim scroll = TryCast(PageRight?.FindName(PageRight.PanScroll), MyScrollViewer)
        Return scroll IsNot Nothing AndAlso scroll.Visibility = Visibility.Visible AndAlso scroll.VerticalOffset > Height + If(BtnExtraBack.Show, 0, 700)
    End Function

    ''' <summary>
    ''' 拖动跟随鼠标。**挂在 MouseMove 上**（对齐 OmniMix）：鼠标移动才更新，跟手且高频；
    ''' 早先接在 50ms 主时钟上只有 20Hz，滑条明显发涩。
    ''' </summary>
    Public Sub DragDoing() Handles PanBack.MouseMove
        If DragControl Is Nothing Then Return
        If System.Windows.Input.Mouse.LeftButton = MouseButtonState.Pressed Then
            DragControl.DragDoing()
        Else
            DragStop()
        End If
    End Sub

    ''' <summary>拖动结束：让控件收尾（弹窗关闭、圆点复位），并清掉拖动目标。</summary>
    Public Sub DragStop()
        RunInUi(Sub()
                    If DragControl Is Nothing Then Return
                    Dim target = DragControl
                    DragControl = Nothing
                    target.DragStop()
                End Sub)
    End Sub

    ''' <summary>主时钟每 50ms 调一次，只负责发现鼠标已经松开并收尾。</summary>
    Public Sub DragTick()
        If DragControl Is Nothing Then Return
        If Not System.Windows.Input.Mouse.LeftButton = MouseButtonState.Pressed Then DragStop()
    End Sub

    Public Sub SliderDrag_Finish()
    End Sub

    Public Shared Sub EndProgramForce(returnValue As ProcessReturnValues)
        Environment.Exit(CInt(returnValue))
    End Sub

End Class
