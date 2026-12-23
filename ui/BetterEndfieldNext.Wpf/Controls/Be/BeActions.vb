''' <summary>
''' 全局共用的文案与链接常量（QQ 群、免责声明正文等）。
''' </summary>
Public NotInheritable Class BeActions

    Public Const QqGroupNumber As String = "851586605"

    ''' <summary>与 WinUI3 版一致的免责声明正文。</summary>
    Public Shared ReadOnly DisclaimerParagraphs As String() = {
        "本软件会将本机代码注入游戏进程，并在运行时修改模型、动画和语音资源选择。",
        "可能的风险包括游戏崩溃、存档或配置异常、更新后失效，以及被游戏安全或反作弊系统识别。使用在线账号可能产生账号限制风险。",
        "本项目为非官方实验工具，与鹰角网络、峘形山工作室及 GRYPHLINE 无关，也不提供任何形式的担保。请自行备份重要数据，遵守游戏服务条款，并自行承担使用后果。",
        "本软件不负责停用或绕过反作弊组件；游戏更新后如签名不匹配，相关 Hook 应停止使用，等待适配。"
    }

    ''' <summary>
    ''' 战斗数据与寻访共用的 TOY 入口，仅在默认浏览器打开，不附带本地记录。
    ''' </summary>
    Public Const ToyAnalysisUrl As String = "https://www.bilibili.com/toy/endfield/index.html"

    Public Shared Sub OpenExternal(target As String)
        Try
            Process.Start(New ProcessStartInfo(target) With {.UseShellExecute = True})
        Catch ex As Exception
            Hint(ex.Message, HintType.Red)
        End Try
    End Sub

    Private Sub New()
    End Sub
End Class
