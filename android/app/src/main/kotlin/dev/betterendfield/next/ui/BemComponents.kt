package dev.betterendfield.next.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectHorizontalDragGestures
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.RowScope
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.text.BasicText
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Outline
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.RectangleShape
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Density
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.TextUnit
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.em
import androidx.compose.ui.unit.sp

/**
 * The shared component set. Square and cut corners, monospace numerals, hairline
 * dividers and grouped rows instead of rounded cards. Text uses BasicText so no
 * Material dependency is pulled in.
 */

/** Cuts the top-right corner. Reserved for the primary action and active tags. */
internal class CutTopRight(private val cut: Dp) : Shape {
    override fun createOutline(size: Size, layoutDirection: LayoutDirection, density: Density): Outline {
        val c = with(density) { cut.toPx() }
        val path = Path().apply {
            moveTo(0f, 0f)
            lineTo(size.width - c, 0f)
            lineTo(size.width, c)
            lineTo(size.width, size.height)
            lineTo(0f, size.height)
            close()
        }
        return Outline.Generic(path)
    }
}

/**
 * The header every page opens with. One geometry for all of them: same text
 * sizes, same padding, same height, whether or not the page has a back row.
 * Pages must not add their own top spacing on top of this.
 */
@Composable
internal fun PageHeader(
    title: String,
    back: String = "",
    onBack: Runnable? = null,
    trailing: String = "",
    onTrailing: Runnable? = null,
) {
    val palette = LocalBemPalette.current
    Row(
        Modifier
            .fillMaxWidth()
            .then(if (onBack != null) Modifier.clickable { onBack.run() } else Modifier)
            .padding(horizontal = 16.dp, vertical = 12.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        if (back.isNotEmpty()) {
            Txt(back, palette.text2, 22, modifier = Modifier.padding(end = 10.dp))
        }
        Txt(
            title,
            palette.text,
            22,
            weight = FontWeight.Medium,
            maxLines = 1,
            modifier = Modifier.weight(1f),
        )
        if (trailing.isNotEmpty()) {
            Txt(
                trailing,
                palette.text2,
                15,
                modifier = Modifier
                    .clickable { onTrailing?.run() }
                    .padding(horizontal = 6.dp, vertical = 4.dp),
            )
        }
    }
}

@Composable
internal fun Txt(
    text: String,
    color: Color,
    size: Int = 14,
    mono: Boolean = false,
    weight: FontWeight = FontWeight.Normal,
    spacing: TextUnit = TextUnit.Unspecified,
    maxLines: Int = Int.MAX_VALUE,
    modifier: Modifier = Modifier,
) {
    BasicText(
        text = text,
        modifier = modifier,
        maxLines = maxLines,
        overflow = if (maxLines == 1) TextOverflow.Ellipsis else TextOverflow.Clip,
        style = TextStyle(
            color = color,
            fontSize = size.sp,
            fontFamily = if (mono) FontFamily.Monospace else FontFamily.SansSerif,
            fontWeight = weight,
            letterSpacing = spacing,
        ),
    )
}

@Composable
internal fun BemDivider(modifier: Modifier = Modifier) {
    Box(modifier.fillMaxWidth().height(1.dp).background(LocalBemPalette.current.borderSoft))
}

/** A small monospace label with a hairline running to the right edge. */
@Composable
internal fun GroupLabel(text: String, modifier: Modifier = Modifier) {
    val palette = LocalBemPalette.current
    Row(
        modifier.fillMaxWidth().padding(bottom = 6.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Txt(text, palette.text3, 11, mono = true, spacing = 0.08.em)
        Spacer(Modifier.width(10.dp))
        Box(Modifier.weight(1f).height(1.dp).background(palette.borderSoft))
    }
}

@Composable
internal fun SettingRow(
    modifier: Modifier = Modifier,
    content: @Composable RowScope.() -> Unit,
) {
    Row(
        modifier.fillMaxWidth().heightIn(min = 50.dp),
        verticalAlignment = Alignment.CenterVertically,
        content = content,
    )
}

@Composable
internal fun Tag(text: String, on: Boolean, modifier: Modifier = Modifier) {
    val palette = LocalBemPalette.current
    Box(
        modifier
            .clip(CutTopRight(6.dp))
            .background(if (on) palette.accent else Color.Transparent)
            .then(if (on) Modifier else Modifier.border(1.dp, palette.border))
            .padding(horizontal = 7.dp, vertical = 2.dp),
    ) {
        Txt(text, if (on) palette.accentInk else palette.text3, 11, mono = true)
    }
}

@Composable
internal fun SquareSwitch(checked: Boolean, onToggle: () -> Unit, modifier: Modifier = Modifier) {
    val palette = LocalBemPalette.current
    Box(
        modifier
            .size(width = 38.dp, height = 20.dp)
            .background(if (checked) palette.accent else palette.track)
            .clickable(onClick = onToggle),
    ) {
        Box(
            Modifier
                .align(Alignment.CenterStart)
                .offset(x = if (checked) 21.dp else 3.dp)
                .size(width = 14.dp, height = 14.dp)
                .background(if (checked) palette.accentInk else palette.thumbOff),
        )
    }
}

/** Thin track, square thumb, tap or drag. The caller owns the value. */
@Composable
internal fun ThinSlider(
    value: Float,
    onChange: (Float) -> Unit,
    modifier: Modifier = Modifier,
) {
    val palette = LocalBemPalette.current
    val v = value.coerceIn(0.02f, 0.98f)
    Box(
        modifier
            .height(28.dp)
            .pointerInput(Unit) {
                detectTapGestures { offset -> onChange((offset.x / size.width).coerceIn(0f, 1f)) }
            }
            .pointerInput(Unit) {
                detectHorizontalDragGestures { change, _ ->
                    onChange((change.position.x / size.width).coerceIn(0f, 1f))
                }
            },
        contentAlignment = Alignment.CenterStart,
    ) {
        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
            Box(Modifier.weight(v).height(2.dp).background(palette.accent))
            Box(Modifier.size(width = 8.dp, height = 16.dp).background(palette.accent))
            Box(Modifier.weight(1f - v).height(2.dp).background(palette.track))
        }
    }
}

@Composable
internal fun ActionButton(
    text: String,
    primary: Boolean,
    modifier: Modifier = Modifier,
    enabled: Boolean = true,
    onClick: () -> Unit = {},
) {
    val palette = LocalBemPalette.current
    Box(
        modifier
            .height(40.dp)
            .clip(if (primary) CutTopRight(10.dp) else RectangleShape)
            .background(if (primary) palette.accent else Color.Transparent)
            .then(if (primary) Modifier else Modifier.border(1.dp, palette.border))
            .clickable(enabled = enabled, onClick = onClick),
        contentAlignment = Alignment.Center,
    ) {
        Txt(
            text,
            if (primary) palette.accentInk else palette.text,
            14,
            weight = FontWeight.Medium,
            // Several buttons can share one row, so a long label shrinks to an
            // ellipsis instead of wrapping out of the fixed height.
            maxLines = 1,
        )
    }
}
