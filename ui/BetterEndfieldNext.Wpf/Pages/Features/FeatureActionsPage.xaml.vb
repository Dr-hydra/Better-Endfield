Imports System.Text.Json

''' <summary>
''' 持续冲刺：洁尔佩塔 / 梨诺 / 祀 三个角色的特殊冲刺持续播放。
''' <para>
''' 分区层级与字段对齐 WinUI3 版 <c>ActionsPageScrollViewer</c>；配置键
''' <c>mod.ContinuousSpecialDashAglinaEnabled</c> / <c>mod.ContinuousSpecialDashLiinoEnabled</c> /
''' <c>mod.LiinoCleanDashEnabled</c> / <c>mod.ContinuousSpecialDashJsspsiEnabled</c> /
''' <c>mod.JsspsiQualityEnabled</c> 走 <c>config.patch</c>。
''' </para>
''' </summary>
Partial Public Class FeatureActionsPage
    Inherits Grid

    Private ReadOnly Backend As DesktopRpc
    Private Loading As Boolean

    Friend Sub New(backend As DesktopRpc)
        Me.Backend = backend
        InitializeComponent()
        AglinaCard.Title = LocalizedCharacterName("chr_0013_aglina", TrSource("洁尔佩塔"))
        LiinoCard.Title = LocalizedCharacterName("chr_0035_liino", TrSource("梨诺"))
        JsspsiCard.Title = LocalizedCharacterName("chr_0036_jsspsi", TrSource("祀"))
        AddHandler AglinaToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user, "mod.ContinuousSpecialDashAglinaEnabled", AglinaToggle)
        AddHandler LiinoToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user, "mod.ContinuousSpecialDashLiinoEnabled", LiinoToggle)
        AddHandler LiinoCleanDashToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user, "mod.LiinoCleanDashEnabled", LiinoCleanDashToggle)
        AddHandler JsspsiToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user, "mod.ContinuousSpecialDashJsspsiEnabled", JsspsiToggle)
        AddHandler JsspsiQualityToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user, "mod.JsspsiQualityEnabled", JsspsiQualityToggle)
    End Sub

    Friend Async Function LoadAsync() As Task
        Loading = True
        Try
            Dim snapshot = Await Backend.CallAsync("config.get")
            Dim modSection = DesktopRpc.Field(snapshot, "mod")
            AglinaToggle.SetChecked(IsTrue(modSection, "continuousSpecialDashAglinaEnabled"), False)
            LiinoToggle.SetChecked(IsTrue(modSection, "continuousSpecialDashLiinoEnabled"), False)
            LiinoCleanDashToggle.SetChecked(IsTrue(modSection, "liinoCleanDashEnabled"), False)
            JsspsiToggle.SetChecked(IsTrue(modSection, "continuousSpecialDashJsspsiEnabled"), False)
            JsspsiQualityToggle.SetChecked(IsTrue(modSection, "jsspsiQualityEnabled"), False)
        Finally
            Loading = False
            SyncSubToggleState()
        End Try
    End Function

    Private Shared Function IsTrue(section As JsonElement, key As String) As Boolean
        Return DesktopRpc.Field(section, key).ValueKind = JsonValueKind.True
    End Function

    ''' <summary>子开关只在对应角色的持续冲刺开启时可用（对齐 WinUI3 的 IsEnabled 绑定）。</summary>
    Private Sub SyncSubToggleState()
        LiinoCleanDashToggle.IsEnabled = LiinoToggle.Checked
        JsspsiQualityToggle.IsEnabled = JsspsiToggle.Checked
    End Sub

    Private Async Function OnToggleAsync(user As Boolean, key As String, box As MyCheckBox) As Task
        SyncSubToggleState()
        If Not user OrElse Loading Then Return
        Dim desired = box.Checked
        Await Backend.RunAsync(Async Function()
            Try
                Await Backend.PatchAsync(key, desired)
            Catch
                box.SetChecked(Not desired, False)
                SyncSubToggleState()
                Throw
            End Try
        End Function)
    End Function
End Class
