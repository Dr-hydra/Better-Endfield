' 用固定像素切角，宽按钮与紧凑按钮保持相同斜率。
Public Class CutBorder
    Inherits Border

    Public Shared ReadOnly CutProperty As DependencyProperty =
        DependencyProperty.Register(NameOf(Cut), GetType(Double), GetType(CutBorder),
            New FrameworkPropertyMetadata(0.0, FrameworkPropertyMetadataOptions.AffectsArrange))

    Public Property Cut As Double
        Get
            Return CDbl(GetValue(CutProperty))
        End Get
        Set(value As Double)
            SetValue(CutProperty, value)
        End Set
    End Property

    Protected Overrides Function GetLayoutClip(slotSize As Size) As Geometry
        Dim w = RenderSize.Width, h = RenderSize.Height
        Dim n = Math.Min(Cut, Math.Min(w, h) / 2)
        Dim clip = MyBase.GetLayoutClip(slotSize)
        If n <= 0 Then Return clip
        Dim shape As New StreamGeometry()
        Using ctx = shape.Open()
            ctx.BeginFigure(New Point(), True, True)
            ctx.PolyLineTo({New Point(w, 0), New Point(w, h - n), New Point(w - n, h), New Point(0, h)}, True, False)
        End Using
        shape.Freeze()
        If clip Is Nothing Then Return shape
        Return New CombinedGeometry(GeometryCombineMode.Intersect, shape, clip)
    End Function
End Class

' 从既有英文词条取得栏目名。用户的包名和动态标题没有词条时不加副标题。
Public Class SectionCaption
    Implements IValueConverter

    Private Shared ReadOnly English As New Lazy(Of ResourceDictionary)(
        Function() New ResourceDictionary With {
            .Source = New Uri("/BetterEndfieldNext;component/Localization/Strings.en-US.xaml", UriKind.Relative)})

    Public Function Convert(value As Object, targetType As Type, parameter As Object, culture As CultureInfo) As Object Implements IValueConverter.Convert
        Dim title = TryCast(value, String)
        If String.IsNullOrEmpty(title) Then Return ""
        Dim label = If(IsEnglish, title, TryCast(English.Value("Loc.Source." & title), String))
        If String.IsNullOrEmpty(label) OrElse label.Length > 34 Then Return ""
        Return CStr(parameter) & label.ToUpperInvariant()
    End Function

    Public Function ConvertBack(value As Object, targetType As Type, parameter As Object, culture As CultureInfo) As Object Implements IValueConverter.ConvertBack
        Return Binding.DoNothing
    End Function
End Class
