Imports System.Globalization
Imports System.Text.Json

Partial Public Class MmdWorkRow
    Private ReadOnly Delay As New System.Windows.Threading.DispatcherTimer With {.Interval = TimeSpan.FromMilliseconds(350)}
    Private ReadOnly SaveGate As New SemaphoreSlim(1, 1)
    Private ReadOnly Backend As DesktopRpc
    Private ReadOnly Folder As String
    Private SavedOffset As Double

    Friend Sub New(backend As DesktopRpc, work As JsonElement, defaultFolder As String, reload As Func(Of Task))
        InitializeComponent()
        Me.Backend = backend
        Folder = DesktopRpc.ValueText(work, "folder")
        WorkName.Text = DesktopRpc.ValueText(work, "name")
        WorkParts.Text = "   " & DescribeParts(work)
        WorkTitle.ToolTip = WorkName.Text & WorkParts.Text & Environment.NewLine & folder
        SavedOffset = DesktopRpc.Field(work, "audioOffset").GetDouble()
        OffsetBox.Text = SavedOffset.ToString(CultureInfo.CurrentCulture)
        AddHandler OffsetBox.TextChanged, Sub()
            Delay.Stop()
            Delay.Start()
        End Sub
        AddHandler Delay.Tick, Async Sub() Await FlushOffsetAsync(False)
        AddHandler OffsetBox.LostKeyboardFocus, Async Sub() Await FlushOffsetAsync()
        AddHandler OffsetBox.PreviewKeyDown, Async Sub(sender, e)
            If e.Key <> Key.Enter Then Return
            e.Handled = True
            Await FlushOffsetAsync()
        End Sub
        OffsetBox.ToolTip = TrSource("正数让音乐提前，负数让音乐延后")
        If String.Equals(folder, defaultFolder, StringComparison.OrdinalIgnoreCase) Then
            DefaultButton.Content = TrSource("当前默认")
            DefaultButton.IsEnabled = False
        End If
        AddHandler DefaultButton.Click, Async Sub(sender, e)
            Await backend.RunAsync(Async Function()
                Await backend.PatchAsync("mod.FreeCameraExtras.MmdWork", folder)
                Await reload()
            End Function, Me)
        End Sub
        AddHandler DeleteButton.Click, Sub(sender, e)
            Warning.Text = TrFormat("Mmd.Delete", folder)
            Confirmation.Visibility = Visibility.Visible
        End Sub
        AddHandler CancelButton.Click, Sub(sender, e) Confirmation.Visibility = Visibility.Collapsed
        AddHandler ConfirmButton.Click, Async Sub(sender, e)
            Await backend.RunAsync(Async Function()
                Await backend.CallAsync("mmd.remove", New With {.folder = folder})
                Await reload()
            End Function, Me)
        End Sub
    End Sub

    Private Shared Function DescribeParts(work As JsonElement) As String
        Dim parts As New List(Of String)
        Dim dancers = DesktopRpc.Items(work, "extraMotions").Where(Function(item) item.ToString().Length > 0).Count()
        If DesktopRpc.ValueText(work, "motion") <> "" Then dancers += 1
        If dancers > 0 Then parts.Add(If(dancers = 1, TrSource("动作"), TrFormat("Mmd.Dancers", dancers)))
        If DesktopRpc.ValueText(work, "camera") <> "" Then parts.Add(TrSource("镜头"))
        If DesktopRpc.ValueText(work, "face") <> "" OrElse
            DesktopRpc.Items(work, "extraFaces").Any(Function(item) item.ToString().Length > 0) Then parts.Add(TrSource("表情"))
        If DesktopRpc.ValueText(work, "music") <> "" Then parts.Add(TrSource("音乐"))
        Return String.Join("  ·  ", parts)
    End Function

    Friend Async Function FlushOffsetAsync(Optional finalizeInput As Boolean = True) As Task
        Delay.Stop()
        Await SaveGate.WaitAsync()
        Try
            Dim raw = OffsetBox.Text
            Dim value As Double
            If Not MmdImportDialog.TryParseOffset(raw, value) Then
                ' 输入负号或清空重写时，保留已保存的值。
                If Not finalizeInput Then Return
                If Not String.IsNullOrWhiteSpace(raw) Then Hint(TrSource("音乐偏移需在 ±600 秒以内。"), HintType.Red)
            Else
                value = Math.Round(value, 3, MidpointRounding.AwayFromZero)
                If value <> SavedOffset Then
                    Try
                        Await Backend.CallAsync("mmd.setAudioOffset", New With {.folder = Folder, .audioOffset = value})
                        SavedOffset = value
                    Catch ex As Exception
                        If Not Backend.Closing Then Hint(ex.Message, HintType.Red)
                        finalizeInput = True
                    End Try
                End If
            End If
            If finalizeInput AndAlso OffsetBox.Text = raw Then
                OffsetBox.Text = SavedOffset.ToString(CultureInfo.CurrentCulture)
                Delay.Stop()
            End If
        Finally
            SaveGate.Release()
        End Try
    End Function
End Class
