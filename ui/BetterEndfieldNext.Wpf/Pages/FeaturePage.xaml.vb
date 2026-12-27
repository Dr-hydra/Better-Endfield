''' <summary>
''' 「增强功能」页的右侧容器：按侧栏 <c>moduleId</c> 切换到对应的固定模块页。
''' <para>
''' 原先这里复用 <c>SchemaPage</c> 渲染 <c>schema.getPage</c> 的结果；现已改为固定页面，
''' WPF 侧不再消费 schema（<c>Controls/Schema/</c> 与 <c>Pages/SchemaPage.*</c> 已整体删除）。
''' 模块页是纯内容面板，整块区域共用外层这一个滚动容器。
''' </para>
''' </summary>
Partial Public Class FeaturePage
    Inherits MyPageRight

    Private ReadOnly Backend As DesktopRpc
    Private ReadOnly Pages As New Dictionary(Of String, Grid)(StringComparer.Ordinal)
    Private ActiveModule As String

    Friend Sub New(backend As DesktopRpc)
        Me.Backend = backend
        InitializeComponent()
    End Sub

    ''' <summary>
    ''' 切换到指定模块页。只负责挂载布局，<b>不依赖 RPC 连接</b>——后端没起来时也要能看到页面骨架。
    ''' </summary>
    Friend Sub Show(moduleId As String)
        Dim page = Resolve(moduleId)
        If page IsNot Nothing Then PageTheme.Apply(page)
        If ActiveModule = moduleId Then Return
        ActiveModule = moduleId
        ' WebView2 needs a bounded viewport and handles its own scrolling.
        PanBack.VerticalScrollBarVisibility = If(moduleId = "workshop", ScrollBarVisibility.Disabled, ScrollBarVisibility.Auto)
        Host.Children.Clear()
        If page IsNot Nothing Then Host.Children.Add(page)
        PanBack.ScrollToTop()
    End Sub

    ''' <summary>挂载并加载当前模块的数据；RPC 未连接时只挂载布局。</summary>
    Friend Async Function ShowAsync(moduleId As String) As Task
        Show(moduleId)
        If Not Backend.Connected Then Return
        Await LoadActiveAsync()
    End Function

    Friend Function ActiveContent(moduleId As String) As FrameworkElement
        If moduleId <> ActiveModule Then Return Nothing
        Return Pages.GetValueOrDefault(moduleId)
    End Function

    ''' <summary>重新加载当前模块的数据。</summary>
    Friend Async Function LoadActiveAsync() As Task
        If ActiveModule Is Nothing Then Return
        Select Case ActiveModule
            Case "ui"
                Await Backend.RunAsync(AddressOf DirectCast(Pages(ActiveModule), FeatureUiPage).LoadAsync)
            Case "actions"
                Await Backend.RunAsync(AddressOf DirectCast(Pages(ActiveModule), FeatureActionsPage).LoadAsync)
            Case "display"
                Await Backend.RunAsync(AddressOf DirectCast(Pages(ActiveModule), FeatureDisplayPage).LoadAsync)
            Case "voice"
                Await Backend.RunAsync(AddressOf DirectCast(Pages(ActiveModule), FeatureVoicePage).LoadAsync)
            Case "music"
                Await Backend.RunAsync(AddressOf DirectCast(Pages(ActiveModule), FeatureMusicPage).LoadAsync)
            Case "model"
                Await Backend.RunAsync(AddressOf DirectCast(Pages(ActiveModule), FeatureModelPage).LoadAsync)
            Case "combat"
                Await Backend.RunAsync(AddressOf DirectCast(Pages(ActiveModule), FeatureCombatPage).LoadAsync)
            Case "steam"
                Await Backend.RunAsync(AddressOf DirectCast(Pages(ActiveModule), FeatureSteamPage).LoadAsync)
            Case "gacha"
                Await Backend.RunAsync(AddressOf DirectCast(Pages(ActiveModule), FeatureGachaPage).LoadAsync)
            Case "media-screen"
                Await Backend.RunAsync(AddressOf DirectCast(Pages(ActiveModule), FeatureMediaScreenPage).LoadAsync)
            Case "weapon-appearance"
                Await Backend.RunAsync(AddressOf DirectCast(Pages(ActiveModule), FeatureWeaponAppearancePage).LoadAsync)
        End Select
    End Function

    ''' <summary>懒创建模块页；尚未重写的模块返回 <c>Nothing</c>。</summary>
    Private Function Resolve(moduleId As String) As Grid
        Dim page As Grid = Nothing
        If Pages.TryGetValue(moduleId, page) Then Return page
        Select Case moduleId
            Case "ui" : page = New FeatureUiPage(Backend)
            Case "actions" : page = New FeatureActionsPage(Backend)
            Case "display" : page = New FeatureDisplayPage(Backend)
            Case "voice" : page = New FeatureVoicePage(Backend)
            Case "music" : page = New FeatureMusicPage(Backend)
            Case "model" : page = New FeatureModelPage(Backend)
            Case "combat" : page = New FeatureCombatPage(Backend)
            Case "steam" : page = New FeatureSteamPage(Backend)
            Case "workshop" : page = New FeatureWorkshopPage()
            Case "gacha" : page = New FeatureGachaPage(Backend)
            Case "media-screen" : page = New FeatureMediaScreenPage(Backend)
            Case "weapon-appearance" : page = New FeatureWeaponAppearancePage(Backend)
        End Select
        If page IsNot Nothing Then Pages(moduleId) = page
        Return page
    End Function
End Class
