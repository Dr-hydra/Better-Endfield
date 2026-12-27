package dev.betterendfield.next.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.ComposeView
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.paneTitle
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import dev.betterendfield.next.AppTheme
import dev.betterendfield.next.FeatureSearch
import dev.betterendfield.next.R
import dev.betterendfield.next.BemTextInput
import dev.betterendfield.next.ThemeBackgrounds
import dev.betterendfield.next.UiSkin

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
        search: List<FeatureSearch>,
        query: BemField,
    ) {
        view.setContent {
            BemTheme {
                HomeSection(title, count, countUnit, empty, groupLabels, items, entry, search, query)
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
    search: List<FeatureSearch>,
    query: BemField,
) {
    val p = LocalBemPalette.current
    Column(Modifier.fillMaxWidth().padding(horizontal = 12.dp)) {
        HomeSummary(title, count, countUnit)
        val focus = LocalFocusManager.current
        val results = FeatureSearch.find(search, query.text)
        fun open(result: FeatureSearch) {
            focus.clearFocus()
            query.text = ""
            result.open.run()
        }
        BemCard {
            BemTextInput(query.text, stringResource(R.string.home_search), onSearch = {
                if (results.size == 1) open(results.first()) else focus.clearFocus()
            }) { query.text = it }
            if (query.text.isNotBlank()) {
                if (results.isEmpty()) {
                    Txt(stringResource(R.string.home_search_empty), p.text2, 14,
                        modifier = Modifier.padding(vertical = 12.dp))
                }
                results.forEach { result ->
                    BemDivider()
                    HomeRow(BemHomeItem("", result.title, result.detail) { open(result) }, active = false)
                }
            }
        }
        if (query.text.isNotBlank()) return@Column
        Spacer(Modifier.height(11.dp))
        val grouped = items.groupBy { it.group }
        // Use the same group order as the directory, independent of enable order.
        val order = groupLabels.keys.filter { grouped.containsKey(it) } +
            grouped.keys.filter { !groupLabels.containsKey(it) }
        order.forEach { key ->
            BemCard {
                GroupLabel(groupLabels[key] ?: key)
                grouped.getValue(key).forEachIndexed { index, item ->
                    if (index > 0) BemDivider()
                    HomeRow(item)
                }
            }
            Spacer(Modifier.height(11.dp))
        }
        BemCard {
            if (items.isEmpty()) {
                Txt(empty, p.text2, 14, modifier = Modifier.padding(vertical = 12.dp))
                BemDivider()
            }
            HomeRow(entry)
        }
    }
}

/** Keep the focal point of each portrait clear at the top of the overview. */
@Composable
private fun HomeSummary(title: String, count: Int, countUnit: String) {
    val p = LocalBemPalette.current
    val background = ThemeBackgrounds.state(LocalContext.current, p.skin)
    val illustrated = !background.plain && background.opacity > 0
    val height = if (illustrated) {
        (LocalConfiguration.current.screenHeightDp * .32f).coerceIn(128f, 280f)
    } else 0f
    val plate = when (p.skin) {
        UiSkin.BA -> BaNavy
        UiSkin.ENDFIELD -> TechnicalInk
        else -> p.paper
    }
    val lightText = p.isBa || p.isEndfield
    Column(
        Modifier.fillMaxWidth().heightIn(min = height.dp)
            .padding(top = if (illustrated) 16.dp else 4.dp, bottom = 12.dp),
        horizontalAlignment = if (p.isBa) Alignment.End else Alignment.Start,
        verticalArrangement = Arrangement.SpaceBetween,
    ) {
        when {
            !illustrated || background.selected != null -> Spacer(Modifier.height(0.dp))
            p.isBa && !AppTheme.hasRail(LocalContext.current) -> Column(horizontalAlignment = Alignment.End) {
                Image(painterResource(R.drawable.ba_wordmark), stringResource(R.string.app_name),
                    Modifier.widthIn(max = 360.dp).fillMaxWidth(.56f))
                BaSymbols(Modifier.padding(top = 4.dp))
            }
            p.isRhine -> AnalysisMark()
            p.isEndfield -> Row(
                Modifier.background(TechnicalInk).padding(horizontal = 8.dp, vertical = 6.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Box(Modifier.size(8.dp).background(p.signal))
                Spacer(Modifier.width(6.dp))
                Txt("BETTER ENDFIELD", Color.White, 10, weight = FontWeight.Bold, display = true)
            }
            else -> Spacer(Modifier.height(12.dp))
        }
        Row(
            Modifier.semantics(mergeDescendants = true) {
                heading()
                paneTitle = title
            }.padding(top = 8.dp)
                .then(if (illustrated) Modifier.widthIn(max = 228.dp) else Modifier.fillMaxWidth())
                .clip(p.actionShape)
                .background(plate)
                .drawBehind {
                    when {
                        p.isBa -> {
                            facets(p.signal.copy(alpha = .18f))
                            drawRect(BaGold, Offset(22.dp.toPx(), size.height - 3.dp.toPx()),
                                Size(37.dp.toPx(), 3.dp.toPx()))
                        }
                        p.isRhine -> drawRect(p.signal, size = Size(18.dp.toPx(), 5.dp.toPx()))
                        else -> drawRect(p.signal, size = Size(4.dp.toPx(), size.height))
                    }
                }
                .padding(horizontal = if (p.isBa) 22.dp else 15.dp, vertical = 10.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Txt(count.toString(), if (lightText) p.signal else p.accent, 34,
                weight = FontWeight.Bold, display = true)
            Spacer(Modifier.width(10.dp))
            Txt(countUnit, if (lightText) Color.White else p.text, 15, weight = FontWeight.Bold)
        }
    }
}

/** Matches the pointer and orange registration dot on the desktop Rhine overview. */
@Composable
private fun AnalysisMark() {
    Row {
        Txt("ANALYSIS   OS", Color.White, 10, weight = FontWeight.Bold,
            modifier = Modifier.background(TechnicalInk).padding(horizontal = 6.dp, vertical = 3.dp))
        Canvas(Modifier.size(55.dp, 42.dp)) {
            val elbow = Offset(22.dp.toPx(), 10.dp.toPx())
            val dot = Offset(47.dp.toPx(), 34.dp.toPx())
            drawLine(TechnicalInk, Offset(0f, elbow.y), elbow, 1.dp.toPx())
            drawLine(TechnicalInk, elbow, dot, 1.dp.toPx())
            drawCircle(TechnicalInk, 6.dp.toPx(), dot)
            drawCircle(Color.White, 5.dp.toPx(), dot)
            drawCircle(RhineOrange, 3.dp.toPx(), dot)
        }
    }
}

@Composable
private fun HomeRow(item: BemHomeItem, active: Boolean = true) {
    val palette = LocalBemPalette.current
    Row(
        Modifier
            .fillMaxWidth()
            .heightIn(min = 64.dp)
            .clickable(role = Role.Button) { item.open.run() }
            .padding(vertical = 12.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        // A short accent bar marks the row as switched on. No icons anywhere:
        // the page is carried by type, grouping and rules.
        if (active) {
            Box(Modifier.width(3.dp).height(28.dp).background(palette.signal))
            Spacer(Modifier.width(12.dp))
        }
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
