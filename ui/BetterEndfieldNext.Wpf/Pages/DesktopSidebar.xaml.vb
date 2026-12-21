Partial Public Class DesktopSidebar
    Inherits MyPageLeft

    Private ReadOnly Menu As StackPanel
    Private ReadOnly OnSelect As Action(Of String)

    Friend Sub New(section As String, onSelect As Action(Of String))
        Me.OnSelect = onSelect
        InitializeComponent()
        Select Case section
            Case "appearance" : Menu = AppearanceMenu
            Case "settings" : Menu = SettingsMenu
            Case "about" : Menu = AboutMenu
            Case "camera" : Menu = CameraMenu
            Case Else : Throw New ArgumentException(NameOf(section))
        End Select
        Menu.Visibility = Visibility.Visible
        For Each item In Menu.Children.OfType(Of MyListItem)()
            AddHandler item.Check, AddressOf ItemChecked
        Next
    End Sub

    Friend ReadOnly Property Selected As String
        Get
            Return CStr(Menu.Children.OfType(Of MyListItem)().First(Function(item) item.Checked).Tag)
        End Get
    End Property

    Friend Sub SelectItem(route As String)
        Dim item = Menu.Children.OfType(Of MyListItem)().First(Function(entry) CStr(entry.Tag) = route)
        item.SetChecked(True, False, False)
    End Sub

    Private Sub ItemChecked(sender As Object, e As RouteEventArgs)
        OnSelect(CStr(DirectCast(sender, MyListItem).Tag))
    End Sub
End Class
