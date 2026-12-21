Imports System.Diagnostics

''' <summary>
''' 创意工坊：直连与域名两个固定入口。
''' <para>
''' 分区层级与字段对齐 WinUI3 版 <c>Views/WorkshopPage</c>。两个地址都是常量
''' （与创意工坊服务器 vps 的 <c>8443</c> 外网入口一致），不读后端配置。
''' </para>
''' </summary>
Partial Public Class FeatureWorkshopPage
    Inherits Grid

    Private Const DirectUrl As String = "https://146.235.16.65:8443/endfield/"
    Private Const DomainUrl As String = "https://endfield.03250799.xyz/endfield/"

    Friend Sub New()
        InitializeComponent()
        DirectUrlBox.Text = DirectUrl
        DomainUrlBox.Text = DomainUrl
        AddHandler DirectOpenButton.Click, Sub(sender, e) Open(DirectUrl)
        AddHandler DomainOpenButton.Click, Sub(sender, e) Open(DomainUrl)
        AddHandler DirectCopyButton.Click, Sub(sender, e) Copy(DirectUrl, DirectCopyButton)
        AddHandler DomainCopyButton.Click, Sub(sender, e) Copy(DomainUrl, DomainCopyButton)
    End Sub

    ''' <summary>模块页统一接口：这一页没有后端数据要拉。</summary>
    Friend Function LoadAsync() As Task
        Return Task.CompletedTask
    End Function

    Private Shared Sub Open(url As String)
        Try
            Process.Start(New ProcessStartInfo(url) With {.UseShellExecute = True})
        Catch ex As Exception
            Hint("无法打开浏览器：" & ex.Message, HintType.Red)
        End Try
    End Sub

    ''' <summary>复制成功后按钮短暂显示「已复制」再还原；剪贴板被占用时静默忽略（地址本身可手动选中）。</summary>
    Private Async Sub Copy(url As String, button As MyButton)
        Try
            Clipboard.SetText(url)
            button.Text = "已复制"
            Await Task.Delay(1500)
            button.Text = "复制"
        Catch ex As Exception
            Hint("剪贴板被占用，请手动选中地址复制。", HintType.Red)
        End Try
    End Sub
End Class
