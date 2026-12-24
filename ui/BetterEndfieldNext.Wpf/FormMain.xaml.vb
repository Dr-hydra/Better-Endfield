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
        ApplyTitleTheme()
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

    Private LoadedImagePath As String
    Friend ReadOnly Property HasCustomBackground As Boolean
        Get
            Return LoadedImagePath IsNot Nothing
        End Get
    End Property

    Private Shared Function ImageBackground(uri As Uri) As Brush
        Dim image As New BitmapImage()
        image.BeginInit()
        image.CacheOption = BitmapCacheOption.OnLoad
        image.UriSource = uri
        image.EndInit()
        image.Freeze()
        Dim brush As New ImageBrush(image) With {.Stretch = Stretch.UniformToFill}
        brush.Freeze()
        Return brush
    End Function

    Private Shared Function DefaultBackground() As Brush
        Dim theme = PageTheme.ActiveResources
        If theme IsNot Nothing AndAlso theme.Contains("UiDefaultBackground") Then
            Return DirectCast(theme("UiDefaultBackground"), Brush)
        End If
        Try
            Return ImageBackground(New Uri("pack://application:,,,/BetterEndfieldNext.Wpf;component/Images/Backgrounds/default.webp"))
        Catch ex As Exception
            Logger.Warn(ex, "加载内置背景图失败")
            Return Brushes.Transparent
        End Try
    End Function

    Public Sub LoadBackgroundImage()
        ' 窗口只绘制一层背景。拖动透明度或清晰度滑块时复用已解码的画刷。
        If Settings.Get(Of Boolean)("UiPlainBackground") Then
            LoadedImagePath = Nothing
            Dim theme = PageTheme.ActiveResources
            If theme IsNot Nothing AndAlso theme.Contains("UiPlainBackground") Then
                ImgBack.Background = DirectCast(theme("UiPlainBackground"), Brush)
            Else
                ' 主题色与自定义 HSL 调整时直接跟随新画刷。
                ImgBack.SetResourceReference(Border.BackgroundProperty, "ColorBrush6")
            End If
            UpdateBackgroundEffects()
            Return
        End If

        Dim path = Settings.Get(Of String)("UiBackgroundImagePath")
        If IO.File.Exists(path) Then
            If Not String.Equals(path, LoadedImagePath, StringComparison.OrdinalIgnoreCase) Then
                Try
                    ImgBack.Background = ImageBackground(New Uri(path, UriKind.Absolute))
                    LoadedImagePath = path
                Catch ex As Exception
                    Logger.Warn(ex, "无法读取自定义背景图，使用主题默认背景")
                    LoadedImagePath = Nothing
                End Try
            End If
        Else
            LoadedImagePath = Nothing
        End If
        If LoadedImagePath Is Nothing Then ImgBack.Background = DefaultBackground()
        UpdateBackgroundEffects()
    End Sub

    Public Sub UpdateBackgroundEffects()
        ImgBack.Opacity = Settings.Get(Of Integer)("UiBackgroundOpacity") / 100.0
        Dim radius = (100 - Settings.Get(Of Integer)("UiBackgroundClarity")) * 0.3
        If radius <= 0 OrElse Settings.Get(Of Boolean)("UiPlainBackground") Then
            ImgBack.Effect = Nothing
        Else
            Dim blur = TryCast(ImgBack.Effect, System.Windows.Media.Effects.BlurEffect)
            If blur Is Nothing Then
                blur = New System.Windows.Media.Effects.BlurEffect With {.KernelType = System.Windows.Media.Effects.KernelType.Gaussian}
                ImgBack.Effect = blur
            End If
            blur.Radius = radius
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

    Private Sub ApplyTitleTheme()
        PageTheme.Apply(PanTitle)
        Dim ba = PageTheme.UseBA
        Dim ink = DirectCast(PanTitle.FindResource("ColorBrush1"), SolidColorBrush)
        LabTitleLogo.Margin = New Thickness(18, 0, If(ba, 24, 12), 0)
        LabTitleLogo.Foreground = If(ba, ink, Brushes.White)
        LabTitleLogo.FontWeight = If(ba, FontWeights.Bold, FontWeights.SemiBold)
        LabTitleInner.SetResourceReference(TextBlock.ForegroundProperty, If(ba, "ColorBrush1", "ColorBrush8"))
        For Each button As MyIconButton In {BtnTitleMin, BtnTitleClose, BtnTitleInner}
            button.Theme = If(ba, MyIconButton.Themes.Custom, MyIconButton.Themes.White)
            button.Foreground = If(ba, ink, Brushes.White)
        Next
        For Each tab As MyRadioButton In PanTitleSelect.Children
            tab.MaxHeight = If(ba, 34, 27)
            tab.MinHeight = tab.MaxHeight
            tab.CornerRadius = New CornerRadius(If(ba, 0, 13.5))
            tab.Margin = New Thickness(If(ba, 2, 5), 0, If(ba, 2, 5), 0)
            tab.LabText.FontWeight = If(ba, FontWeights.Bold, FontWeights.Normal)
            tab.ColorType = If(ba, MyRadioButton.ColorState.BlueArchive, MyRadioButton.ColorState.White)
        Next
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
        If Not Topmost Then
            Topmost = True
            Topmost = False
        End If
        Activate()
        Focus()
    End Sub

    Public Sub BackToTop() Handles BtnExtraBack.Click
        If String.IsNullOrEmpty(PageRight?.PanScroll) Then Return
        Dim scroll = TryCast(PageRight.FindName(PageRight.PanScroll), MyScrollViewer)
        If scroll IsNot Nothing Then scroll.PerformVerticalOffsetDelta(-scroll.VerticalOffset)
    End Sub

    Private Function BtnExtraBack_ShowCheck() As Boolean
        If String.IsNullOrEmpty(PageRight?.PanScroll) Then Return False
        Dim scroll = TryCast(PageRight.FindName(PageRight.PanScroll), MyScrollViewer)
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
