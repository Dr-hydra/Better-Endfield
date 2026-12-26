package dev.betterendfield.next.ui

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
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp

/**
 * One entry in the enhancement directory. Unlike the overview, this page lists
 * every feature whether it is on or not, so [state] is the short on/off word and
 * an empty state means the entry has no switch to report.
 */
class BemIndexItem(
    val group: String,
    val name: String,
    val state: String,
    val on: Boolean,
    val open: Runnable,
)

/**
 * Bridge for the Java settings activity. Composable functions cannot be called
 * from Java, so the activity hands over plain data and a ComposeView.
 */
object BemIndex {
    @JvmStatic
    fun bind(
        view: ComposeView,
        title: String,
        groupLabels: Map<String, String>,
        items: List<BemIndexItem>,
    ) {
        view.setContent {
            BemTheme {
                IndexSection(title, groupLabels, items)
            }
        }
    }
}

@Composable
private fun IndexSection(
    title: String,
    groupLabels: Map<String, String>,
    items: List<BemIndexItem>,
) {
    Column(Modifier.fillMaxWidth()) {
        PageHeader(title)
        Column(Modifier.padding(horizontal = 12.dp)) {
            val grouped = LinkedHashMap<String, MutableList<BemIndexItem>>()
            for (item in items) grouped.getOrPut(item.group) { mutableListOf() }.add(item)
            // Fixed group order from the activity, so the directory does not reshuffle
            // when a feature happens to be switched on or off.
            val order = groupLabels.keys.filter { grouped.containsKey(it) } +
                grouped.keys.filter { !groupLabels.containsKey(it) }

            // Numbering runs across the whole directory, the way a contents page
            // numbers its entries rather than restarting inside every section.
            var number = 1
            order.forEachIndexed { groupIndex, key ->
                if (groupIndex > 0) Spacer(Modifier.height(12.dp))
                val group = grouped.getValue(key)
                val first = number
                number += group.size
                BemCard {
                    GroupLabel(groupLabels[key] ?: key)
                    group.forEachIndexed { index, item ->
                        if (index > 0) BemDivider()
                        IndexRow(first + index, item)
                    }
                }
            }
        }
    }
}

@Composable
private fun IndexRow(number: Int, item: BemIndexItem) {
    val palette = LocalBemPalette.current
    Row(
        Modifier
            .fillMaxWidth()
            .heightIn(min = 56.dp)
            .clickable(role = Role.Button) { item.open.run() }
            .padding(vertical = 10.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        // The index number carries the row; there are no icons anywhere on the
        // page, only type, rules and the state tag.
        Txt(
            if (number < 10) "0$number" else number.toString(),
            if (item.on) palette.accent else palette.text3,
            12,
            mono = !palette.technical,
            display = palette.technical,
            weight = FontWeight.Bold,
            modifier = Modifier.width(31.dp),
        )
        Spacer(Modifier.width(6.dp))
        Txt(item.name, palette.text, 16, weight = FontWeight.Medium, modifier = Modifier.weight(1f))
        if (item.state.isNotEmpty()) {
            Spacer(Modifier.width(10.dp))
            Tag(item.state, item.on)
        }
        Spacer(Modifier.width(10.dp))
        Box(Modifier.width(12.dp), contentAlignment = Alignment.Center) {
            Txt("›", palette.text3, 20)
        }
    }
}
