Partial Public Class DesktopSidebar
    Inherits MyPageLeft

    ' 侧栏与总览快捷跳转共享分区标识；只持久化 Key。
    Friend Shared ReadOnly Routes As (Section As String, Key As String, Title As String)() = {
        ("appearance", "packages", "模型列表"),
        ("appearance", "model-settings", "设置"),
        ("appearance", "sources", "外观下载"),
        ("camera", "visual", "反虚化"),
        ("camera", "outline", "角色描边"),
        ("camera", "free", "自由视角和FOV"),
        ("camera", "motion", "运镜"),
        ("camera", "mmd", "MMD"),
        ("features", "model", "开屏"),
        ("features", "voice", "配音语言"),
        ("features", "music", "音乐更换"),
        ("features", "combat", "战斗数据"),
        ("features", "ui", "界面增强"),
        ("features", "actions", "持续冲刺"),
        ("features", "media-screen", "会客室媒体屏"),
        ("features", "display", "显示增强"),
        ("features", "gacha", "寻访查询"),
        ("features", "weapon-appearance", "管理员外观"),
        ("features", "steam", "Steam 集成"),
        ("features", "workshop", "创意工坊"),
        ("settings", "paths", "运行路径"),
        ("settings", "loader", "加载方式"),
        ("settings", "shortcuts", "快捷方式"),
        ("settings", "logging", "日志与诊断"),
        ("settings", "personalization", "个性化"),
        ("about", "project", "关于项目"),
        ("about", "support", "支持项目")
    }

    Friend Shared Function RouteTitle(key As String) As String
        If key = "motion" Then Return Tr("Sidebar.Motion")
        Return TrSource(If(Routes.FirstOrDefault(Function(r) r.Key = key).Title, key))
    End Function

    Private ReadOnly OnSelect As Action(Of String)

    Friend Sub New(section As String, onSelect As Action(Of String))
        Me.OnSelect = onSelect
        InitializeComponent()
        For Each route In Routes.Where(Function(r) r.Section = section)
            Dim item As New MyListItem With {.Tag = route.Key, .Title = RouteTitle(route.Key),
                .Type = MyListItem.CheckType.RadioBox, .Height = 36, .IsScaleAnimationEnabled = False}
            Dim number As New TextBlock With {
                .Text = (Menu.Children.Count + 1).ToString("00", CultureInfo.InvariantCulture),
                .HorizontalAlignment = HorizontalAlignment.Left, .VerticalAlignment = VerticalAlignment.Center,
                .IsHitTestVisible = False
            }
            number.SetResourceReference(StyleProperty, "UiNavIndex")
            Grid.SetColumn(number, 3)
            Grid.SetRowSpan(number, 4)
            item.Children.Add(number)
            Menu.Children.Add(item)
            If Menu.Children.Count = 1 Then item.SetChecked(True, False, False)
            AddHandler item.Check, AddressOf ItemChecked
        Next
    End Sub

    Private ActiveTheme As ResourceDictionary

    Friend Sub ApplyTheme(theme As ResourceDictionary)
        If ActiveTheme Is theme Then Return
        If ActiveTheme IsNot Nothing Then Resources.MergedDictionaries.Remove(ActiveTheme)
        ActiveTheme = theme
        If theme IsNot Nothing Then Resources.MergedDictionaries.Add(theme)
        SetResourceReference(BackgroundProperty, "UiSidebarSurface")
        For Each item In Menu.Children.OfType(Of MyListItem)()
            item.LabTitle.SetResourceReference(TextBlock.PaddingProperty, "UiNavTitlePadding")
            RemoveHandler item.Changed, AddressOf RefreshItemSurface
            If theme IsNot Nothing Then AddHandler item.Changed, AddressOf RefreshItemSurface
            RefreshItemSurface(item, Nothing)
        Next
    End Sub

    Private Sub RefreshItemSurface(sender As Object, e As RouteEventArgs)
        Dim item = DirectCast(sender, MyListItem)
        item.SetResourceReference(BackgroundProperty, If(ActiveTheme IsNot Nothing AndAlso item.Checked,
                                                       "UiNavSelected", "ColorBrushSemiTransparent"))
    End Sub

    Friend ReadOnly Property Selected As String
        Get
            Return CStr(Menu.Children.OfType(Of MyListItem)().First(Function(item) item.Checked).Tag)
        End Get
    End Property

    Friend Sub SelectItem(route As String, Optional notify As Boolean = True)
        Dim item = Menu.Children.OfType(Of MyListItem)().FirstOrDefault(Function(entry) CStr(entry.Tag) = route)
        If item Is Nothing Then Return
        If Not notify Then RemoveHandler item.Check, AddressOf ItemChecked
        Try
            item.SetChecked(True, False, False)
        Finally
            If Not notify Then AddHandler item.Check, AddressOf ItemChecked
        End Try
    End Sub

    Private Sub ItemChecked(sender As Object, e As RouteEventArgs)
        OnSelect(CStr(DirectCast(sender, MyListItem).Tag))
    End Sub
End Class
