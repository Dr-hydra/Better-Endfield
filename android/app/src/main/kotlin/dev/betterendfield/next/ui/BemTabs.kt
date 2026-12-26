package dev.betterendfield.next.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.RectangleShape
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.platform.ComposeView
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import dev.betterendfield.next.UiSkin

/** One destination in the shell navigation. */
class BemTabItem(val text: String, val onClick: Runnable)

/**
 * The tabs currently in the shell. The activity owns which tab is current, so
 * the selection is pushed in rather than read back from the views.
 */
class BemTabsState {
    private val items = mutableStateListOf<BemTabItem>()
    var selected by mutableStateOf(0)
        private set

    fun submit(next: List<BemTabItem>) {
        items.clear()
        items.addAll(next)
    }

    fun select(index: Int) {
        selected = index
    }

    fun current(): List<BemTabItem> = items
}

/** The shell navigation bar, drawn with the same tokens as the pages. */
object BemTabs {
    @JvmStatic
    fun bind(view: ComposeView, state: BemTabsState, vertical: Boolean) {
        view.setContent {
            BemTheme {
                TabsRow(state, vertical)
            }
        }
    }
}

@Composable
private fun TabsRow(state: BemTabsState, vertical: Boolean) {
    val p = LocalBemPalette.current
    val items = state.current()
    if (vertical) {
        val panel = if (p.isBa) Color(0xEACBEAFF) else p.bg.copy(alpha = .9f)
        Column(
            Modifier.fillMaxHeight().fillMaxWidth().clip(p.cardShape).background(panel)
                .padding(horizontal = 10.dp, vertical = 12.dp),
        ) {
            Column(Modifier.weight(1f).verticalScroll(rememberScrollState()).selectableGroup()) {
                items.forEachIndexed { index, item ->
                    if (index > 0) Spacer(Modifier.height(5.dp))
                    TabFace(item, index, index == state.selected, true, 15, Modifier.fillMaxWidth())
                }
            }
            RailMark()
        }
    } else {
        val bar = when (p.skin) {
            UiSkin.ENDFIELD -> TechnicalInk
            UiSkin.BA -> Color(0xFFFAFDFF)
            else -> p.surface
        }
        BoxWithConstraints(
            Modifier.fillMaxWidth().clip(p.cardShape).background(bar)
                .border(1.dp, if (p.isEndfield) TechnicalInk else p.borderSoft, p.cardShape)
                .drawBehind { if (p.isBa) facets(p.signal.copy(alpha = .14f)) }
                .padding(4.dp),
        ) {
            val density = LocalDensity.current
            val width = maxWidth.value / density.fontScale
            // Give longer translations more room while keeping all four destinations visible.
            val cells = if (width < 262f) 2 else items.size.coerceAtLeast(1)
            Column(Modifier.selectableGroup()) {
                items.chunked(cells).forEachIndexed { line, group ->
                    if (line > 0) Spacer(Modifier.height(3.dp))
                    Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                        group.forEachIndexed { col, item ->
                            val index = line * cells + col
                            if (col > 0) Spacer(Modifier.width(2.dp))
                            val weight = 5 + item.text.length + item.text.count { it.code > 255 }
                            TabFace(item, index, index == state.selected, false,
                                if (width < 340f) 12 else 14, Modifier.weight(weight.toFloat()))
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun TabFace(
    item: BemTabItem,
    index: Int,
    active: Boolean,
    rail: Boolean,
    fontSize: Int,
    modifier: Modifier,
) {
    val p = LocalBemPalette.current
    val face = when {
        rail && !active -> Color.Transparent
        rail && (p.isBa || p.isRhine) -> Color.White
        p.isBa -> if (active) p.signal else Color(0xFFEAF4FF)
        p.isEndfield -> if (active) p.signal else Color(0xFF3B3B38)
        p.isRhine -> if (active) TechnicalInk else Color(0xFFE4E2DA)
        active -> p.accent
        else -> Color.Transparent
    }
    val ink = when {
        p.isBa -> if (active) p.text else p.accent
        p.isEndfield -> if (active || rail) TechnicalInk else Color.White
        p.isRhine -> if (active && !rail) Color.White else TechnicalInk
        active -> p.accentInk
        else -> p.text2
    }
    val shape = if (rail && p.isRhine) RectangleShape else p.actionShape
    Box(
        modifier.heightIn(min = if (rail) 52.dp else 46.dp)
            .clip(shape).background(face)
            .drawBehind {
                if (p.isBa && active) {
                    facets(if (rail) p.signal.copy(alpha = .22f) else Color.White.copy(alpha = .2f))
                    drawRect(BaGold, Offset(center.x - 12.dp.toPx(), size.height - 3.dp.toPx()),
                        Size(24.dp.toPx(), 3.dp.toPx()))
                } else if (p.isRhine && active) {
                    drawRect(p.signal, Offset(size.width - 14.dp.toPx(), size.height - 5.dp.toPx()),
                        Size(14.dp.toPx(), 5.dp.toPx()))
                }
            }
            .selectable(selected = active, role = Role.Tab) { item.onClick.run() }
            .padding(horizontal = if (p.isBa) 7.dp else 4.dp, vertical = 5.dp),
        contentAlignment = if (rail && !p.isBa) Alignment.CenterStart else Alignment.Center,
    ) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            if (rail && p.technical) {
                Txt("0" + (index + 1), ink.copy(alpha = .8f), 11, display = true, weight = FontWeight.Bold)
                Spacer(Modifier.width(8.dp))
            }
            Txt(item.text, ink, fontSize, weight = if (active || p.isBa) FontWeight.Bold else FontWeight.Medium,
                maxLines = 2, align = if (rail && !p.isBa) TextAlign.Start else TextAlign.Center)
        }
    }
}

@Composable
private fun RailMark() {
    val p = LocalBemPalette.current
    when (p.skin) {
        UiSkin.BA -> BaSymbols(Modifier.padding(start = 4.dp, top = 12.dp))
        UiSkin.ENDFIELD -> Row(Modifier.padding(top = 12.dp)) {
            Box(Modifier.size(27.dp, 6.dp).background(TechnicalInk))
            Spacer(Modifier.width(4.dp))
            Canvas(Modifier.fillMaxWidth().height(6.dp)) { hatch(TechnicalInk.copy(alpha = .44f)) }
        }
        UiSkin.RHINE -> Column(Modifier.padding(top = 12.dp)) {
            BemDivider()
            Txt("RHINE LAB", TechnicalInk, 11, weight = FontWeight.Bold, modifier = Modifier.padding(top = 6.dp))
            Txt("ANALYSIS   OS", TechnicalInk, 10)
        }
        UiSkin.DEFAULT -> Unit
    }
}

@Composable
internal fun BaSymbols(modifier: Modifier = Modifier) {
    Canvas(modifier.size(67.dp, 13.dp)) {
        val ink = Color(0xFF7FA9CF)
        val stroke = 1.7.dp.toPx()
        fun line(x: Int, y: Int, endX: Int, endY: Int) =
            drawLine(ink, Offset(x.dp.toPx(), y.dp.toPx()), Offset(endX.dp.toPx(), endY.dp.toPx()), stroke)
        line(1, 11, 6, 2)
        line(6, 2, 11, 11)
        line(1, 11, 11, 11)
        line(20, 2, 28, 11)
        line(28, 2, 20, 11)
        line(36, 6, 47, 6)
        line(41, 1, 41, 12)
        drawCircle(ink, 5.dp.toPx(), Offset(59.dp.toPx(), center.y),
            style = Stroke(stroke))
    }
}
