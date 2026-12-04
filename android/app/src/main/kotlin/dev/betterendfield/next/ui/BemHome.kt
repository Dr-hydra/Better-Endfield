package dev.betterendfield.next.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.ComposeView
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp

/**
 * One line on the overview: what is switched on and where it leads. The Java
 * side owns the data and the navigation, this only draws it.
 */
class BemHomeItem(val group: String, val name: String, val summary: String, val open: Runnable)

/**
 * Bridge for the Java settings activity. Composable functions cannot be called
 * from Java, so the activity hands over plain data and a ComposeView.
 */
object BemHome {
    @JvmStatic
    fun bind(
        view: ComposeView,
        title: String,
        count: Int,
        countUnit: String,
        empty: String,
        groupLabels: Map<String, String>,
        items: List<BemHomeItem>,
        entry: BemHomeItem,
    ) {
        view.setContent {
            BemTheme {
                HomeSection(title, count, countUnit, empty, groupLabels, items, entry)
            }
        }
    }
}

@Composable
private fun HomeSection(
    title: String,
    count: Int,
    countUnit: String,
    empty: String,
    groupLabels: Map<String, String>,
    items: List<BemHomeItem>,
    entry: BemHomeItem,
) {
    val palette = LocalBemPalette.current
    Column(Modifier.fillMaxWidth().background(palette.bg)) {
        PageHeader(title)
        Column(Modifier.padding(horizontal = 16.dp)) {
            Row(
                Modifier.fillMaxWidth().background(palette.accentSoft),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Box(Modifier.width(3.dp).height(44.dp).background(palette.accent))
                Spacer(Modifier.width(12.dp))
                Txt(count.toString(), palette.accent, 24, mono = true, weight = FontWeight.Medium)
                Spacer(Modifier.width(8.dp))
                Txt(countUnit, palette.text2, 12, mono = true)
            }
            Spacer(Modifier.height(20.dp))

            if (items.isEmpty()) {
                Txt(empty, palette.text2, 13)
            } else {
                val grouped = LinkedHashMap<String, MutableList<BemHomeItem>>()
                for (item in items) grouped.getOrPut(item.group) { mutableListOf() }.add(item)
                // Fixed group order from the activity, so the page does not reshuffle
                // when a different feature happens to be enabled.
                val order = groupLabels.keys.filter { grouped.containsKey(it) } +
                    grouped.keys.filter { !groupLabels.containsKey(it) }
                order.forEachIndexed { groupIndex, key ->
                    if (groupIndex > 0) Spacer(Modifier.height(18.dp))
                    GroupLabel(groupLabels[key] ?: key)
                    grouped.getValue(key).forEachIndexed { index, item ->
                        if (index > 0) BemDivider()
                        HomeRow(item)
                    }
                }
            }

            Spacer(Modifier.height(22.dp))
            BemDivider()
            HomeRow(entry)
        }
    }
}

@Composable
private fun HomeRow(item: BemHomeItem) {
    val palette = LocalBemPalette.current
    Row(
        Modifier
            .fillMaxWidth()
            .heightIn(min = 64.dp)
            .clickable { item.open.run() }
            .padding(vertical = 12.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        // A short accent bar marks the row as switched on. No icons anywhere:
        // the page is carried by type, grouping and rules.
        Box(Modifier.width(2.dp).height(30.dp).background(palette.accent))
        Spacer(Modifier.width(12.dp))
        Column(Modifier.weight(1f)) {
            Txt(item.name, palette.text, 16, weight = FontWeight.Medium)
            if (item.summary.isNotEmpty()) {
                Spacer(Modifier.height(4.dp))
                Txt(item.summary, palette.text2, 12)
            }
        }
        Spacer(Modifier.width(10.dp))
        Txt("›", palette.text3, 20)
    }
}
