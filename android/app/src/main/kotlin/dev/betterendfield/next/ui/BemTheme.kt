package dev.betterendfield.next.ui

import android.content.Context
import android.graphics.Typeface
import androidx.compose.foundation.shape.CutCornerShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.remember
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.RectangleShape
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.dp
import dev.betterendfield.next.AppTheme
import dev.betterendfield.next.R
import dev.betterendfield.next.UiSkin

/** The original light/dark appearance and the three illustrated skins share all rows. */
class BemPalette(
    val bg: Color,
    val surface: Color,
    val border: Color,
    val borderSoft: Color,
    val accent: Color,
    val accentInk: Color,
    val accentSoft: Color,
    val text: Color,
    val text2: Color,
    val text3: Color,
    val track: Color,
    val thumbOff: Color,
    val skin: UiSkin = UiSkin.DEFAULT,
    val signal: Color = accent,
    val field: Color = bg,
    val display: FontFamily = FontFamily.SansSerif,
) {
    val isBa = skin == UiSkin.BA
    val isEndfield = skin == UiSkin.ENDFIELD
    val isRhine = skin == UiSkin.RHINE
    val technical = isEndfield || isRhine
    val cardShape = if (isBa) RoundedCornerShape(9.dp) else RectangleShape
    val controlShape: Shape = when (skin) {
        UiSkin.BA -> RoundedCornerShape(5.dp)
        UiSkin.ENDFIELD -> CutCornerShape(bottomEnd = 7.dp)
        else -> RectangleShape
    }
    val actionShape = if (isBa) BaPlate else controlShape
    val signalInk = if (skin == UiSkin.DEFAULT) accentInk else text
    val paper = surface.copy(alpha = .93f)
}

val BemDark = BemPalette(
    bg = Color(0xFF07090C),
    surface = Color(0xFF12161C),
    border = Color(0xFF2B333E),
    borderSoft = Color(0xFF1F2630),
    accent = Color(0xFFFFC845),
    accentInk = Color(0xFF120E03),
    accentSoft = Color(0x1FFFC845),
    text = Color(0xFFF4F6F8),
    text2 = Color(0xFFA7B0BC),
    text3 = Color(0xFF75808E),
    track = Color(0xFF39424F),
    thumbOff = Color(0xFFC7CEDA),
)

val BemLight = BemPalette(
    bg = Color(0xFFF2F0EC),
    surface = Color(0xFFFFFFFF),
    border = Color(0xFFD8D4CC),
    borderSoft = Color(0xFFE6E2DA),
    accent = Color(0xFFC98200),
    accentInk = Color(0xFFFFFFFF),
    accentSoft = Color(0x1AC98200),
    text = Color(0xFF16181B),
    text2 = Color(0xFF5C646E),
    // Darkened from #8A9199: that measured about 3.0:1 on the paper background,
    // below the 4.5:1 the small labels need.
    text3 = Color(0xFF6B727A),
    track = Color(0xFFD8D4CC),
    thumbOff = Color(0xFFFFFFFF),
)

val LocalBemPalette = staticCompositionLocalOf { BemDark }

/**
 * The activity resolves the original skin’s light/dark preference before composition.
 * Illustrated skins use the same resolved color resources as the native controls.
 */
object BemAppearance {
    private var darkValue: Boolean = true

    @JvmStatic
    fun setDark(value: Boolean) {
        darkValue = value
    }

    @JvmStatic
    fun getDark(): Boolean = darkValue
}

private fun illustratedPalette(context: Context, skin: UiSkin): BemPalette {
    fun token(id: Int) = Color(AppTheme.color(context, id))
    return BemPalette(
        bg = token(R.color.app_background),
        surface = token(R.color.surface),
        border = token(R.color.surface_border),
        borderSoft = token(R.color.surface_border_soft),
        accent = token(R.color.accent),
        accentInk = token(R.color.accent_ink),
        accentSoft = token(R.color.accent_soft),
        text = token(R.color.text_primary),
        text2 = token(R.color.text_secondary),
        text3 = token(R.color.text_muted),
        track = token(R.color.slider_track),
        thumbOff = token(R.color.switch_thumb_off),
        skin = skin,
        signal = Color(AppTheme.signal(context)),
        field = token(R.color.input_background),
        display = if (skin == UiSkin.ENDFIELD) {
            FontFamily(Typeface.createFromAsset(context.assets, "theme/saira.ttf"))
        } else FontFamily.SansSerif,
    )
}

@Composable
fun BemTheme(dark: Boolean = BemAppearance.getDark(), content: @Composable () -> Unit) {
    val context = LocalContext.current
    val skin = AppTheme.skin(context)
    val palette = remember(context, skin, dark) {
        if (skin != UiSkin.DEFAULT) illustratedPalette(context, skin)
        else if (dark) BemDark else BemLight
    }
    CompositionLocalProvider(LocalBemPalette provides palette, content = content)
}
