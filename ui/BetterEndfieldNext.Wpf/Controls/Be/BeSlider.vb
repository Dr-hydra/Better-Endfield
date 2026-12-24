Imports System.Globalization
Imports System.Windows.Threading

''' <summary>
''' 带数值回显的滑块：<c>MySlider</c> + 右侧数值文本。
''' <para>
''' QING 的 <c>MySlider</c> 只有整数 <c>Value</c> / <c>MaxValue</c>，没有最小值与步长。
''' 这里不改上游，而是把 <c>[Min, Max, Step]</c> 映射到整数档位：
''' <c>MaxValue = (Max - Min) / Step</c>、<c>Value = (v - Min) / Step</c>，档位与原值一一对应、无精度损失。
''' </para>
''' </summary>
Public Class BeSlider
    Inherits Grid

    ''' <summary>用户停止拖动约 220ms 后触发，参数为要写进配置的数值。</summary>
    Public Event ValueCommitted(value As Double)

    Public Property IsLive As Boolean
    Private ReadOnly Slider As MySlider
    Private ReadOnly LabValue As New TextBlock With {
        .MinWidth = 62,
        .VerticalAlignment = VerticalAlignment.Center
    }
    Private ReadOnly CommitDelay As New DispatcherTimer With {.Interval = TimeSpan.FromMilliseconds(220)}
    Private ReadOnly Breakpoint As Double
    Private ReadOnly UpperStep As Double
    Private ReadOnly LowerSteps As Integer
    Private ReadOnly Minimum As Double
    Private ReadOnly StepSize As Double
    Private ReadOnly NumberFormat As String
    Private ReadOnly Unit As String
    Private SavedIndex As Integer
    Private Suppress As Boolean

    ''' <summary>
    ''' 界面用<b>百分比整数</b>（如 0~100 步长 5）而配置存<b>小数</b>（0~1）时的换算倍率。
    ''' <c>ratio-percent</c> 就是这个标记：Min/Max/Step 一律按<b>界面值</b>给，
    ''' 读出来时乘 100、提交时除 100。
    ''' </summary>
    Private ReadOnly PercentScale As Double

    Public Sub New(minimum As Double, maximum As Double, stepSize As Double, current As Double, unit As String, Optional breakpoint As Double? = Nothing, Optional upperStep As Double? = Nothing)
        Me.Minimum = minimum
        Me.StepSize = If(stepSize > 0, stepSize, 1)
        Me.Unit = If(unit, "")
        PercentScale = If(Me.Unit = "ratio-percent", 100.0, 1.0)
        NumberFormat = If(Math.Abs(Me.StepSize - Math.Round(Me.StepSize)) < 0.0000001, "0", "0.####")

        ColumnDefinitions.Add(New ColumnDefinition With {.Width = New GridLength(1, GridUnitType.Star)})
        ColumnDefinitions.Add(New ColumnDefinition With {.Width = GridLength.Auto})

        Me.Breakpoint = breakpoint.GetValueOrDefault(maximum)
        LowerSteps = Math.Max(1, CInt(Math.Round((Me.Breakpoint - minimum) / Me.StepSize)))
        Me.UpperStep = upperStep.GetValueOrDefault(Me.StepSize)
        Slider = New MySlider With {
            .MaxValue = LowerSteps + CInt(Math.Round((maximum - Me.Breakpoint) / Me.UpperStep)),
            .VerticalAlignment = VerticalAlignment.Center
        }
        Slider.GetHintText = Function(index As Integer) FormatValue(index)
        Dim readout As New Border With {.Child = LabValue, .Margin = New Thickness(12, 0, 0, 0)}
        readout.SetResourceReference(StyleProperty, "UiSliderReadout")
        LabValue.SetResourceReference(TextBlock.TextAlignmentProperty, "UiSliderValueAlignment")
        Grid.SetColumn(readout, 1)
        Children.Add(Slider)
        Children.Add(readout)

        AddHandler Slider.Change, Sub(sender, user) OnSliderChanged()
        AddHandler CommitDelay.Tick, Sub(sender, e) CommitPending()

        ApplyValue(current)
    End Sub

    ''' <summary>当前滑块对应的<b>界面</b>数值（ratio-percent 时是百分比整数）。</summary>
    Public ReadOnly Property Value As Double
        Get
            Return ValueAt(Slider.Value)
        End Get
    End Property

    ''' <summary>要写进配置的<b>存储</b>数值：ratio-percent 时把界面百分比除回小数。</summary>
    Public ReadOnly Property StoredValue As Double
        Get
            Return Math.Round(Value / PercentScale, 8)
        End Get
    End Property

    ''' <summary>不触发提交事件地把滑块设到指定<b>存储</b>数值。</summary>
    Public Sub ApplyValue(value As Double)
        CommitDelay.Stop()
        Suppress = True
        Try
            Dim shown = value * PercentScale
            Dim position = If(shown > Breakpoint AndAlso UpperStep > 0,
                              LowerSteps + (shown - Breakpoint) / UpperStep, (shown - Minimum) / StepSize)
            Slider.Value = Math.Clamp(CInt(Math.Round(position)), 0, Slider.MaxValue)
            SavedIndex = Slider.Value
            LabValue.Text = FormatValue(Slider.Value)
        Finally
            Suppress = False
        End Try
    End Sub

    ''' <summary>提交失败时把滑块退回上一次成功保存的档位。</summary>
    Public Sub Revert()
        Suppress = True
        Try
            Slider.Value = SavedIndex
            LabValue.Text = FormatValue(Slider.Value)
        Finally
            Suppress = False
        End Try
    End Sub

    ''' <summary>提交成功后记住当前档位。</summary>
    Public Sub Accept()
        SavedIndex = Slider.Value
    End Sub

    Private Sub OnSliderChanged()
        LabValue.Text = FormatValue(Slider.Value)
        If Suppress OrElse Not Slider.IsLoaded Then Return
        CommitDelay.Stop()
        If IsLive Then
            CommitPending()
        Else
            CommitDelay.Start()
        End If
    End Sub

    Private Sub CommitPending()
        CommitDelay.Stop()
        If SavedIndex = Slider.Value Then Return
        RaiseEvent ValueCommitted(StoredValue)
    End Sub

    '可选的分段步长让常用值拥有更长的拖动区间。
    Private Function ValueAt(index As Integer) As Double
        Return Math.Round(If(index <= LowerSteps, Minimum + index * StepSize,
                             Breakpoint + (index - LowerSteps) * UpperStep), 8)
    End Function

    Private Function FormatValue(index As Integer) As String
        Dim number = ValueAt(index)
        Dim text = number.ToString(NumberFormat, CultureInfo.CurrentCulture)
        If Unit = "ratio-percent" Then Return text & "%"
        Return If(String.IsNullOrEmpty(Unit), text, text & Unit)
    End Function
End Class
