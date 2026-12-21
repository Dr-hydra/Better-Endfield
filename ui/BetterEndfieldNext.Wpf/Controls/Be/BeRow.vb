''' <summary>
''' 标签行：左侧标题（可带徽标）+ 右侧编辑器。
''' <para>
''' 纯 <c>Grid</c> + <c>TextBlock</c> 布局，不含任何数据语义；父级设
''' <c>Grid.IsSharedSizeScope="True"</c> 后同组标题列自动等宽对齐。
''' </para>
''' </summary>
Public Class BeRow
    Inherits Grid

    ''' <summary>标题列的共享尺寸组名。</summary>
    Public Const LabelGroup As String = "BeRowLabel"

    Private ReadOnly PanTitle As New StackPanel With {
        .Orientation = Orientation.Horizontal,
        .VerticalAlignment = VerticalAlignment.Center,
        .Margin = New Thickness(0, 0, 16, 0)
    }
    Private ReadOnly LabTitle As New TextBlock With {
        .TextWrapping = TextWrapping.Wrap,
        .VerticalAlignment = VerticalAlignment.Center,
        .MaxWidth = 330
    }
    Private ReadOnly PanEditor As New Grid With {.VerticalAlignment = VerticalAlignment.Center}

    ''' <summary>
    ''' 标签行只放标题、徽标与编辑器；字段下方的说明小字按界面约定不渲染。
    ''' </summary>
    Public Sub New(label As String, editor As FrameworkElement,
                   Optional pills As IEnumerable(Of String) = Nothing)
        Margin = New Thickness(0, 0, 0, 10)
        RowDefinitions.Add(New RowDefinition With {.Height = GridLength.Auto})

        Dim hasLabel = Not String.IsNullOrWhiteSpace(label)
        Dim pillRow = BePill.BuildRow(pills)

        If hasLabel Then
            ColumnDefinitions.Add(New ColumnDefinition With {.Width = GridLength.Auto, .SharedSizeGroup = LabelGroup})
            ColumnDefinitions.Add(New ColumnDefinition With {.Width = New GridLength(1, GridUnitType.Star)})
            LabTitle.Text = label
            PanTitle.Children.Add(LabTitle)
            If pillRow IsNot Nothing Then PanTitle.Children.Add(pillRow)
            Children.Add(PanTitle)
            Grid.SetColumn(PanEditor, 1)
        Else
            ColumnDefinitions.Add(New ColumnDefinition With {.Width = New GridLength(1, GridUnitType.Star)})
            ColumnDefinitions.Add(New ColumnDefinition With {.Width = GridLength.Auto})
            If pillRow IsNot Nothing Then
                Grid.SetColumn(pillRow, 1)
                pillRow.Margin = New Thickness(8, 0, 0, 0)
                Children.Add(pillRow)
            End If
        End If

        PanEditor.Children.Add(editor)
        Children.Add(PanEditor)
    End Sub
End Class
