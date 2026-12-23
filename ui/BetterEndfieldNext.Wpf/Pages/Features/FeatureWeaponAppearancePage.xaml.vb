Imports System.Text.Json

''' <summary>
''' 管理员外观：宏愿武器、管理员角色与战斗特效的外观覆写。
''' <para>
''' 分区层级与字段对齐 WinUI3 版 <c>Views/WeaponAppearancePage</c>。七个配置键全部走
''' <c>config.patch</c>（前缀 <c>mod.WeaponAppearance.</c>）。特效没有独立样式——
''' <c>EffectsMode</c> 由开关推导（开 = <c>ink</c>，关 = <c>default</c>）。
''' </para>
''' </summary>
Partial Public Class FeatureWeaponAppearancePage
    Inherits Grid

    Private Shared ReadOnly WeaponModes As (Name As String, Value As String)() = {
        ("宏愿 · 剧情水墨流光", "ink"), ("原版默认外观", "default")}

    Private Shared ReadOnly CharacterModes As (Name As String, Value As String)() = {
        ("剧情水墨专属服装", "ink"), ("剧情摘面具形态", "unmasked"), ("原版默认形态", "default")}

    Private ReadOnly Backend As DesktopRpc
    Private Loading As Boolean

    Friend Sub New(backend As DesktopRpc)
        Me.Backend = backend
        InitializeComponent()
        SetModes(WeaponModeCombo, WeaponModes)
        SetModes(CharacterModeCombo, CharacterModes)
        BindToggle(EnabledToggle, "mod.WeaponAppearance.Enabled")
        BindToggle(ReplaceWeaponToggle, "mod.WeaponAppearance.ReplaceWeapon")
        BindToggle(ReplaceCharacterToggle, "mod.WeaponAppearance.ReplaceCharacter")
        BindToggle(ReplaceEffectsToggle, "mod.WeaponAppearance.ReplaceEffects")
        AddHandler WeaponModeCombo.SelectionChanged, Async Sub(sender, e) Await CommitComboAsync(WeaponModeCombo, "mod.WeaponAppearance.WeaponMode")
        AddHandler CharacterModeCombo.SelectionChanged, Async Sub(sender, e) Await CommitComboAsync(CharacterModeCombo, "mod.WeaponAppearance.CharacterMode")
    End Sub

    Private Shared Sub SetModes(combo As MyComboBox, modes As (Name As String, Value As String)())
        combo.SelectedValuePath = "Tag"
        For Each mode In modes
            Dim item As New MyComboBoxItem With {.Content = TrSource(mode.Name), .Tag = mode.Value}
            item.SetResourceReference(StyleProperty, "MyComboBoxItem")
            combo.Items.Add(item)
        Next
    End Sub

    Private Sub BindToggle(box As MyCheckBox, key As String)
        AddHandler box.Change, Async Sub(sender, user) Await OnToggleAsync(user, key, box)
    End Sub

    Friend Async Function LoadAsync() As Task
        Loading = True
        Try
            Dim snapshot = Await Backend.CallAsync("config.get")
            Dim appearance = DesktopRpc.Field(DesktopRpc.Field(snapshot, "mod"), "weaponAppearance")
            EnabledToggle.SetChecked(IsTrue(appearance, "enabled"), False)
            ReplaceWeaponToggle.SetChecked(IsTrue(appearance, "replaceWeapon"), False)
            ReplaceCharacterToggle.SetChecked(IsTrue(appearance, "replaceCharacter"), False)
            '特效开关的实际语义是「模式不是 default」，与 WinUI3 的 ApplyConfiguration 一致。
            ReplaceEffectsToggle.SetChecked(IsTrue(appearance, "replaceEffects") AndAlso
                Not String.Equals(DesktopRpc.ValueText(appearance, "effectsMode"), "default", StringComparison.OrdinalIgnoreCase), False)
            SelectByTag(WeaponModeCombo, DesktopRpc.ValueText(appearance, "weaponMode"))
            SelectByTag(CharacterModeCombo, DesktopRpc.ValueText(appearance, "characterMode"))
        Finally
            Loading = False
            SyncAvailability()
        End Try
    End Function

    Private Shared Function IsTrue(section As JsonElement, key As String) As Boolean
        Return DesktopRpc.Field(section, key).ValueKind = JsonValueKind.True
    End Function

    Private Shared Sub SelectByTag(combo As MyComboBox, tag As String)
        Dim match = combo.Items.Cast(Of MyComboBoxItem)().FirstOrDefault(
            Function(item) String.Equals(CStr(item.Tag), tag, StringComparison.OrdinalIgnoreCase))
        If match IsNot Nothing Then combo.SelectedValue = match.Tag
    End Sub

    ''' <summary>可用性对齐 WinUI3 的 <c>UpdateAvailability</c>：总开关关掉后下面全部禁用。</summary>
    Private Sub SyncAvailability()
        Dim master = EnabledToggle.Checked
        ReplaceWeaponToggle.IsEnabled = master
        WeaponModeCombo.IsEnabled = master AndAlso ReplaceWeaponToggle.Checked
        ReplaceCharacterToggle.IsEnabled = master
        CharacterModeCombo.IsEnabled = master AndAlso ReplaceCharacterToggle.Checked
        ReplaceEffectsToggle.IsEnabled = master
    End Sub

    Private Async Function OnToggleAsync(user As Boolean, key As String, box As MyCheckBox) As Task
        SyncAvailability()
        If Not user OrElse Loading Then Return
        Dim desired = box.Checked
        Await Backend.RunAsync(Async Function()
            Try
                Await Backend.PatchAsync(key, desired)
                '特效开关要连带写模式，否则后端仍按旧模式渲染。
                If key = "mod.WeaponAppearance.ReplaceEffects" Then
                    Await Backend.PatchAsync("mod.WeaponAppearance.EffectsMode", If(desired, "ink", "default"))
                End If
            Catch
                box.SetChecked(Not desired, False)
                SyncAvailability()
                Throw
            End Try
        End Function)
    End Function

    Private Async Function CommitComboAsync(combo As MyComboBox, key As String) As Task
        If Loading Then Return
        Dim value = TryCast(combo.SelectedValue, String)
        If value Is Nothing Then Return
        Await Backend.RunAsync(Async Function()
            Await Backend.PatchAsync(key, value)
        End Function)
    End Function
End Class
