package dev.betterendfield.next

import android.app.Activity
import android.graphics.drawable.ColorDrawable
import android.view.ViewGroup.LayoutParams
import android.view.Window
import androidx.activity.ComponentDialog
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.platform.ComposeView
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import dev.betterendfield.next.ui.BemDivider
import dev.betterendfield.next.ui.BemTheme
import dev.betterendfield.next.ui.LocalBemPalette
import dev.betterendfield.next.ui.PageHeader
import dev.betterendfield.next.ui.Txt
import java.util.function.IntConsumer

internal object ModelPicker {
    @JvmStatic
    fun show(activity: Activity, title: Int, names: List<ModelActionNames.Label>, selected: Int,
             searchable: Boolean, onPick: IntConsumer) {
        val dialog = ComponentDialog(activity)
        dialog.requestWindowFeature(Window.FEATURE_NO_TITLE)
        val view = ComposeView(activity)
        view.setContent {
            BemTheme {
                val p = LocalBemPalette.current
                Column(Modifier.fillMaxWidth().imePadding().height((LocalConfiguration.current.screenHeightDp * .74f).dp)
                    .clip(p.cardShape).background(p.surface).border(1.dp, p.border, p.cardShape)) {
                    PageHeader(stringResource(title), trailing = stringResource(android.R.string.cancel),
                        onTrailing = dialog::dismiss, panel = true)
                    Options(names, selected, searchable) { index ->
                        dialog.dismiss()
                        onPick.accept(index)
                    }
                }
            }
        }
        dialog.setContentView(view, LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT))
        dialog.show()
        val metrics = activity.resources.displayMetrics
        dialog.window?.apply {
            setBackgroundDrawable(ColorDrawable(android.graphics.Color.TRANSPARENT))
            setLayout(minOf(metrics.widthPixels - (32 * metrics.density).toInt(),
                (440 * metrics.density).toInt()), LayoutParams.WRAP_CONTENT)
        }
    }

    @Composable
    private fun Options(names: List<ModelActionNames.Label>, selectedIndex: Int,
                        searchable: Boolean, onPick: (Int) -> Unit) {
        val p = LocalBemPalette.current
        var query by remember { mutableStateOf("") }
        if (searchable) {
            val hint = stringResource(R.string.model_action_search)
            val focus = LocalFocusManager.current
            BasicTextField(
                value = query, onValueChange = { query = it }, singleLine = true,
                textStyle = TextStyle(color = p.text, fontSize = 15.sp),
                cursorBrush = SolidColor(p.accent),
                keyboardOptions = KeyboardOptions(imeAction = ImeAction.Search),
                keyboardActions = KeyboardActions(onSearch = { focus.clearFocus() }),
                modifier = Modifier.padding(12.dp).fillMaxWidth().semantics { contentDescription = hint }
                    .clip(p.controlShape).background(p.field).border(1.dp, p.border, p.controlShape)
                    .padding(horizontal = 12.dp, vertical = 11.dp),
                decorationBox = { field ->
                    Box {
                        if (query.isEmpty()) Txt(hint, p.text2, 15)
                        field()
                    }
                },
            )
        }
        // Keep the original indices through filtering. A search never changes the preset.
        key(query.trim()) {
            val visible = remember {
                val words = query.trim().split(' ').filter { it.isNotEmpty() }.toTypedArray()
                names.indices.filter { names[it].matches(words) }
            }
            var expanded by remember { mutableStateOf(-1) }
            val start = if (query.isBlank()) (selectedIndex - 2).coerceAtLeast(0) else 0
            LazyColumn(state = rememberLazyListState(start)) {
                if (visible.isEmpty()) {
                    item { Txt(stringResource(R.string.model_action_empty), p.text2, modifier = Modifier.padding(16.dp)) }
                }
                items(visible, key = { it }) { index ->
                    val name = names[index]
                    val active = selectedIndex == index
                    val reveal = expanded == index
                    val detail = name.clip().isNotEmpty()
                    val longLabel = stringResource(if (reveal) R.string.model_clip_hide else R.string.model_clip_show)
                    Row(
                        Modifier.fillMaxWidth().heightIn(min = 50.dp)
                            .background(if (active) p.accentSoft else Color.Transparent)
                            .semantics { selected = active }
                            .combinedClickable(
                                role = Role.RadioButton, onClick = { onPick(index) },
                                onLongClickLabel = if (detail) longLabel else null,
                                onLongClick = if (detail) ({ expanded = if (reveal) -1 else index }) else null,
                            ).padding(horizontal = 16.dp, vertical = 11.dp),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Box(Modifier.size(17.dp).border(1.dp, if (active) p.accent else p.text3, CircleShape),
                            contentAlignment = Alignment.Center) {
                            if (active) Box(Modifier.size(9.dp).background(p.accent, CircleShape))
                        }
                        Column(Modifier.padding(start = 12.dp)) {
                            Txt(name.title(), p.text, 15, weight = if (active) FontWeight.SemiBold else FontWeight.Normal)
                            if (reveal) Txt(name.clip(), p.text2, 12, mono = true, modifier = Modifier.padding(top = 5.dp))
                        }
                    }
                    BemDivider()
                }
            }
        }
    }
}
