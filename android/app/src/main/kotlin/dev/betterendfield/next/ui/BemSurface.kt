package dev.betterendfield.next.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.shape.GenericShape
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.clipRect
import androidx.compose.ui.unit.dp

// Keep the text upright. All BA plates derive the slant from height, not label length.
internal val BaPlate = GenericShape { size, _ ->
    val w = size.width
    val h = size.height
    val cut = minOf(h * .18f, w * .18f)
    val radius = cut * .52f
    moveTo(cut + radius, 0f)
    lineTo(w - radius, 0f)
    quadraticTo(w, 0f, w - radius * .18f, radius)
    lineTo(w - cut + radius * .18f, h - radius)
    quadraticTo(w - cut, h, w - cut - radius, h)
    lineTo(radius, h)
    quadraticTo(0f, h, radius * .18f, h - radius)
    lineTo(cut - radius * .18f, radius)
    quadraticTo(cut, 0f, cut + radius, 0f)
    close()
}

internal val BaGold = Color(0xFFFFD340)
internal val BaNavy = Color(0xFF2D4C72)
internal val TechnicalInk = Color(0xFF161616)
internal val RhineOrange = Color(0xFFEE7C25)

internal fun DrawScope.hatch(ink: Color) {
    val step = 6.dp.toPx()
    clipRect {
        var x = -size.height
        while (x < size.width) {
            drawLine(ink, Offset(x, size.height), Offset(x + size.height, 0f), 1.7.dp.toPx())
            x += step
        }
    }
}

internal fun DrawScope.facets(color: Color) {
    val w = size.width
    val h = size.height
    drawPath(Path().apply {
        moveTo(w - h * 1.6f, h)
        lineTo(w - h * .85f, 0f)
        lineTo(w, 0f)
        lineTo(w, h)
        close()
    }, color)
    drawPath(Path().apply {
        moveTo(w - h, 0f)
        lineTo(w, 0f)
        lineTo(w, h)
        close()
    }, color)
}

/** The Activity owns the wallpaper. Only the individual groups have a reading surface. */
@Composable
internal fun BemCard(
    modifier: Modifier = Modifier,
    content: @Composable ColumnScope.() -> Unit,
) {
    val p = LocalBemPalette.current
    Column(
        modifier.fillMaxWidth().clip(p.cardShape).background(p.paper)
            .border(1.dp, p.borderSoft, p.cardShape)
            .drawBehind {
                when {
                    p.isEndfield -> drawRect(p.text, size = Size(38.dp.toPx(), 3.dp.toPx()))
                    p.isRhine -> {
                        drawRect(p.signal, size = Size(12.dp.toPx(), 5.dp.toPx()))
                        drawRect(p.text, Offset(0f, 13.dp.toPx()), Size(3.dp.toPx(), 15.dp.toPx()))
                    }
                }
            }
            .padding(horizontal = 14.dp, vertical = 4.dp),
        content = content,
    )
}
