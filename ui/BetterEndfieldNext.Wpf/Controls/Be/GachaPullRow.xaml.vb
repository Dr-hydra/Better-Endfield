Imports BetterEndfieldNext.Core.Models

Partial Public Class GachaPullRow
    Inherits Grid

    Friend Sub New(backend As DesktopRpc, star As GachaSnapshotStar)
        Me.New(TrSource(star.Name), star.Pity, star.CarryPity, star.IsFree)
        Dim id = star.ItemId
        If Not String.IsNullOrEmpty(id) Then
            If id.StartsWith("chr_", StringComparison.OrdinalIgnoreCase) Then LabelText.Text = LocalizedCharacterName(id, LabelText.Text)
            AddHandler Icon.Loaded, Async Sub()
                If Icon.Source Is Nothing Then Icon.Source = Await backend.GetIconAsync(id)
            End Sub
        End If
        LabelText.ToolTip = LabelText.Text
        If Not star.IsFree Then
            Badge.Visibility = Visibility.Visible
            BadgeText.Text = If(Not star.IsUpKnown, "?", If(star.IsUp, "UP", TrSource("歪")))
            Badge.Background = If(star.IsUp, New SolidColorBrush(Color.FromRgb(255, 240, 188)), New SolidColorBrush(Color.FromRgb(237, 232, 251)))
            BadgeText.Foreground = If(star.IsUp, Brushes.SaddleBrown, Brushes.DarkSlateBlue)
        End If
    End Sub

    Friend Sub New(label As String, pity As Integer, carry As Integer, free As Boolean)
        InitializeComponent()
        LabelText.Text = label
        Badge.Visibility = If(free, Visibility.Visible, Visibility.Collapsed)
        If free Then
            BadgeText.Text = TrSource("免费")
            Badge.SetResourceReference(Border.BackgroundProperty, "UiHistoryHover")
            BadgeText.SetResourceReference(TextBlock.ForegroundProperty, "ColorBrush2")
        End If
        CarryWidth.Width = New GridLength(carry, GridUnitType.Star)
        PullWidth.Width = New GridLength(pity - carry, GridUnitType.Star)
        RemainingWidth.Width = New GridLength(Math.Max(0, 120 - pity), GridUnitType.Star)
        PullBar.Background = New SolidColorBrush(If(pity <= 30, Color.FromRgb(58, 178, 140),
                                                If(pity <= 60, Color.FromRgb(238, 171, 59), Color.FromRgb(231, 105, 97))))
        If carry > 0 Then
            PullBar.CornerRadius = New CornerRadius(0, 4, 4, 0)
            PullCount.Text = $"{pity - carry} + {carry} = {pity}"
            ToolTip = TrFormat("Gacha.Carry", pity - carry, carry)
        Else
            PullCount.Text = pity.ToString()
        End If
    End Sub
End Class
