Imports Microsoft.Web.WebView2.Core
Imports Microsoft.Web.WebView2.Wpf

Partial Public Class FeatureWorkshopPage
    Inherits Grid

    Private Shared ReadOnly Home As New Uri("https://endfield.03250799.xyz/endfield/")
    Private Browser As WebView2CompositionControl
    Private OwnerWindow As Window
    Private Starting As Boolean

    Friend Sub New()
        InitializeComponent()
        AddHandler Loaded, AddressOf EnterWorkshop
        AddHandler BrowserButton.Click, Sub() BeActions.OpenExternal(CurrentPage().AbsoluteUri)
        AddHandler BackButton.Click, Sub()
            If Browser?.CoreWebView2?.CanGoBack Then Browser.CoreWebView2.GoBack()
        End Sub
        AddHandler RefreshButton.Click, AddressOf Refresh
    End Sub

    Private Async Sub EnterWorkshop(sender As Object, e As RoutedEventArgs)
        If OwnerWindow Is Nothing Then
            OwnerWindow = Window.GetWindow(Me)
            If OwnerWindow IsNot Nothing Then AddHandler OwnerWindow.Closed, AddressOf CloseWorkshop
        End If
        If Browser Is Nothing Then Await StartAsync()
    End Sub

    Private Shared Function OnSite(target As Uri) As Boolean
        Return target IsNot Nothing AndAlso target.IsAbsoluteUri AndAlso target.UserInfo = "" AndAlso
               target.Scheme = Home.Scheme AndAlso target.Host = Home.Host AndAlso target.Port = Home.Port AndAlso
               target.AbsolutePath.StartsWith(Home.AbsolutePath, StringComparison.Ordinal)
    End Function

    ' Preserve SPA routes in the browser, but never forward OAuth callbacks or session parameters.
    Private Function CurrentPage() As Uri
        Dim page = Browser?.Source
        If OnSite(page) AndAlso page.AbsolutePath = Home.AbsolutePath Then Return New Uri(Home, page.Fragment)
        Return Home
    End Function

    Private Shared Sub OpenLink(target As Uri)
        If target IsNot Nothing AndAlso target.UserInfo = "" AndAlso
           (target.Scheme = Uri.UriSchemeHttps OrElse target.Scheme = Uri.UriSchemeHttp) Then
            BeActions.OpenExternal(target.AbsoluteUri)
        End If
    End Sub

    Private Sub ShowStatus(message As String)
        StatusText.Text = TrSource(message)
        StatusPanel.Visibility = Visibility.Visible
    End Sub

    Private Async Sub Refresh(sender As Object, e As RoutedEventArgs)
        If Starting Then Return
        If StatusPanel.Visibility = Visibility.Visible OrElse Browser?.CoreWebView2 Is Nothing Then
            DisposeView()
            Await StartAsync()
        Else
            Browser.CoreWebView2.Reload()
        End If
    End Sub

    Private Async Function StartAsync() As Task
        If Starting OrElse Not IsLoaded Then Return
        Starting = True
        RefreshButton.IsEnabled = False
        ShowStatus("正在加载创意工坊…")
        Try
            Dim view As New WebView2CompositionControl()
            Browser = view
            BrowserHost.Children.Add(view)
            Dim profile = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
                                       "BetterEndfieldNext", "WorkshopWebView")
            Dim webEnvironment = Await CoreWebView2Environment.CreateAsync(Nothing, profile)
            If Browser IsNot view Then Return
            Await view.EnsureCoreWebView2Async(webEnvironment)
            If Browser IsNot view Then Return
            Dim core = view.CoreWebView2
            core.Settings.AreHostObjectsAllowed = False
            core.Settings.IsWebMessageEnabled = False
            core.Settings.IsStatusBarEnabled = False
            AddHandler core.PermissionRequested, Sub(s, args) args.State = CoreWebView2PermissionState.Deny
            AddHandler core.HistoryChanged, Sub()
                If Browser Is view Then BackButton.IsEnabled = core.CanGoBack
            End Sub
            AddHandler core.NavigationStarting, Sub(s, args)
                Dim target As Uri = Nothing
                If Uri.TryCreate(args.Uri, UriKind.Absolute, target) Then
                    If OnSite(target) Then Return
                    ' GitHub authorization must return to the same WebView cookie store.
                    If target.Scheme = "https" AndAlso target.Host = "github.com" AndAlso
                       target.IsDefaultPort AndAlso target.UserInfo = "" AndAlso
                       (target.AbsolutePath.StartsWith("/login", StringComparison.Ordinal) OrElse
                        view.Source?.Host = "github.com") Then Return
                End If
                args.Cancel = True
                If args.IsUserInitiated Then OpenLink(target)
            End Sub
            AddHandler core.NewWindowRequested, Sub(s, args)
                args.Handled = True
                Dim target As Uri = Nothing
                If Not args.IsUserInitiated OrElse Not Uri.TryCreate(args.Uri, UriKind.Absolute, target) Then Return
                If OnSite(target) Then
                    ' Hosted downloads keep the signed-in WebView session.
                    core.Navigate(target.AbsoluteUri)
                Else
                    OpenLink(target)
                End If
            End Sub
            AddHandler core.NavigationCompleted, Sub(s, args)
                If Browser IsNot view Then Return
                If args.IsSuccess Then
                    StatusPanel.Visibility = Visibility.Collapsed
                ElseIf StatusPanel.Visibility = Visibility.Visible OrElse
                       (args.WebErrorStatus <> CoreWebView2WebErrorStatus.OperationCanceled AndAlso
                        args.WebErrorStatus <> CoreWebView2WebErrorStatus.ConnectionAborted) Then
                    ShowStatus("工坊加载失败，请刷新或用系统浏览器打开。")
                End If
            End Sub
            AddHandler core.ProcessFailed, Sub(s, args)
                If Browser Is view AndAlso (args.ProcessFailedKind = CoreWebView2ProcessFailedKind.BrowserProcessExited OrElse
                                             args.ProcessFailedKind = CoreWebView2ProcessFailedKind.RenderProcessExited) Then
                    BackButton.IsEnabled = False
                    ShowStatus("工坊加载失败，请刷新或用系统浏览器打开。")
                End If
            End Sub
            core.Navigate(Home.AbsoluteUri)
        Catch ex As Exception
            DisposeView()
            ShowStatus("无法启动 WebView2，请用系统浏览器打开。")
        Finally
            Starting = False
            RefreshButton.IsEnabled = True
        End Try
    End Function

    Private Sub DisposeView()
        Dim old = Browser
        Browser = Nothing
        BackButton.IsEnabled = False
        BrowserHost.Children.Clear()
        old?.Dispose()
    End Sub

    Private Sub CloseWorkshop(sender As Object, e As EventArgs)
        RemoveHandler OwnerWindow.Closed, AddressOf CloseWorkshop
        OwnerWindow = Nothing
        DisposeView()
    End Sub
End Class
