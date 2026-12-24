Partial Public Class FeatureWorkshopPage
    Inherits Grid

    Private Const DomainUrl As String = "https://endfield.03250799.xyz/endfield/"

    Friend Sub New()
        InitializeComponent()
        DomainUrlBox.Text = DomainUrl
        AddHandler DomainOpenButton.Click, Sub(sender, e) BeActions.OpenExternal(DomainUrl)
        AddHandler DomainCopyButton.Click, Sub(sender, e) Copy(DomainUrl, DomainCopyButton)
    End Sub

    ''' <summary>模块页统一接口：这一页没有后端数据要拉。</summary>
    Friend Function LoadAsync() As Task
        Return Task.CompletedTask
    End Function

    ''' <summary>复制成功后按钮短暂显示「已复制」再还原；剪贴板被占用时提示手动复制（地址本身可手动选中）。</summary>
    Private Async Sub Copy(url As String, button As Button)
        Try
            Clipboard.SetText(url)
            button.Content = TrSource("已复制")
            Await Task.Delay(1500)
            button.Content = TrSource("复制")
        Catch ex As Exception
            Hint(TrSource("剪贴板被占用，请手动选中地址复制。"), HintType.Red)
        End Try
    End Sub
End Class
