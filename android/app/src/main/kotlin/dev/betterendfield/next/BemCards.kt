package dev.betterendfield.next

import android.app.AlertDialog
import android.graphics.BitmapFactory
import android.graphics.ImageDecoder
import android.graphics.Rect
import android.view.ViewTreeObserver
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.layout.positionInRoot
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.platform.LocalWindowInfo
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.window.Dialog
import dev.betterendfield.next.ui.*
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import kotlin.math.PI
import kotlin.math.cos
import kotlin.math.sin

@Composable
internal fun ModelLibrary(library: BemLibraryView, rows: BemSettingsState) {
    val detail = library.current
    Column(Modifier.fillMaxWidth()) {
        PageHeader(detail?.name ?: stringResource(R.string.custom_model_page), "‹", library::back)
        Column(
            Modifier.fillMaxWidth().padding(horizontal = 12.dp),
            verticalArrangement = Arrangement.spacedBy(10.dp),
        ) {
            if (detail != null) DetailCard(library, detail)
            else Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                listOf(R.string.library_models, R.string.library_settings, R.string.library_sources)
                    .forEachIndexed { index, title ->
                        ActionButton(stringResource(title), library.section == index,
                            Modifier.weight(1f)) { library.tab(index) }
                    }
            }
            if (rows.current.isNotEmpty()) SettingsCards(rows.current)
            if (library.isBrowsing) Browser(library)
            Spacer(Modifier.height(5.dp))
        }
    }
    library.editor?.let { edit ->
        key(edit) { EditorDialog(library, edit) }
    }
}

@Composable
private fun Browser(library: BemLibraryView) {
    val models = library.models
    val p = LocalBemPalette.current
    val groups = library.shelf.groups
    val favorites = library.shelf.favorites
    val activeGroup = library.group
    val selectedMembers = groups[activeGroup].orEmpty()
    val query = library.query.trim()
    val visible = models.filter { model ->
        (library.target.isEmpty() || library.target == model.targetKey) && model.matches(query) &&
            when (library.filter) {
                BemLibraryView.STARRED -> model.id in favorites
                BemLibraryView.ACTIVE -> model.enabled
                BemLibraryView.UNGROUPED -> groups.values.none { model.id in it }
                else -> activeGroup.isEmpty() || model.id in selectedMembers
            }
    }
    BemCard {
        BemTextInput(library.query, stringResource(R.string.library_search)) { library.query = it }
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(7.dp)) {
            val targets = linkedMapOf("" to stringResource(R.string.library_targets))
            models.forEach { targets[it.targetKey] = it.target }
            val filters = linkedMapOf(
                "" to stringResource(R.string.library_all),
                BemLibraryView.ACTIVE to stringResource(R.string.library_enabled),
                BemLibraryView.STARRED to stringResource(R.string.library_favorites),
                BemLibraryView.UNGROUPED to stringResource(R.string.library_ungrouped),
            )
            groups.keys.forEach { name ->
                filters[BemLibraryView.GROUP + name] = stringResource(R.string.library_group_label, name)
            }
            Selector(Modifier.weight(1f), R.string.bem_filter_character, targets, library.target) {
                library.target = it
            }
            Selector(Modifier.weight(1f), R.string.library_filter, filters, library.filter) {
                library.filter = it
            }
        }
        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
            Txt(stringResource(R.string.library_count, visible.size, models.size), p.text2, 13,
                mono = true, modifier = Modifier.weight(1f))
            TextAction(R.string.library_new_group) {
                library.editor = LibraryEditor("", models, emptySet())
            }
            TextAction(R.string.library_disable, enabled = !library.busy && models.any { it.enabled }) {
                library.disableAll()
            }
        }
        if (activeGroup.isNotEmpty()) {
            BemDivider()
            Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                Txt(activeGroup, p.text, weight = FontWeight.Bold, maxLines = 2, modifier = Modifier.weight(1f))
                TextAction(R.string.library_edit_group) {
                    library.editor = LibraryEditor(activeGroup, models, selectedMembers)
                }
                TextAction(R.string.library_delete_group) { library.deleteGroup() }
            }
            val items = library.members
            Row(Modifier.fillMaxWidth().padding(bottom = 7.dp), horizontalArrangement = Arrangement.spacedBy(7.dp)) {
                ActionButton(stringResource(R.string.library_enable_group), true, Modifier.weight(1f),
                    !library.busy && items.isNotEmpty()) { library.setEnabled(items, true) }
                ActionButton(stringResource(R.string.library_disable_group), false, Modifier.weight(1f),
                    !library.busy && items.any { it.enabled }) { library.setEnabled(items, false) }
            }
        }
    }
    if (visible.isEmpty()) {
        BemCard {
            Txt(stringResource(if (models.isEmpty()) R.string.library_empty else R.string.library_none),
                p.text2, 14, modifier = Modifier.padding(vertical = 12.dp))
        }
    } else {
        // The native hosts already scroll this page. Avoid an unbounded nested LazyVerticalGrid.
        val viewport = rememberCardViewport()
        BoxWithConstraints(Modifier.fillMaxWidth()) {
            val gap = 9.dp
            val density = LocalDensity.current
            // The native rail first measures with UNSPECIFIED width during a rotation.
            // Resolve that pass against the window, then use the measured content width.
            val available = if (constraints.hasBoundedWidth) maxWidth else with(density) {
                LocalWindowInfo.current.containerSize.width.toDp()
            }
            val cell = 142.dp * density.fontScale.coerceAtLeast(1f)
            val columns = ((available + gap) / (cell + gap)).toInt().coerceAtLeast(1)
            val cardWidth = (available + gap) / columns - gap
            Column(verticalArrangement = Arrangement.spacedBy(gap)) {
                visible.chunked(columns).forEach { line ->
                    var range by remember { mutableStateOf(IntRange.EMPTY) }
                    val nearViewport by remember(viewport) {
                        derivedStateOf { range.last >= viewport.value.first && range.first <= viewport.value.last }
                    }
                    Row(Modifier.fillMaxWidth().onGloballyPositioned { coords ->
                        val y = coords.positionInRoot().y.toInt()
                        range = y until (y + coords.size.height)
                    }, horizontalArrangement = Arrangement.spacedBy(gap)) {
                        line.forEach { model ->
                            key(model.id) {
                                ModelCard(model, library, Modifier.width(cardWidth), nearViewport) { library.menu(model) }
                            }
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun TextAction(label: Int, enabled: Boolean = true, click: () -> Unit) {
    val p = LocalBemPalette.current
    Box(Modifier.heightIn(min = 43.dp).clickable(enabled = enabled, role = Role.Button, onClick = click)
        .padding(horizontal = 7.dp), contentAlignment = Alignment.Center) {
        Txt(stringResource(label), if (enabled) p.accent else p.text3.copy(alpha = .62f), 13,
            weight = FontWeight.SemiBold, maxLines = 2)
    }
}

@Composable
internal fun BemTextInput(
    text: String, hint: String, onSearch: (() -> Unit)? = null, change: (String) -> Unit,
) {
    val p = LocalBemPalette.current
    val clear = stringResource(R.string.library_clear)
    Row(
        Modifier.fillMaxWidth().padding(vertical = 8.dp).background(p.field, p.controlShape)
            .border(1.dp, p.border, p.controlShape).padding(start = 11.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        BasicTextField(
            text, change, Modifier.weight(1f).semantics { contentDescription = hint }.padding(vertical = 11.dp),
            textStyle = TextStyle(color = p.text, fontSize = 14.sp), singleLine = true,
            keyboardOptions = if (onSearch != null) KeyboardOptions(imeAction = ImeAction.Search)
                else KeyboardOptions.Default,
            keyboardActions = if (onSearch != null) KeyboardActions(onSearch = { onSearch() })
                else KeyboardActions.Default,
            cursorBrush = SolidColor(p.accent),
            decorationBox = { field ->
                Box {
                    if (text.isEmpty()) Txt(hint, p.text3, 14, maxLines = 1)
                    field()
                }
            },
        )
        if (text.isNotEmpty()) {
            Box(Modifier.size(38.dp).semantics { contentDescription = clear }.clickable { change("") },
                contentAlignment = Alignment.Center) { Txt("×", p.text2, 20) }
        }
    }
}

@Composable
private fun Selector(
    modifier: Modifier, title: Int, labels: Map<String, String>, current: String, onSelected: (String) -> Unit,
) {
    val p = LocalBemPalette.current
    val context = LocalContext.current
    Row(
        modifier.heightIn(min = 43.dp).clip(p.controlShape).background(p.field)
            .border(1.dp, p.border, p.controlShape).clickable(role = Role.Button) {
                val keys = labels.keys.toList()
                AlertDialog.Builder(context).setTitle(title)
                    .setSingleChoiceItems(labels.values.toTypedArray(), keys.indexOf(current)) { dialog, which ->
                        onSelected(keys[which])
                        dialog.dismiss()
                    }.setNegativeButton(android.R.string.cancel, null).show()
            }.padding(horizontal = 10.dp, vertical = 6.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Txt(labels[current] ?: labels.values.first(), p.text, 13, maxLines = 2, modifier = Modifier.weight(1f))
        Txt("▾", p.accent, 14)
    }
}

/** The parent ScrollView moves the whole ComposeView. Observe that viewport
 * once, since Compose visibility events alone miss new rows after a host scroll. */
@Composable
private fun rememberCardViewport(): State<IntRange> {
    val view = LocalView.current
    val visible = remember(view) { mutableStateOf(IntRange.EMPTY) }
    DisposableEffect(view) {
        val area = Rect()
        fun update() {
            visible.value = if (view.getLocalVisibleRect(area)) {
                val extra = area.height() / 2
                (area.top - extra)..(area.bottom + extra)
            } else IntRange.EMPTY
        }
        val tree = view.viewTreeObserver
        val scroll = ViewTreeObserver.OnScrollChangedListener(::update)
        val layout = ViewTreeObserver.OnGlobalLayoutListener(::update)
        tree.addOnScrollChangedListener(scroll)
        tree.addOnGlobalLayoutListener(layout)
        update()
        onDispose {
            if (tree.isAlive) {
                tree.removeOnScrollChangedListener(scroll)
                tree.removeOnGlobalLayoutListener(layout)
            }
        }
    }
    return visible
}

@Composable
internal fun ModelCard(
    model: LibraryModel, library: ModelCardActions, modifier: Modifier, nearViewport: Boolean = true,
    menu: (() -> Unit)? = null,
) {
    val p = LocalBemPalette.current
    val open = Modifier.clickable(role = Role.Button) { library.open(model) }
    val compact = menu == null
    Column(modifier.clip(p.cardShape).background(p.paper)
        .border(if (model.enabled) 2.dp else 1.dp, if (model.enabled) p.accent else p.border, p.cardShape)
        .then(if (compact) Modifier else open).padding(if (compact) 4.dp else 6.dp)) {
        Box(Modifier.fillMaxWidth().aspectRatio(if (compact) 1.72f else 1.35f)
            .clip(p.controlShape).background(p.field).then(if (compact) Modifier
                .semantics { contentDescription = model.name }.then(open) else Modifier)) {
            if (nearViewport) Cover(model, compact)
            if (menu != null) {
                val label = stringResource(R.string.library_more, model.name)
                Box(Modifier.align(Alignment.TopStart).size(42.dp).semantics { contentDescription = label }
                    .clickable(role = Role.Button, onClick = menu), contentAlignment = Alignment.Center) {
                    Box(Modifier.size(30.dp).background(p.surface, CircleShape)
                        .border(1.dp, p.borderSoft, CircleShape), contentAlignment = Alignment.Center) {
                        Txt("⋯", p.text, 18, weight = FontWeight.Bold)
                    }
                }
            }
            Favorite(model, library, Modifier.align(Alignment.TopEnd))
            if (model.web) Txt(stringResource(R.string.library_web), p.signalInk, 11,
                weight = FontWeight.Bold,
                modifier = Modifier.align(Alignment.BottomStart).background(p.signal)
                    .padding(horizontal = 6.dp, vertical = 3.dp))
        }
        if (!compact) {
            Txt(model.name, p.text, 15, weight = FontWeight.SemiBold, maxLines = 1,
                modifier = Modifier.padding(top = 6.dp, start = 6.dp, end = 5.dp))
        }
        Row(Modifier.fillMaxWidth().padding(start = if (compact) 3.dp else 6.dp), verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) {
                if (model.tags.isNotEmpty()) Txt(model.tags, p.accent, 12, maxLines = 1)
                if (compact) Txt(model.name, p.text, 13, weight = FontWeight.SemiBold, maxLines = 1)
                Txt(model.target, if (model.enabled) p.accent else p.text2, if (compact) 11 else 12, maxLines = 1)
            }
            ModelSwitch(model, library)
        }
    }
}

@Composable
internal fun ModelSwitch(model: LibraryModel, library: ModelCardActions) {
    SquareSwitch(model.enabled, { library.setEnabled(listOf(model), !model.enabled) },
        enabled = !library.busy, label = stringResource(R.string.library_active, model.name))
}

@Composable
private fun Favorite(model: LibraryModel, library: ModelCardActions, modifier: Modifier = Modifier) {
    val p = LocalBemPalette.current
    val favorite = model.id in library.shelf.favorites
    val label = stringResource(if (favorite) R.string.library_unstar else R.string.library_star, model.name)
    Box(modifier.size(42.dp).semantics { contentDescription = label }
        .toggleable(favorite, enabled = !library.busy, role = Role.Checkbox) { library.shelf.star(model.id) },
        contentAlignment = Alignment.Center) {
        Canvas(Modifier.size(30.dp).background(p.surface, CircleShape)
            .border(1.dp, p.borderSoft, CircleShape).padding(6.dp)) {
            val path = Path()
            repeat(10) { side ->
                val radius = size.minDimension * if (side % 2 == 0) .5f else .25f
                val angle = (side - 2.5) * PI / 5
                val x = center.x + radius * cos(angle).toFloat()
                val y = center.y + radius * sin(angle).toFloat()
                if (side == 0) path.moveTo(x, y) else path.lineTo(x, y)
            }
            path.close()
            if (favorite) drawPath(path, Color(0xFFFFD340))
            drawPath(path, if (favorite) Color(0xFFA06200) else p.text3, style = Stroke(1.5.dp.toPx()))
        }
    }
}

private val coverReaders = Dispatchers.IO.limitedParallelism(2)

@Composable
private fun BoxScope.Cover(model: LibraryModel, compact: Boolean = false) {
    val context = LocalContext.current
    val image by produceState<ImageBitmap?>(null, model.generation, model.cover, model.coverStamp) {
        value = withContext(coverReaders) {
            val cover = try {
                model.cover?.let { file ->
                    ImageDecoder.decodeBitmap(ImageDecoder.createSource(file)) { decoder, info, _ ->
                        val edge = maxOf(info.size.width, info.size.height)
                        if (edge > 360) decoder.setTargetSize(
                            (info.size.width * 360L / edge).toInt().coerceAtLeast(1),
                            (info.size.height * 360L / edge).toInt().coerceAtLeast(1),
                        )
                    }
                }
            } catch (_: Exception) { null }
            val bitmap = cover ?: try {
                BemCardIcon.open(context, model.entry)?.use { BitmapFactory.decodeStream(it) }
            } catch (_: Exception) { null }
            bitmap?.asImageBitmap()
        }
    }
    val bitmap = image
    if (bitmap != null) {
        val wideCover = model.cover != null && bitmap.width > bitmap.height * 1.25f
        Image(bitmap, null, Modifier.fillMaxSize(), contentScale = if (wideCover || compact) ContentScale.Crop else ContentScale.Fit,
            alignment = if (compact) androidx.compose.ui.BiasAlignment(0f, -.35f) else Alignment.Center)
    } else {
        val label = if (model.target.isBlank() || model.target == model.targetKey.substringAfter(':') ||
            model.target == BemOptions.targetLabel(model.targetKey)) model.name.trim() else model.target.trim()
        Txt(if (label.isEmpty()) "BEM" else label.substring(0, label.offsetByCodePoints(0, 1)),
            LocalBemPalette.current.accent, 27, weight = FontWeight.Bold,
            modifier = Modifier.align(Alignment.Center))
    }
}

@Composable
private fun DetailCard(library: BemLibraryView, model: LibraryModel) {
    val p = LocalBemPalette.current
    BemCard {
        Row(Modifier.fillMaxWidth().padding(vertical = 6.dp), verticalAlignment = Alignment.CenterVertically) {
            Box(Modifier.fillMaxWidth(.38f).heightIn(max = 180.dp).aspectRatio(1.12f)
                .clip(p.controlShape).background(p.field)) { Cover(model) }
            Spacer(Modifier.width(12.dp))
            Column(Modifier.weight(1f)) {
                Txt(model.target, p.text, 16, weight = FontWeight.Bold)
                val meta = listOf(model.tags, model.author, model.version).filter { it.isNotBlank() }
                if (meta.isNotEmpty()) Txt(meta.joinToString(" · "), p.text2, 13, maxLines = 3)
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Favorite(model, library)
                    Spacer(Modifier.weight(1f))
                    ModelSwitch(model, library)
                }
            }
        }
        if (model.web) {
            ActionButton(stringResource(R.string.library_web), true,
                Modifier.fillMaxWidth().padding(bottom = 6.dp)) { library.open(model) }
        }
        Row(Modifier.fillMaxWidth().padding(bottom = 6.dp), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            ActionButton(stringResource(R.string.library_group_add), false, Modifier.weight(1f)) {
                library.assign(model)
            }
            ActionButton(stringResource(R.string.library_cover), false, Modifier.weight(1f)) {
                library.pickCover(model)
            }
        }
        if (model.custom) {
            TextAction(R.string.library_reset_cover) { library.cover(model, null) }
        }
    }
}

@Composable
private fun EditorDialog(library: BemLibraryView, edit: LibraryEditor) {
    val p = LocalBemPalette.current
    val title = when {
        edit.choosing -> R.string.library_selection
        edit.name.isEmpty() -> R.string.library_new_group
        else -> R.string.library_edit_group
    }
    var selected by remember { mutableStateOf(edit.initial) }
    var name by remember { mutableStateOf(edit.name) }
    var query by remember { mutableStateOf("") }
    val duplicate = !edit.choosing && library.shelf.groups.keys.any {
        it != edit.name && it.equals(name.trim(), ignoreCase = true)
    }
    val valid = if (edit.choosing) selected.isNotEmpty() else name.isNotBlank() && !duplicate
    val maxHeight = with(LocalDensity.current) { LocalWindowInfo.current.containerSize.height.toDp() * .8f }
    Dialog(onDismissRequest = { library.editor = null }) {
        Column(Modifier.fillMaxWidth().heightIn(max = maxHeight)
            .clip(p.cardShape).background(p.surface).padding(horizontal = 12.dp, vertical = 9.dp)) {
            // Keep the confirmation actions reachable in landscape with the keyboard open.
            LazyColumn(Modifier.weight(1f, fill = false)) {
                item { GroupLabel(stringResource(title)) }
                if (!edit.choosing) item {
                    BemTextInput(name, stringResource(R.string.library_group_name)) { name = it }
                    if (duplicate) Txt(stringResource(R.string.library_group_duplicate), p.accent, 13)
                }
                if (edit.items.isNotEmpty()) {
                    item { BemTextInput(query, stringResource(R.string.library_search)) { query = it } }
                    val visible = edit.items.filter { it.matches(query.trim()) }
                    if (visible.isEmpty()) item { Txt(stringResource(R.string.library_none), p.text2) }
                    items(visible, key = { it.id }) { model ->
                        val checked = model.id in selected
                        Row(
                            Modifier.fillMaxWidth().heightIn(min = 52.dp)
                                .toggleable(checked, role = Role.Checkbox) { next ->
                                    selected = if (next) (selected - edit.conflicts[model.id].orEmpty()) + model.id
                                        else selected - model.id
                                }.padding(vertical = 6.dp),
                            verticalAlignment = Alignment.CenterVertically,
                        ) {
                            Box(Modifier.size(22.dp).background(if (checked) p.signal else p.field, p.controlShape)
                                .border(1.dp, if (checked) p.accent else p.border, p.controlShape),
                                contentAlignment = Alignment.Center) {
                                if (checked) Txt("✓", p.signalInk, 14, weight = FontWeight.Bold)
                            }
                            Spacer(Modifier.width(10.dp))
                            Column(Modifier.weight(1f)) {
                                Txt(model.name, p.text, 14, maxLines = 2, weight = FontWeight.SemiBold)
                                Txt(model.target, p.text2, 12, maxLines = 1)
                            }
                        }
                        BemDivider()
                    }
                }
            }
            Row(Modifier.fillMaxWidth().padding(top = 10.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                ActionButton(stringResource(android.R.string.cancel), false, Modifier.weight(1f)) {
                    library.editor = null
                }
                ActionButton(stringResource(if (edit.choosing) R.string.library_enable else R.string.library_save),
                    true, Modifier.weight(1f), valid) { library.saveSelection(name.trim(), selected) }
            }
        }
    }
}
