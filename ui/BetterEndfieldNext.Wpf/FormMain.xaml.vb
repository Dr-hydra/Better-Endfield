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

        ' 通用控件也依赖动画时钟。关闭开场不影响按钮、滑条和折叠面板。
        AniControlEnabled = 0
        AniStart()
        PlayStartup(False)
    End Sub

    Private Sub UpdateBackgroundAndTitleBar()
        LoadBackgroundImage(advance:=Backgrounds.ForTheme(PageTheme.Current).Shuffle)
        UpdateWindowOpacity()
        UpdateControlOpacity()
    End Sub

    Friend ReadOnly Property Backgrounds As BackgroundLibrary = BackgroundLibrary.Load()
    Private LoadedImagePath As String
    Private LoadedImageStamp As DateTime
    Friend ReadOnly Property ActiveBackgroundPath As String
        Get
            Return LoadedImagePath
        End Get
    End Property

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
            Return ImageBackground(New Uri("pack://application:,,,/BetterEndfieldNext;component/Images/Backgrounds/default.webp"))
        Catch ex As Exception
            Logger.Warn(ex, "加载内置背景图失败")
            Return Brushes.Transparent
        End Try
    End Function

    Public Sub LoadBackgroundImage(Optional advance As Boolean = False, Optional edited As Boolean = False)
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

        LoadedImagePath = Backgrounds.Resolve(PageTheme.Current, advance, AddressOf TryLoadBackground)
        If Backgrounds.Pictures.Count > 0 OrElse Settings.Get(Of String)("UiBackgroundLibrary") <> "" Then Backgrounds.Save(edited)
        If LoadedImagePath Is Nothing Then ImgBack.Background = DefaultBackground()
        UpdateBackgroundEffects()
    End Sub

    Private Function TryLoadBackground(path As String) As Boolean
        Try
            Dim file As New FileInfo(path)
            If Not file.Exists Then Return False
            If String.Equals(path, LoadedImagePath, StringComparison.OrdinalIgnoreCase) AndAlso
               LoadedImageStamp = file.LastWriteTimeUtc Then Return True
            Dim brush As New ImageBrush(LocalImage.Read(path)) With {.Stretch = Stretch.UniformToFill}
            brush.Freeze()
            ImgBack.Background = brush
            LoadedImageStamp = file.LastWriteTimeUtc
            Return True
        Catch ex As Exception
            Logger.Warn(ex, "无法读取自定义背景图，尝试下一张")
            Return False
        End Try
    End Function

    Public Sub UpdateBackgroundEffects()
        If Overview IsNot Nothing Then
            Overview.ThemeArt.Visibility = If(HasCustomBackground OrElse Settings.Get(Of Boolean)("UiPlainBackground"),
                                              Visibility.Collapsed, Visibility.Visible)
        End If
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
        Dim themed = PageTheme.ActiveResources IsNot Nothing
        Dim lightHeader = PageTheme.Current = "BA" OrElse PageTheme.Current = "Rhine"
        Dim ink = If(lightHeader, DirectCast(PanTitle.FindResource("ColorBrush1"), SolidColorBrush), Brushes.White)
        Dim square = PageTheme.UsesTechnicalControls
        RectForm.RadiusX = If(square, 0, 6)
        RectForm.RadiusY = RectForm.RadiusX
        WindowShadow.CornerRadius = New CornerRadius(RectForm.RadiusX)
        LabTitleLogo.Margin = New Thickness(18, 0, If(themed, 24, 12), 0)
        LabTitleLogo.Foreground = ink
        LabTitleLogo.FontWeight = If(themed, FontWeights.Bold, FontWeights.SemiBold)
        LabTitleLogo.Visibility = If(square, Visibility.Collapsed, Visibility.Visible)
        LabTitleInner.SetResourceReference(TextBlock.ForegroundProperty, If(lightHeader, "ColorBrush1", "ColorBrush8"))
        For Each button As MyIconButton In {BtnTitleMin, BtnTitleClose, BtnTitleInner}
            button.Theme = If(lightHeader, MyIconButton.Themes.Custom, MyIconButton.Themes.White)
            button.Foreground = ink
        Next
        For Each tab As MyRadioButton In PanTitleSelect.Children
            tab.MaxHeight = If(themed, 34, 27)
            tab.MinHeight = tab.MaxHeight
            tab.CornerRadius = New CornerRadius(If(themed, 0, 13.5))
            tab.Margin = New Thickness(If(themed, 2, 5), 0, If(themed, 2, 5), 0)
            tab.LabText.FontWeight = If(themed, FontWeights.Bold, FontWeights.Normal)
            tab.ColorType = If(themed, MyRadioButton.ColorState.Themed, MyRadioButton.ColorState.White)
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
