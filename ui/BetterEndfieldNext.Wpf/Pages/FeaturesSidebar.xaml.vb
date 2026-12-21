Partial Public Class FeaturesSidebar
    Inherits MyPageLeft

    Private ReadOnly Navigate As Func(Of String, Task)
    Friend Property ActiveModule As String = "model"

    Friend Sub New(navigate As Func(Of String, Task))
        Me.Navigate = navigate
        InitializeComponent()
        For Each item In ModuleList.Children.OfType(Of MyListItem)()
            AddHandler item.Check, AddressOf SwitchModule
        Next
    End Sub

    Private Async Sub SwitchModule(sender As Object, e As RouteEventArgs)
        Dim item = DirectCast(sender, MyListItem)
        Dim moduleId = CStr(item.Tag)
        If moduleId = ActiveModule Then Return
        ActiveModule = moduleId
        Await Navigate(moduleId)
    End Sub

    Friend Sub SelectModule(moduleId As String)
        Dim item = ModuleList.Children.OfType(Of MyListItem)().FirstOrDefault(Function(entry) CStr(entry.Tag) = moduleId)
        If item Is Nothing Then Return
        ActiveModule = moduleId
        item.SetChecked(True, False, False)
    End Sub
End Class
