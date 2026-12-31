Imports BetterEndfieldNext.Core.Services

Public Class PclLogger
    Inherits FileLogger

    Private Const FeedbackPrompt As String = "是否要反馈此问题？反馈时请附上日志文件。" & vbCrLf &
                                             "你可以前往 GitHub Issues，或加入 QQ 群 851586605 进行反馈。"

    Protected Shared Function FilterAccessToken(Raw As String, FilterChar As Char) As String
        If Raw Is Nothing Then Return Nothing
        Return DiagnosticLogs.Redact(Raw)
    End Function

    Protected Shared Function FilterUserName(Raw As String, FilterChar As Char) As String
        If Raw Is Nothing Then Return Nothing
        Dim UserName = Environment.UserName
        If String.IsNullOrWhiteSpace(UserName) Then Return Raw
        Return Raw.Replace(UserName, New String(FilterChar, Math.Min(UserName.Length, 8)))
    End Function

    ''' <inheritdoc/>
    Public Overrides Function Format(Text As String, Level As LogLevel, FilePath As String, Ex As Exception) As String
        Text = MyBase.Format(Text, Level, FilePath, Ex)
        Text = FilterUserName(FilterAccessToken(Text, "*"c), "*"c)
        Return Text
    End Function

    ''' <inheritdoc/>
    Public Overrides Sub HandleBehavior(RawMessage As String, FormattedMessage As String, Behavior As LogBehavior, Ex As Exception)
        If IsProgramEnding Then Return
        MyBase.HandleBehavior(RawMessage, FormattedMessage, Behavior, Ex)
        Dim BriefText = If(Ex Is Nothing, RawMessage, If(RawMessage Is Nothing, "", $"{RawMessage}：") & Ex.GetDisplay(False))
        BriefText = FilterUserName(FilterAccessToken(BriefText, "*"c), "*"c)
        Dim DetailText = If(Ex Is Nothing, RawMessage, If(RawMessage Is Nothing, "", $"{RawMessage}：") & Ex.GetDisplay(True))
        DetailText = FilterUserName(FilterAccessToken(DetailText, "*"c), "*"c)
        Select Case Behavior
            Case LogBehavior.None
                '啥也不干
            Case LogBehavior.ToastIfDebug
                If BuildType = BuildTypes.Debug OrElse ModeDebug Then Hint("[调试模式] " & BriefText, HintType.Blue, False)
            Case LogBehavior.Toast
                Hint(BriefText, HintType.Red, False)
            Case LogBehavior.Alert
                MyMsgBox(DetailText, "错误", IsWarn:=True)
            Case LogBehavior.AlertThenFeedback
                If MyMsgBox(DetailText & vbCrLf & vbCrLf & FeedbackPrompt, "错误", "进行反馈", "暂不反馈", IsWarn:=True) = 1 Then Feedback(False, True)
            Case LogBehavior.AlertThenCrash
                '先同步落盘：这条路径会强退进程，StreamWriter 的缓冲会全丢，
                '不在这里写就永远拿不到栈。
                WriteDiagnostic("AlertThenCrash", DetailText, Ex)
                Static FirstTrigger As Boolean = True
                Static LastToastTick As Long = 0
                If FirstTrigger Then
                    '首次触发
                    FirstTrigger = False
                    If MsgBox(DetailText & vbCrLf & vbCrLf & FeedbackPrompt, MsgBoxStyle.Critical + MsgBoxStyle.YesNo, "错误") = MsgBoxResult.Yes Then Feedback(False, True)
                Else
                    '上游原实现是「再次触发直接使程序崩溃」——表现为无弹窗、无日志的静默闪退。
                    '一个 50ms 时钟或动画帧只要抛两次异常，整个界面就没了，且完全不可诊断。
                    '这里改成限频提示后继续运行；根因靠 logs/crash.log 定位。
                    Dim NowTick = GetTimeMs()
                    If NowTick - LastToastTick > 30000 Then
                        LastToastTick = NowTick
                        Hint(BriefText, HintType.Red, False)
                    End If
                End If
        End Select
    End Sub

    Private Shared ReadOnly DiagnosticLock As New Object()
    Private Shared ExitRecorded As Boolean

    Friend Shared Sub WriteDiagnostic(source As String, detail As String, ex As Exception, Optional normalExit As Boolean = False)
        Try
            SyncLock DiagnosticLock
                If normalExit AndAlso ExitRecorded Then Return
                If Logger.Instance.MinLevel > If(normalExit, LogLevel.Info, LogLevel.Error) Then Return
                Dim folder = DiagnosticLogs.Folder
                IO.Directory.CreateDirectory(folder)
                Dim path = IO.Path.Combine(folder, If(normalExit, "exit.log", "crash.log"))
                Dim severity = If(normalExit, "INFO", "ERROR")
                Dim message = $"{DateTime.Now:yyyy-MM-dd HH:mm:ss.fff} [{severity}] [manager] [tid={Environment.CurrentManagedThreadId}] pid={Environment.ProcessId} {source}" &
                              Environment.NewLine & detail & Environment.NewLine & If(ex?.ToString(), "")
                message = FilterUserName(FilterAccessToken(message, "*"c), "*"c)
                If message.Length > 65536 Then message = message.Substring(0, 65536) & "…"
                If IO.File.Exists(path) AndAlso New IO.FileInfo(path).Length >= 1024 * 1024 Then
                    IO.File.Move(path, path & ".1", True)
                End If
                IO.File.AppendAllText(path, message & Environment.NewLine)
                If normalExit Then ExitRecorded = True
            End SyncLock
        Catch
            ' Failure to persist an exit marker must never interrupt shutdown.
        End Try
    End Sub

End Class

Public Class BetterEndfieldGuiLogger
    Inherits PclLogger

    Public Overrides Sub Init()
        ' The shared writer owns batching, rotation, masking and export.
    End Sub

    Public Shared Function ConfiguredLevel() As LogLevel
        Dim level As LogLevel
        If System.Enum.TryParse(DiagnosticLogs.ManagerLevel, True, level) Then Return level
        Return LogLevel.Info
    End Function

    Public Shared Sub Reload()
        DiagnosticLogs.Reload()
        Logger.Instance.MinLevel = ConfiguredLevel()
    End Sub

    Public Overrides Function Format(Text As String, Level As LogLevel, FilePath As String, Ex As Exception) As String
        Dim source = PathUtils.GetLastPart(FilePath).BeforeFirst(".")
        Return $"[{source}] " & FilterUserName(If(Text, ""), "*"c)
    End Function

    Protected Overrides Sub Publish(entry As LogEntry)
        DiagnosticLogs.Write(entry.Level.ToString().ToLowerInvariant(), entry.message)
    End Sub
End Class
