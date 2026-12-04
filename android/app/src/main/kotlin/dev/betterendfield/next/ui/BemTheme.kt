package dev.betterendfield.next.ui

import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.graphics.Color

/**
 * Design tokens for the rebuilt settings UI. One structure, two palettes: the
 * dark set keeps the OLED-tuned scale that shipped in colors.xml, the light set
 * is its paper counterpart. Nothing here depends on Material.
 */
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
)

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
 * Which palette the app uses. The activity sets this from the appearance
 * setting before the first composition, so the pages and the native views
 * around them always agree.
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

@Composable
fun BemTheme(dark: Boolean = BemAppearance.getDark(), content: @Composable () -> Unit) {
    CompositionLocalProvider(LocalBemPalette provides if (dark) BemDark else BemLight, content = content)
}
