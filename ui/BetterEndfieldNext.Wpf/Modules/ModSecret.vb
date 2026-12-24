'由于包含加解密等安全信息，本文件中的部分代码已被删除

Friend Module ModSecret

    '标注前端的不同分支，仅用于替换标记
    Public Const VersionBranchMain As String = "OpenSource"
    '注册表设置路径
    Public Const RegFolder As String = "BetterEndfieldNext"
    '用于匿名数据收集的腾讯云日志服务上报 URL，形如 https://{region}.cls.tencentcs.com/track?topic_id={topic_id}
    'Better Endfield 不做匿名遥测，保持为空即关闭上报。
    Public Const ClsBaseUrl As String = ""

#Region "网络鉴权"

    ''' <summary>
    ''' 把 URL 中的 {CDN} 标记替换为空，并转义空格。
    ''' </summary>
    Friend Function SecretCdnSign(UrlWithMark As String) As String
        If Not UrlWithMark.EndsWithF("{CDN}") Then Return UrlWithMark
        Return UrlWithMark.Replace("{CDN}", "").Replace(" ", "%20")
    End Function
    ''' <summary>
    ''' 设置 Headers 的 UA。
    ''' </summary>
    Friend Sub SecretHeadersSign(Url As String, ByRef Req As HttpRequestMessage, Optional SimulateBrowserHeaders As Boolean = False)
        If Not Req.Headers.UserAgent.Any Then
            If SimulateBrowserHeaders Then
                Req.Headers.Add("User-Agent", $"BetterEndfield/{VersionBaseName}.{CInt(BuildType)} Mozilla/5.0 AppleWebKit/537.36 Chrome/63.0.3239.132 Safari/537.36")
            Else
                Req.Headers.Add("User-Agent", $"BetterEndfield/{VersionBaseName}.{CInt(BuildType)}")
            End If
        End If
    End Sub

#End Region

#Region "主题"

    Public Color1 As New MyColor(52, 61, 74)
    Public Color2 As New MyColor(11, 91, 203)
    Public Color3 As New MyColor(19, 112, 243)
    Public Color4 As New MyColor(72, 144, 245)
    Public Color5 As New MyColor(150, 192, 249)
    Public Color6 As New MyColor(213, 230, 253)
    Public Color7 As New MyColor(222, 236, 253)
    Public Color8 As New MyColor(234, 242, 254)
    Public ColorBg0 As New MyColor(150, 192, 249)
    Public ColorBg1 As New MyColor(190, Color7)
    Public ColorGray1 As New MyColor(64, 64, 64)
    Public ColorGray2 As New MyColor(115, 115, 115)
    Public ColorGray3 As New MyColor(140, 140, 140)
    Public ColorGray4 As New MyColor(166, 166, 166)
    Public ColorGray5 As New MyColor(204, 204, 204)
    Public ColorGray6 As New MyColor(235, 235, 235)
    Public ColorGray7 As New MyColor(240, 240, 240)
    Public ColorGray8 As New MyColor(245, 245, 245)
    Public ColorSemiTransparent As New MyColor(1, Color8)

    Public ThemeNow As Integer = -1
    Public ColorHue As Integer = 210, ColorSat As Integer = 85, ColorLightAdjust As Integer = 0, ColorHueTopbarDelta As OneOf(Of Integer, Integer()) = 0
    ''' <summary>
    ''' 浅色端（Color5~Color8）单独的色相/饱和度；为 -1 时沿用主色。
    ''' 高饱和主色拉到高亮度会变成长春花蓝（偏紫），需要浅色端单独压一下色相与饱和度。
    ''' </summary>
    Public ColorHueLight As Integer = -1, ColorSatLight As Integer = -1
    Public ThemeDontClick As Integer = 0

    Public Sub ThemeRefresh(Optional NewTheme As Integer = -1)
        Try
            ' 独立主题不覆盖用户保存的原版配色。
            Select Case PageTheme.Current
                Case "BA"
                    NewTheme = 15
                Case "Endfield"
                    NewTheme = 16
                Case "Rhine"
                    NewTheme = 17
                Case Else
                    If NewTheme < 0 Then NewTheme = Settings.Get(Of Integer)("UiLauncherTheme")
            End Select
            If ThemeNow = NewTheme AndAlso NewTheme <> 14 Then Return
            ThemeNow = NewTheme
            ApplyThemePalette(ThemeNow)

            Color1 = New MyColor().FromHSL2(ColorHue, ColorSat * 0.2, 25 + ColorLightAdjust * 0.3)
            Color2 = New MyColor().FromHSL2(ColorHue, ColorSat, 45 + ColorLightAdjust)
            Color3 = New MyColor().FromHSL2(ColorHue, ColorSat, 55 + ColorLightAdjust)
            Color4 = New MyColor().FromHSL2(ColorHue, ColorSat, 65 + ColorLightAdjust)
            Color5 = New MyColor().FromHSL2(If(ColorHueLight >= 0, ColorHueLight, ColorHue),
                                            If(ColorSatLight >= 0, ColorSatLight, ColorSat),
                                            80 + ColorLightAdjust * 0.4)
            Color6 = New MyColor().FromHSL2(If(ColorHueLight >= 0, ColorHueLight, ColorHue),
                                            If(ColorSatLight >= 0, ColorSatLight, ColorSat),
                                            91 + ColorLightAdjust * 0.1)
            Color7 = New MyColor().FromHSL2(If(ColorHueLight >= 0, ColorHueLight, ColorHue),
                                            If(ColorSatLight >= 0, ColorSatLight, ColorSat), 95)
            Color8 = New MyColor().FromHSL2(If(ColorHueLight >= 0, ColorHueLight, ColorHue),
                                            If(ColorSatLight >= 0, ColorSatLight, ColorSat), 97)
            ColorBg0 = Color4 * 0.4 + Color5 * 0.4 + ColorGray4 * 0.2
            ColorBg1 = New MyColor(190, Color7)

            ColorSemiTransparent = New MyColor(1, Color8)
            Application.Current.Resources("ColorBrush1") = New SolidColorBrush(Color1)
            Application.Current.Resources("ColorBrush2") = New SolidColorBrush(Color2)
            Application.Current.Resources("ColorBrush3") = New SolidColorBrush(Color3)
            Application.Current.Resources("ColorBrush4") = New SolidColorBrush(Color4)
            Application.Current.Resources("ColorBrush5") = New SolidColorBrush(Color5)
            Application.Current.Resources("ColorBrush6") = New SolidColorBrush(Color6)
            Application.Current.Resources("ColorBrush7") = New SolidColorBrush(Color7)
            Application.Current.Resources("ColorBrush8") = New SolidColorBrush(Color8)
            Application.Current.Resources("ColorBrushBg0") = New SolidColorBrush(ColorBg0)
            Application.Current.Resources("ColorBrushBg1") = New SolidColorBrush(ColorBg1)
            Application.Current.Resources("ColorObject1") = CType(Color1, Color)
            Application.Current.Resources("ColorObject2") = CType(Color2, Color)
            Application.Current.Resources("ColorObject3") = CType(Color3, Color)
            Application.Current.Resources("ColorObject4") = CType(Color4, Color)
            Application.Current.Resources("ColorObject5") = CType(Color5, Color)
            Application.Current.Resources("ColorObject6") = CType(Color6, Color)
            Application.Current.Resources("ColorObject7") = CType(Color7, Color)
            Application.Current.Resources("ColorObject8") = CType(Color8, Color)
            Application.Current.Resources("ColorObjectBg0") = CType(ColorBg0, Color)
            Application.Current.Resources("ColorObjectBg1") = CType(ColorBg1, Color)
            ThemeRefreshMain()
        Catch ex As Exception
            Logger.Error(ex, "刷新主题颜色失败", LogBehavior.Toast)
        End Try
    End Sub

    Private Sub ApplyThemePalette(ThemeId As Integer)
        ColorHueTopbarDelta = 0
        ColorHueLight = -1
        ColorSatLight = -1
        Select Case ThemeId
            Case 16, 17
                ColorHue = If(ThemeId = 16, 60, 35)
                ColorSat = If(ThemeId = 16, 0, 8)
                ColorLightAdjust = -20
            Case 1
                ColorHue = 175
                ColorSat = 72
                ColorLightAdjust = 1
                ColorHueTopbarDelta = 8
            Case 2
                ColorHue = 122
                ColorSat = 72
                ColorLightAdjust = 0
            Case 3
                ColorHue = 48
                ColorSat = 90
                ColorLightAdjust = 3
            Case 4
                ColorHue = 28
                ColorSat = 62
                ColorLightAdjust = -1
            Case 5
                ColorHue = 215
                ColorSat = 18
                ColorLightAdjust = -18
            Case 6
                ColorHue = 330
                ColorSat = 72
                ColorLightAdjust = 0
            Case 7
                ColorHue = 272
                ColorSat = 78
                ColorLightAdjust = -1
            Case 8
                ColorHue = 43
                ColorSat = 76
                ColorLightAdjust = 0
            Case 9
                ColorHue = 24
                ColorSat = 86
                ColorLightAdjust = 0
            Case 10
                ColorHue = 355
                ColorSat = 78
                ColorLightAdjust = -1
            Case 11
                ColorHue = 198
                ColorSat = 92
                ColorLightAdjust = -2
                ColorHueTopbarDelta = 12
            Case 12, 13
                ColorHue = 292
                ColorSat = 82
                ColorLightAdjust = 0
                ColorHueTopbarDelta = New Integer() {-70, 0, 70}
            Case 14
                ColorHue = Settings.Get(Of Integer)("UiLauncherThemeHue")
                ColorSat = Settings.Get(Of Integer)("UiLauncherThemeSat")
                ColorLightAdjust = Settings.Get(Of Integer)("UiLauncherThemeLight") - 20
            Case 0
                '「基石蓝」= 克莱因蓝 #002FA7 = HSL(223, 100%, 33%)。
                '主题亮度阶梯以 Color2 = 45 + ColorLightAdjust 为准，取 -12 让主强调色正好落在克莱因蓝上；
                'Color5~Color8 仍是浅蓝到近白，保留原「蓝白」配色的浅色层次。
                ColorHue = 223
                ColorSat = 100
                ColorLightAdjust = -12
                '克莱因蓝是群青系（色相 223 靠近紫），饱和度 100% 拉到高亮度会变成长春花蓝 #81A4FF，
                '滑条轨道/描边/hover 背景都吃这一档，看上去就偏紫。浅色端单独压到偏青的天蓝。
                ColorHueLight = 205
                ColorSatLight = 78
            Case 15
                '「晴空」：取内置默认背景图的天空蓝 #B6E8FC = HSL(197, 92%, 85%)。
                '顶部条做 青 → 天蓝 → 钴蓝 的小幅渐变，对应照片右上角的天空。
                ColorHue = 197
                ColorSat = 88
                ColorLightAdjust = -3
                ColorHueTopbarDelta = New Integer() {-14, 0, 20}
            Case Else
                ColorHue = 210
                ColorSat = 85
                ColorLightAdjust = 0
                ColorHueTopbarDelta = 0
        End Select
    End Sub
    Public Sub ThemeRefreshMain()
        RunInUi(
        Sub()
            If Not FrmMain.IsLoaded Then Return
            '顶部条背景
            Dim Brush = New LinearGradientBrush With {.EndPoint = New Point(1, 0), .StartPoint = New Point(0, 0)}
            Dim Deltas = ColorHueTopbarDelta.Switch(Function(d) New Integer() {-d, 0, d}, Function(d) d)
            Brush.GradientStops.Add(New GradientStop With {.Offset = 0, .Color = New MyColor().FromHSL2(ColorHue + Deltas(0), ColorSat, 48 + ColorLightAdjust)})
            Brush.GradientStops.Add(New GradientStop With {.Offset = 0.5, .Color = New MyColor().FromHSL2(ColorHue + Deltas(1), ColorSat, 54 + ColorLightAdjust)})
            Brush.GradientStops.Add(New GradientStop With {.Offset = 1, .Color = New MyColor().FromHSL2(ColorHue + Deltas(2), ColorSat, 48 + ColorLightAdjust)})
            FrmMain.PanTitle.Background = Brush
            FrmMain.PanTitle.Background.Freeze()
            '主页面背景
            FrmMain.PanForm.Background = New MyColor(245, 245, 245)
            FrmMain.PanForm.Background.Freeze()
        End Sub)
    End Sub
    Friend Sub ThemeCheckAll(EffectSetup As Boolean)
    End Sub
    Friend Function ThemeCheckOne(Id As Integer) As Boolean
        Return True
    End Function
    Friend Function ThemeUnlock(Id As Integer, Optional ShowDoubleHint As Boolean = True, Optional UnlockHint As String = Nothing) As Boolean
        Return False
    End Function

#End Region

#Region "更新"

    Friend Sub UpdateCheckByButton()
        Hint("该版本中不包含更新功能……")
    End Sub

    Friend IsUpdateWaitingRestart As Boolean = False
    Public Sub UpdateRestart(TriggerRestartAndByEnd As Boolean)
    End Sub
    Public Sub UpdateReplace(ProcessId As Integer, OldFileName As String, NewFileName As String, TriggerRestart As Boolean)
    End Sub

    ''' <summary>
    ''' 兼容旧事件入口。当前前端不提供独立更新器。
    ''' </summary>
    Friend Sub DownloadLatestFrontend(Optional LoaderToSyncProgress As LoaderBase = Nothing)
    End Sub

#End Region

#Region "设备识别码"

    ''' <summary>
    ''' 获取设备识别码。
    ''' </summary>
    Friend Function GetIdentify() As String
        Return "0000-0000-0000-0000"
    End Function

#End Region

End Module
