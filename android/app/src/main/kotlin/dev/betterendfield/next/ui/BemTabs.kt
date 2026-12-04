package dev.betterendfield.next.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.ComposeView
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp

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
    val palette = LocalBemPalette.current
    val items = state.current()
    if (vertical) {
        Column(
            Modifier
                .width(240.dp)
                .background(palette.bg)
                .padding(horizontal = 12.dp, vertical = 12.dp),
        ) {
            items.forEachIndexed { index, item ->
                val active = index == state.selected
                Box(
                    Modifier
                        .fillMaxWidth()
                        .heightIn(min = 52.dp)
                        .background(if (active) palette.accent else Color.Transparent)
                        .clickable { item.onClick.run() },
                    contentAlignment = Alignment.CenterStart,
                ) {
                    Txt(item.text, if (active) palette.accentInk else palette.text2, 15,
                        weight = FontWeight.Medium, maxLines = 1,
                        modifier = Modifier.padding(horizontal = 12.dp))
                }
            }
        }
    } else {
        Row(
            Modifier
                .fillMaxWidth()
                .background(palette.surface)
                .border(1.dp, palette.borderSoft)
                .padding(4.dp),
        ) {
            items.forEachIndexed { index, item ->
                val active = index == state.selected
                Box(
                    Modifier
                        .weight(1f)
                        .height(44.dp)
                        .background(if (active) palette.accent else Color.Transparent)
                        .clickable { item.onClick.run() },
                    contentAlignment = Alignment.Center,
                ) {
                    Txt(item.text, if (active) palette.accentInk else palette.text2, 14,
                        weight = FontWeight.Medium, maxLines = 1)
                }
            }
        }
    }
}
