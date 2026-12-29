package dev.betterendfield.next

import android.widget.Toast
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.items
import androidx.compose.foundation.lazy.grid.rememberLazyGridState
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import dev.betterendfield.next.ui.*
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.json.JSONArray
import org.json.JSONObject
import kotlin.math.roundToInt

/** No Dialog, PopupWindow or activity launches: every destination stays inside the host surface. */
@Composable
internal fun OverlayLibrary(preview: Boolean, drivers: OverlayDrivers?, unavailable: (Throwable) -> Unit) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val state = remember { OverlayLibraryState(context, scope, preview, unavailable) }
    DisposableEffect(state) {
        state.start()
        onDispose { state.close() }
    }
    val p = LocalBemPalette.current
    val grid = key(state.target, state.filter, state.query.trim()) { rememberLazyGridState() }
    val models = state.models
    val current = models?.firstOrNull { it.generation == state.generation }
    val edit = state.chooser
    val replacement = state.replacement
    Box(Modifier.fillMaxSize().clip(p.cardShape).background(p.bg).padding(horizontal = 7.dp)) {
        when {
            models == null -> Txt(Text.of("正在读取模型列表"), p.text2, modifier = Modifier.align(Alignment.Center))
            edit != null -> ChooseModels(state, edit)
            replacement != null -> ConfirmReplacement(state, replacement)
            current != null -> key(current.generation) { Details(state, current, drivers) }
            else -> Browser(state, models, grid, drivers)
        }
    }
}

@Composable
private fun Chip(
    title: String, modifier: Modifier = Modifier, selected: Boolean = false, enabled: Boolean = true,
    click: () -> Unit,
) {
    val p = LocalBemPalette.current
    Box(modifier.heightIn(min = 38.dp).clip(p.controlShape)
        .background(if (selected) p.signal else p.surface)
        .clickable(enabled = enabled, role = Role.Button, onClick = click)
        .padding(horizontal = 8.dp, vertical = 5.dp), contentAlignment = Alignment.Center) {
        Txt(title, when { !enabled -> p.text3; selected -> p.signalInk; else -> p.text },
            13, weight = FontWeight.SemiBold, maxLines = 1)
    }
}

@Composable
private fun Browser(
    state: OverlayLibraryState,
    models: List<LibraryModel>,
    grid: androidx.compose.foundation.lazy.grid.LazyGridState,
    drivers: OverlayDrivers?,
) {
    val p = LocalBemPalette.current
    val targets = linkedMapOf("" to stringResource(R.string.library_targets))
    models.forEach { targets[it.targetKey] = it.target }
    val filters = linkedMapOf(
        "" to stringResource(R.string.library_all),
        BemLibraryView.ACTIVE to stringResource(R.string.library_enabled),
        BemLibraryView.STARRED to stringResource(R.string.library_favorites),
        BemLibraryView.UNGROUPED to stringResource(R.string.library_ungrouped),
    )
    val groups = state.shelf.groups
    for (name in groups.keys) filters[BemLibraryView.GROUP + name] = name
    val group = if (state.filter.startsWith(BemLibraryView.GROUP))
        groups[state.filter.removePrefix(BemLibraryView.GROUP)] else null
    val favorites = state.shelf.favorites
    val query = state.query.trim()
    val visible = models.filter { model ->
        (state.target.isEmpty() || state.target == model.targetKey) && model.matches(query) &&
            when (state.filter) {
                BemLibraryView.STARRED -> model.id in favorites
                BemLibraryView.ACTIVE -> model.enabled
                BemLibraryView.UNGROUPED -> groups.values.none { model.id in it }
                else -> group == null || model.id in group
            }
    }
    var byTarget by remember { mutableStateOf<Boolean?>(null) }
    var search by remember { mutableStateOf(false) }
    val focus = LocalFocusManager.current
    val picker = byTarget
    Column(Modifier.fillMaxSize()) {
        if (picker != null) {
            val options = if (picker) targets else filters
            val selected = if (picker) state.target else state.filter
            Row(Modifier.padding(vertical = 5.dp), verticalAlignment = Alignment.CenterVertically) {
                Chip(Text.of("‹ 返回")) { byTarget = null }
                Spacer(Modifier.weight(1f))
                Txt(stringResource(if (picker) R.string.bem_filter_character else R.string.library_filter), p.text2, 13)
            }
            LazyColumn(verticalArrangement = Arrangement.spacedBy(4.dp)) {
                items(options.keys.toList()) { key ->
                    Chip(options.getValue(key), Modifier.fillMaxWidth(), key == selected) {
                        if (picker) state.target = key else state.filter = key
                        byTarget = null
                    }
                }
            }
            return@Column
        }
        Row(Modifier.fillMaxWidth().padding(vertical = 5.dp), horizontalArrangement = Arrangement.spacedBy(5.dp),
            verticalAlignment = Alignment.CenterVertically) {
            if (search) {
                Box(Modifier.weight(1f)) {
                    BemTextInput(state.query, stringResource(R.string.library_search), {
                        focus.clearFocus()
                        search = false
                    }) { state.query = it }
                }
                Chip(Text.of("完成")) { focus.clearFocus(); search = false }
            } else {
                Chip(targets.getValue(state.target) + " ▾", Modifier.weight(1.2f), state.target.isNotEmpty()) { byTarget = true }
                Chip(filters[state.filter].orEmpty() + " ▾", Modifier.weight(1f), state.filter.isNotEmpty()) { byTarget = false }
                Chip(if (query.isEmpty()) Text.of("搜索") else query, Modifier.widthIn(max = 75.dp), query.isNotEmpty()) {
                    search = true
                }
                if (group == null) {
                    Chip(stringResource(R.string.library_disable), enabled = !state.busy && models.any { it.enabled }) {
                        state.setEnabled(models.filter { it.enabled }, false)
                    }
                }
            }
        }
        Row(Modifier.fillMaxWidth().padding(bottom = 5.dp), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            Chip(stringResource(R.string.bem_compatibility_mode), Modifier.weight(1f),
                state.compatibilityMode, !state.busy, state::switchCompatibility)
            if (drivers?.sceneProbe == true) Chip(Text.of("导出在场角色"), click = drivers::capture)
        }
        if (group != null) {
            val members = models.filter { it.id in group }
            Row(Modifier.fillMaxWidth().padding(bottom = 5.dp), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                Chip(stringResource(R.string.library_enable_group), Modifier.weight(1f), true, !state.busy && members.isNotEmpty()) {
                    state.setEnabled(members, true)
                }
                Chip(stringResource(R.string.library_disable_group), Modifier.weight(1f), enabled = !state.busy && members.any { it.enabled }) {
                    state.setEnabled(members, false)
                }
            }
        }
        if (visible.isEmpty()) {
            Box(Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
                Txt(stringResource(if (models.isEmpty()) R.string.library_empty else R.string.library_none), p.text2, 14)
            }
        } else {
            LazyVerticalGrid(
                columns = GridCells.Adaptive(129.dp * LocalDensity.current.fontScale.coerceAtLeast(1f)),
                state = grid, verticalArrangement = Arrangement.spacedBy(6.dp),
                horizontalArrangement = Arrangement.spacedBy(6.dp), contentPadding = PaddingValues(bottom = 7.dp),
            ) {
                items(visible, key = { it.generation }) { model -> ModelCard(model, state, Modifier.fillMaxWidth()) }
            }
        }
    }
}

@Composable
private fun ChooseModels(state: OverlayLibraryState, edit: LibraryEditor) {
    var selected by remember(edit) { mutableStateOf(edit.initial) }
    Column(Modifier.fillMaxSize(), verticalArrangement = Arrangement.spacedBy(5.dp)) {
        GroupLabel(stringResource(R.string.library_selection))
        LazyColumn(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(4.dp)) {
            items(edit.items, key = { it.generation }) { model ->
                Chip(model.target + " · " + model.name, Modifier.fillMaxWidth(), model.id in selected) {
                    selected = if (model.id in selected) selected - model.id
                        else (selected - edit.conflicts[model.id].orEmpty()) + model.id
                }
            }
        }
        Row(Modifier.padding(bottom = 6.dp), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            Chip(stringResource(android.R.string.cancel), Modifier.weight(1f)) { state.chooser = null }
            Chip(stringResource(R.string.library_enable), Modifier.weight(1f), true, selected.isNotEmpty() && !state.busy) {
                state.choose(edit, selected)
            }
        }
    }
}

@Composable
private fun ConfirmReplacement(state: OverlayLibraryState, replacement: OverlayLibraryState.Replacement) {
    val p = LocalBemPalette.current
    Column(Modifier.fillMaxSize().padding(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
        GroupLabel(stringResource(if (replacement.globals.isEmpty()) R.string.library_replace_title else R.string.bem_enable_global))
        Column(Modifier.weight(1f).verticalScroll(rememberScrollState())) {
            if (replacement.globals.isNotEmpty()) {
                Txt(stringResource(R.string.bem_global_warning), p.text2, 13)
                replacement.globals.forEach { Txt(it, p.text, 15, modifier = Modifier.padding(vertical = 6.dp)) }
            }
            if (replacement.names.isNotEmpty()) Txt(stringResource(R.string.library_conflict), p.text2, 13)
            replacement.names.forEach { Txt(it, p.text, 15, modifier = Modifier.padding(top = 6.dp)) }
        }
        Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            Chip(stringResource(android.R.string.cancel), Modifier.weight(1f)) { state.replacement = null }
            Chip(stringResource(if (replacement.names.isEmpty()) R.string.bem_enable else R.string.library_replace),
                Modifier.weight(1f), true, !state.busy, replacement.confirm)
        }
    }
}

@Composable
private fun Details(state: OverlayLibraryState, model: LibraryModel, drivers: OverlayDrivers?) {
    val playback = remember(model.generation, drivers) {
        if (drivers != null && (model.entry.optJSONArray("drivers")?.length() ?: 0) > 0)
            ModelPlayback(drivers, model.generation) else null
    }
    LaunchedEffect(playback) { playback?.watch() }
    val context = LocalContext.current
    val p = LocalBemPalette.current
    Column(Modifier.fillMaxSize()) {
        Row(Modifier.fillMaxWidth().padding(vertical = 3.dp),
            horizontalArrangement = Arrangement.spacedBy(5.dp), verticalAlignment = Alignment.CenterVertically) {
            Chip(Text.of("‹ 返回")) { state.generation = null }
            Txt(model.name, p.text, 14, weight = FontWeight.Bold, maxLines = 1, modifier = Modifier.weight(1f))
            if (model.web) {
                Chip(stringResource(if (state.author) R.string.library_standard else R.string.library_web)) {
                    state.author = !state.author
                }
            }
            ModelSwitch(model, state)
        }
        if (state.author && model.web) {
            val page = rememberBemWebPanel(model.generation, state.preview, playback) { message ->
                state.author = false
                if (message != 0) Toast.makeText(context, message, Toast.LENGTH_SHORT).show()
            }
            page.Content(Modifier.fillMaxSize().padding(bottom = 7.dp))
        } else StandardDetails(state, model, playback)
    }
}

@Composable
private fun StandardDetails(state: OverlayLibraryState, model: LibraryModel, playback: ModelPlayback?) {
    val context = LocalContext.current
    val p = LocalBemPalette.current
    var snapshot by remember { mutableStateOf<JSONObject?>(null) }
    var failed by remember { mutableStateOf(false) }
    LaunchedEffect(model) {
        try {
            snapshot = withContext(Dispatchers.Default) {
                BemWebModel.snapshot(model.entry, BemPackageAssets.metadata(context, model.entry), Text.of("外观"))
            }
            failed = false
        } catch (e: kotlinx.coroutines.CancellationException) { throw e }
        catch (_: Exception) { failed = true }
    }
    if (failed) {
        Txt(Text.of("模型列表格式不可用"), p.text2)
        return
    }
    val data = snapshot ?: return
    val schema = data.getJSONObject("schema")
    val saved = data.getJSONObject("state")
    val visible = saved.getJSONArray("availableGroups").strings()
    val active = saved.getJSONArray("availableParameters").strings()
    Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(bottom = 7.dp),
        verticalArrangement = Arrangement.spacedBy(5.dp)) {
        val meta = listOf(model.target, model.author, model.version).filter(String::isNotBlank)
        Txt(meta.joinToString("  ·  "), p.text2, 13, maxLines = 2)
        val groups = schema.getJSONArray("groups")
        for (i in 0 until groups.length()) {
            val group = groups.getJSONObject(i)
            val id = group.getString("id")
            if (id !in visible) continue
            val choices = group.getJSONArray("choices")
            val allowed = saved.getJSONObject("availableChoices").getJSONArray(id).strings()
            val selected = saved.getJSONObject("options").getString(id)
            GroupLabel(group.getString("name"))
            FlowRow(horizontalArrangement = Arrangement.spacedBy(5.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                for (n in 0 until choices.length()) {
                    val choice = choices.getJSONObject(n)
                    val option = choice.getString("id")
                    Chip(choice.getString("name"), selected = option == selected, enabled = !state.busy && option in allowed) {
                        if (option != selected) state.change(model, JSONObject().put("options", JSONObject().put(id, option)))
                    }
                }
            }
        }
        val params = schema.getJSONArray("parameters")
        for (i in 0 until params.length()) {
            val param = params.getJSONObject(i)
            val id = param.getString("id")
            if (id !in active) continue
            val from = param.getInt("min")
            val to = param.getInt("max")
            val value = saved.getJSONObject("parameters").getInt(id)
            var draft by remember(id, data) { mutableIntStateOf(value) }
            Txt(param.getString("name") + "   " + draft / 1000.0, p.text, 14)
            ThinSlider((draft - from).toFloat() / (to - from).coerceAtLeast(1),
                { draft = BemParameters.snap(param, from + (it * (to - from)).roundToInt()) },
                Modifier.fillMaxWidth(), !state.busy && to > from, param.getString("name"),
                onFinished = {
                    if (draft != value) state.change(model, JSONObject().put("parameters", JSONObject().put(id, draft)))
                })
        }
        if (playback != null) DriverControls(playback)
        if (groups.length() + params.length() > 0) {
            Chip(stringResource(R.string.library_restore), Modifier.fillMaxWidth(), enabled = !state.busy) {
                state.change(model, null)
            }
        }
    }
}

private fun JSONArray.strings() = (0 until length()).map { getString(it) }.toSet()

@Composable
private fun DriverControls(playback: ModelPlayback) {
    val scope = rememberCoroutineScope()
    val context = LocalContext.current
    val drivers = remember(playback.json) { JSONArray(playback.json) }
    for (i in 0 until drivers.length()) {
        val item = drivers.getJSONObject(i)
        val id = item.getString("id")
        val state = item.getInt("state")
        val speed = item.getInt("speed")
        fun send(method: String, value: Int? = null) {
            scope.launch {
                val args = JSONObject().put("id", id)
                if (value != null) args.put("speed", value)
                if (playback.command(method, args) != null)
                    Toast.makeText(context, Text.of("当前模型动效不可用"), Toast.LENGTH_SHORT).show()
            }
        }
        var draft by remember(id, speed) { mutableIntStateOf(speed) }
        val label = Text.of(when (state) { 1 -> "播放中"; 2 -> "已暂停"; 3 -> "播放完成"; else -> "已停止" })
        GroupLabel(item.getString("name") + " · " + label)
        Row(horizontalArrangement = Arrangement.spacedBy(5.dp)) {
            Chip(Text.of(if (state == 3) "重播" else if (state == 2) "继续" else "开始"), Modifier.weight(1f),
                selected = state == 1) { send("play") }
            Chip(Text.of("暂停"), Modifier.weight(1f), selected = state == 2, enabled = state == 1) { send("pause") }
            Chip(Text.of("停止"), Modifier.weight(1f), selected = state == 0) { send("stop") }
        }
        Row(verticalAlignment = Alignment.CenterVertically) {
            Txt(String.format(java.util.Locale.ROOT, "%.2f×", draft / 1000.0), LocalBemPalette.current.text, 13,
                modifier = Modifier.width(55.dp))
            ThinSlider((draft - 250) / 3750f, { draft = 250 + (it * 75).roundToInt() * 50 },
                Modifier.weight(1f), label = item.getString("name") + Text.of(" 速度"),
                onFinished = { if (draft != speed) send("speed", draft) })
        }
    }
}
