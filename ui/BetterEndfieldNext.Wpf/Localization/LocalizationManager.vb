Imports System.Globalization
Imports System.ComponentModel
Imports System.Text.RegularExpressions

Public Module LocalizationManager

    Private IsElementTranslationRegistered As Boolean
    ' Author-provided text can coincide with a UI label or a translated prefix.
    Friend ReadOnly PreserveUserTextProperty As DependencyProperty =
        DependencyProperty.RegisterAttached("PreserveUserText", GetType(Boolean), GetType(LocalizationManager), New PropertyMetadata(False))
    Private ReadOnly TranslationWatcherProperty As DependencyProperty =
        DependencyProperty.RegisterAttached("TranslationWatcher", GetType(Boolean), GetType(LocalizationManager), New PropertyMetadata(False))
    Private SourcePrefixTranslations As New List(Of KeyValuePair(Of String, String))
    Private ReadOnly LocalizablePropertyNames As String() = {"Text", "Title", "Info", "HintText"}

    Public Const SimplifiedChineseLanguage As String = "zh-CN"
    Public Const EnglishLanguage As String = "en-US"

    Public ReadOnly Property CurrentLanguage As String

    Public ReadOnly Property IsEnglish As Boolean
        Get
            Return String.Equals(CurrentLanguage, EnglishLanguage, StringComparison.OrdinalIgnoreCase)
        End Get
    End Property

    Public Sub Initialize()
        ' 与 Host 读取同一份偏好，首次覆盖安装即可沿用旧版语言。
        Dim ConfiguredLanguage = BetterEndfieldNext.Core.Services.DesktopStartup.SavedLanguage()
        _CurrentLanguage = ResolveLanguage(ConfiguredLanguage, CultureInfo.CurrentUICulture)
        Lang = _CurrentLanguage.Replace("-", "_")

        Dim UiCulture As New CultureInfo(_CurrentLanguage)
        CultureInfo.DefaultThreadCurrentUICulture = UiCulture
        Thread.CurrentThread.CurrentUICulture = UiCulture
        Try
            LoadResourceDictionary(_CurrentLanguage)
        Catch ex As IOException
            ' 页面本身已有中文文案。资源缺失时保留原文，不阻塞窗口启动。
            Trace.TraceWarning(ex.Message)
            Return
        End Try
        RegisterElementTranslation()
    End Sub

    Public Function ResolveLanguage(ConfiguredLanguage As String, SystemCulture As CultureInfo) As String
        If String.Equals(ConfiguredLanguage, SimplifiedChineseLanguage, StringComparison.OrdinalIgnoreCase) Then Return SimplifiedChineseLanguage
        If String.Equals(ConfiguredLanguage, EnglishLanguage, StringComparison.OrdinalIgnoreCase) Then Return EnglishLanguage

        Dim CultureName = If(SystemCulture?.Name, "")
        If CultureName.StartsWith("zh", StringComparison.OrdinalIgnoreCase) Then Return SimplifiedChineseLanguage
        Return EnglishLanguage
    End Function

    Public Function Tr(Key As String, Optional Fallback As String = Nothing) As String
        Dim ResourceKey = If(Key.StartsWith("Loc.", StringComparison.Ordinal), Key, "Loc." & Key)
        Dim Value = Application.Current?.TryFindResource(ResourceKey)
        If Value IsNot Nothing Then Return Value.ToString()
        Return If(Fallback, Key)
    End Function

    Public Function TrFormat(Key As String, ParamArray Arguments As Object()) As String
        Return String.Format(CultureInfo.CurrentCulture, Tr(Key), Arguments)
    End Function

    ' Host 的显示语言可能与 WPF 不同。角色名按界面语言读取，缺少译名时沿用中文名。
    Friend Function LocalizedCharacterName(id As String, fallback As String) As String
        Dim label As String = Nothing
        If IsEnglish Then BetterEndfieldNext.Core.Models.CharacterNameCatalog.English.TryGetValue(id, label)
        If label Is Nothing Then BetterEndfieldNext.Core.Models.CharacterNameCatalog.Chinese.TryGetValue(id, label)
        Return If(label, fallback)
    End Function

    Public Function TrSource(SourceText As String) As String
        If Not IsEnglish OrElse String.IsNullOrEmpty(SourceText) Then Return SourceText
        Dim Value = Application.Current?.TryFindResource("Loc.Source." & SourceText)
        If Value IsNot Nothing Then Return Value.ToString()

        For Each PrefixTranslation In SourcePrefixTranslations
            If Not SourceText.StartsWith(PrefixTranslation.Key, StringComparison.Ordinal) Then Continue For
            Return PrefixTranslation.Value & TrSource(SourceText.Substring(PrefixTranslation.Key.Length))
        Next
        Return TranslateStructuredSource(SourceText)
    End Function

    ''' <summary>
    ''' 兜底翻译：把带动态数字的整句按 <c>Loc.Pattern.*</c> 模板重组。
    ''' 没有匹配的模式时原样返回中文，由英文资源表补齐后再启用。
    ''' </summary>
    Private Function TranslateStructuredSource(SourceText As String) As String
        Return SourceText
    End Function

    Private Sub RegisterElementTranslation()
        If IsElementTranslationRegistered OrElse Not IsEnglish Then Return
        IsElementTranslationRegistered = True
        EventManager.RegisterClassHandler(GetType(FrameworkElement), FrameworkElement.LoadedEvent,
                                          New RoutedEventHandler(AddressOf Element_Loaded), True)
    End Sub

    Private Sub Element_Loaded(Sender As Object, e As RoutedEventArgs)
        Dim Element = TryCast(Sender, FrameworkElement)
        If Element Is Nothing Then Return
        PrepareElement(Element)
    End Sub

    Public Sub TranslateVisualTree(Root As DependencyObject)
        If Not IsEnglish OrElse Root Is Nothing Then Return
        Dim Pending As New Stack(Of DependencyObject)()
        Dim Visited As New HashSet(Of DependencyObject)()
        Pending.Push(Root)

        While Pending.Count > 0
            Dim Current = Pending.Pop()
            If Current Is Nothing OrElse Not Visited.Add(Current) Then Continue While

            Dim Element = TryCast(Current, FrameworkElement)
            If Element IsNot Nothing Then
                If TypeOf Element Is Control Then DirectCast(Element, Control).ApplyTemplate()
                PrepareElement(Element)
            End If

            For Each Child In LogicalTreeHelper.GetChildren(Current).OfType(Of DependencyObject)()
                Pending.Push(Child)
            Next
            Try
                For Index = 0 To VisualTreeHelper.GetChildrenCount(Current) - 1
                    Pending.Push(VisualTreeHelper.GetChild(Current, Index))
                Next
            Catch Ex As InvalidOperationException
                ' Content elements can appear in the logical tree without being visual nodes.
            End Try
        End While
    End Sub

    ' WPF 会跳过没有 Loaded 订阅的子树。首次装入页面时补齐静态标签，
    ' 不改写绑定、动态资源、输入框或后续由用户填入的内容。
    Friend Sub TranslatePageLabels(root As FrameworkElement)
        If Not IsEnglish OrElse CBool(root.GetValue(LabelsTranslatedProperty)) Then Return
        root.SetValue(LabelsTranslatedProperty, True)
        TranslateLabels(root)
    End Sub

    Private ReadOnly LabelsTranslatedProperty As DependencyProperty =
        DependencyProperty.RegisterAttached("LabelsTranslated", GetType(Boolean), GetType(LocalizationManager), New PropertyMetadata(False))

    Private Sub TranslateLabels(element As DependencyObject)
        If CBool(element.GetValue(PreserveUserTextProperty)) Then Return
        If TypeOf element Is TextBlock Then
            TranslateLiteral(element, TextBlock.TextProperty)
        ElseIf TypeOf element Is MyCheckBox Then
            TranslateLiteral(element, MyCheckBox.TextProperty)
        ElseIf TypeOf element Is ContentControl Then
            TranslateLiteral(element, ContentControl.ContentProperty)
        End If
        For Each child In LogicalTreeHelper.GetChildren(element).OfType(Of FrameworkElement)()
            TranslateLabels(child)
        Next
    End Sub

    Private Sub TranslateLiteral(element As DependencyObject, prop As DependencyProperty)
        Dim source = TryCast(element.ReadLocalValue(prop), String)
        If String.IsNullOrEmpty(source) Then Return
        Dim translated = TrSource(source)
        If translated <> source Then element.SetCurrentValue(prop, translated)
    End Sub

    Private Sub PrepareElement(Element As FrameworkElement)
        If CBool(Element.GetValue(PreserveUserTextProperty)) Then Return
        TranslateElement(Element)
        If Not CBool(Element.GetValue(TranslationWatcherProperty)) Then
            Element.SetValue(TranslationWatcherProperty, True)
            If TypeOf Element Is TextBlock Then
                Dim Descriptor = DependencyPropertyDescriptor.FromProperty(TextBlock.TextProperty, GetType(TextBlock))
                Descriptor?.AddValueChanged(Element, Sub() TranslateTextBlock(DirectCast(Element, TextBlock)))
            End If
            Dim ToolTipDescriptor = DependencyPropertyDescriptor.FromProperty(FrameworkElement.ToolTipProperty, GetType(FrameworkElement))
            ToolTipDescriptor?.AddValueChanged(Element, Sub() TranslateToolTip(Element))
        End If
    End Sub

    Private Sub TranslateElement(Element As FrameworkElement)
        TranslateStringProperties(Element)
        If TypeOf Element Is TextBlock Then TranslateTextBlock(DirectCast(Element, TextBlock))
        If TypeOf Element Is Window Then
            Dim Target = DirectCast(Element, Window)
            Target.Title = TrSource(Target.Title)
        End If
        If TypeOf Element Is HeaderedContentControl Then
            Dim Target = DirectCast(Element, HeaderedContentControl)
            If TypeOf Target.Header Is String Then Target.Header = TrSource(Target.Header.ToString())
        End If
        If TypeOf Element Is ContentControl Then
            Dim Target = DirectCast(Element, ContentControl)
            If TypeOf Target.Content Is String Then Target.Content = TrSource(Target.Content.ToString())
        End If
        TranslateToolTip(Element)
    End Sub

    Private Sub TranslateStringProperties(Element As FrameworkElement)
        For Each PropertyName In LocalizablePropertyNames
            Try
                Dim TargetProperty = Element.GetType().GetProperty(PropertyName)
                If TargetProperty Is Nothing OrElse TargetProperty.PropertyType IsNot GetType(String) OrElse
                   Not TargetProperty.CanRead OrElse Not TargetProperty.CanWrite OrElse TargetProperty.GetIndexParameters().Length > 0 Then Continue For

                Dim CurrentText = TryCast(TargetProperty.GetValue(Element), String)
                Dim Translated = TrSource(CurrentText)
                If Not String.Equals(Translated, CurrentText, StringComparison.Ordinal) Then TargetProperty.SetValue(Element, Translated)
            Catch Ex As Exception
                ' A custom control may expose a transient or template-backed property; its inner TextBlock is translated separately.
            End Try
        Next
    End Sub

    Private Sub TranslateTextBlock(Target As TextBlock)
        Dim Translated = TrSource(Target.Text)
        If Not String.Equals(Translated, Target.Text, StringComparison.Ordinal) Then Target.Text = Translated
    End Sub

    Private Sub TranslateToolTip(Target As FrameworkElement)
        If TypeOf Target.ToolTip IsNot String Then Return
        Dim Translated = TrSource(Target.ToolTip.ToString())
        If Not String.Equals(Translated, Target.ToolTip.ToString(), StringComparison.Ordinal) Then Target.ToolTip = Translated
    End Sub

    Private Sub LoadResourceDictionary(Language As String)
        Dim assemblyName = GetType(LocalizationManager).Assembly.GetName().Name
        Dim LocalizationDictionary As New ResourceDictionary With {
            .Source = New Uri($"/{assemblyName};component/Localization/Strings.{Language}.xaml", UriKind.Relative)
        }
        Dim Dictionaries = Application.Current.Resources.MergedDictionaries
        For Index = Dictionaries.Count - 1 To 0 Step -1
            Dim SourceText = Dictionaries(Index).Source?.OriginalString
            If SourceText IsNot Nothing AndAlso SourceText.Contains("Localization/Strings.", StringComparison.OrdinalIgnoreCase) Then
                Dictionaries.RemoveAt(Index)
            End If
        Next

        Dictionaries.Insert(0, LocalizationDictionary)
        SourcePrefixTranslations = LocalizationDictionary.Keys.Cast(Of Object)().
            Select(Function(Key) Key.ToString()).
            Where(Function(Key) Key.StartsWith("Loc.Prefix.", StringComparison.Ordinal)).
            Select(Function(Key) New KeyValuePair(Of String, String)(Key.Substring("Loc.Prefix.".Length), LocalizationDictionary(Key).ToString())).
            OrderByDescending(Function(Item) Item.Key.Length).
            ToList()
    End Sub

End Module
