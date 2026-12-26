package dev.betterendfield.next.ui

import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.IntrinsicSize
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.systemBarsPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.ComposeView
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.error
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.viewinterop.AndroidView

/**
 * Rows the Java side hands over. The activity keeps owning the settings and the
 * strings; these only describe what to draw and where a tap goes.
 */
sealed class BemRow {
    abstract val id: String
}

class BemToggle(
    override val id: String,
    val title: String,
    val checked: Boolean,
    val available: Boolean,
    val onChanged: BemBoolListener,
) : BemRow()

class BemSlider(
    override val id: String,
    val title: String,
    val valueText: String,
    val fraction: Float,
    val available: Boolean,
    val onChanged: BemFloatListener,
) : BemRow()

class BemAction(
    override val id: String,
    val title: String,
    val primary: Boolean,
    val onClick: Runnable,
) : BemRow()

/** A small monospace caption inside a group, such as a style selector heading. */
class BemCaption(override val id: String, val text: String) : BemRow()

/** A row that shows the current option and opens a picker when tapped. */
class BemChoice @JvmOverloads constructor(
    override val id: String,
    val title: String,
    val value: String,
    val onClick: Runnable,
    val wideValue: Boolean = false,
) : BemRow()

class BemVoicePack(
    override val id: String,
    val position: Int,
    val title: String,
    val detail: String,
    val checked: Boolean,
    val available: Boolean,
    val onChanged: BemBoolListener,
    val canMoveDown: Boolean,
    val up: BemActionItem,
    val down: BemActionItem,
    val remove: BemActionItem,
) : BemRow()

/** A stored entry with its value and a small text action, such as a rule to delete. */
class BemEntry(
    override val id: String,
    val title: String,
    val value: String,
    val action: String,
    val onAction: Runnable,
) : BemRow()

/**
 * A line the user can tick, with a small action on the right. Used where a
 * selection feeds a bulk action while the line itself has its own switch.
 */
class BemPick(
    override val id: String,
    val title: String,
    val value: String,
    val checked: Boolean,
    val available: Boolean,
    val action: String,
    val onChecked: BemBoolListener,
    val onAction: Runnable,
) : BemRow()

/** A read-only line, used for addresses and other values worth copying. */
class BemText(override val id: String, val text: String) : BemRow()

/** The page header of the about page: application mark, name and version. */
class BemBrand(
    override val id: String,
    val title: String,
    val subtitle: String,
    val meta: String,
    val icon: Int,
) : BemRow()

/**
 * Text a field owns. It lives outside the row so rebuilding the page does not
 * reset what the user is typing or move the caret.
 */
class BemField(initial: String) {
    var text by mutableStateOf(initial)
}

/** A single line text field with its validation message. */
class BemInput(
    override val id: String,
    val title: String,
    val field: BemField,
    val error: String,
    val onChange: BemTextListener,
) : BemRow()

/** A row of preset colours, with the selected one outlined. */
class BemSwatches(
    override val id: String,
    val title: String,
    val colors: List<String>,
    val selected: String,
    val onPick: BemTextListener,
) : BemRow()

/** A view the page cannot draw itself, such as the colour wheel. */
class BemNative(override val id: String, val view: android.view.View) : BemRow()

/** Blank space between two groups, in dp. */
class BemGap(override val id: String, val height: Int) : BemRow()

/** A rule between two groups. The strong one starts a new block. */
class BemRule(override val id: String, val strong: Boolean) : BemRow()

/** One button inside a shared row. */
class BemActionItem(val text: String, val primary: Boolean, val onClick: Runnable)

/**
 * Several related actions side by side. One option per line wastes the whole
 * width of a phone, so actions that belong together share a row.
 */
class BemActions(override val id: String, val items: List<BemActionItem>) : BemRow()

fun interface BemTextListener {
    fun onChanged(value: String)
}

fun interface BemBoolListener {
    fun onChanged(value: Boolean)
}

fun interface BemFloatListener {
    fun onChanged(value: Float)
}

/**
 * The rows currently on screen. The activity rebuilds and submits the whole
 * list after every change, exactly like the old refreshControls() did, so there
 * is one source of truth and no half-updated page.
 */
class BemSettingsState {
    private val rows = mutableStateListOf<BemRow>()
    val current: List<BemRow> get() = rows

    fun submit(next: List<BemRow>) {
        rows.clear()
        rows.addAll(next)
    }
}

object BemSettings {
    /**
     * @param insets true when the page is the whole window. Pages hosted inside
     * the main shell must pass false: the shell already pads for the system bars,
     * and applying them twice leaves a blank band above the header.
     */
    @JvmStatic
    fun bind(
        view: ComposeView,
        title: String,
        back: String,
        onBack: Runnable,
        state: BemSettingsState,
        insets: Boolean,
    ) {
        view.setContent {
            BemTheme {
                SettingsSection(title, back, onBack, state, insets)
            }
        }
    }
}

@Composable
private fun SettingsSection(
    title: String,
    back: String,
    onBack: Runnable,
    state: BemSettingsState,
    insets: Boolean,
) {
    // The main shell and external BEM importer already own a native ScrollView.
    // Only fullscreen pages get a second, bounded column below the fixed header.
    Column(if (insets) Modifier.fillMaxSize().systemBarsPadding() else Modifier.fillMaxWidth()) {
        PageHeader(title, back, onBack)
        val scroll = if (insets) Modifier.weight(1f).verticalScroll(rememberScrollState()) else Modifier
        Column(Modifier.fillMaxWidth().then(scroll).padding(horizontal = 12.dp)) {
            SettingsCards(state.current)
            Spacer(Modifier.height(if (insets) 28.dp else 8.dp))
        }
    }
}

/** Group by the section markers supplied by Java, keeping the exact order of the controls. */
@Composable
internal fun SettingsCards(rows: List<BemRow>) {
    var next = 0
    while (next < rows.size) {
        var gap = 11
        // A BEM package can start with both a gap and a rule. Draw one break.
        while (next < rows.size) {
            val marker = rows[next]
            when {
                marker is BemGap -> gap = marker.height
                marker is BemRule && marker.strong -> Unit
                else -> break
            }
            next++
        }
        if (next == rows.size) break
        val start = next++
        while (next < rows.size) {
            val marker = rows[next]
            if (marker is BemCaption || marker is BemGap || marker is BemRule && marker.strong) break
            next++
        }
        val end = next
        if (start > 0) Spacer(Modifier.height(gap.dp))
        key(rows[start].id) {
            BemCard {
                for (i in start until end) {
                    val row = rows[i]
                    if (i > start && rows[i - 1] !is BemCaption && row !is BemRule) BemDivider()
                    key(row.id) { RowContent(row) }
                }
            }
        }
    }
}

@Composable
private fun RowContent(row: BemRow) {
    val palette = LocalBemPalette.current
    when (row) {
        is BemToggle -> ToggleRow(row)
        is BemSlider -> SliderRow(row)
        is BemAction -> ActionRow(row)
        is BemActions -> ActionsRow(row)
        is BemCaption -> CaptionRow(row)
        is BemChoice -> ChoiceRow(row)
        is BemVoicePack -> VoicePackRow(row)
        is BemEntry -> EntryRow(row)
        is BemPick -> PickRow(row)
        is BemText -> TextRow(row)
        is BemBrand -> BrandRow(row)
        is BemInput -> InputRow(row)
        is BemSwatches -> SwatchRow(row)
        is BemNative -> NativeRow(row)
        is BemGap -> Spacer(Modifier.height(row.height.dp))
        is BemRule -> Box(
            Modifier
                .fillMaxWidth()
                .height(if (row.strong) 2.dp else 1.dp)
                .background(if (row.strong) palette.border else palette.borderSoft)
        )
    }
}

/**
 * The same rows without a page header, for dialogs. The panel measures to its
 * content, so it must be hosted in a window that supplies the view tree owners
 * (androidx.activity.ComponentDialog does).
 */
object BemPanel {
    @JvmStatic
    fun bind(
        view: ComposeView,
        title: String,
        close: String,
        onClose: Runnable,
        state: BemSettingsState,
    ) {
        view.setContent {
            BemTheme {
                PanelSection(title, close, onClose, state)
            }
        }
    }
}

@Composable
private fun PanelSection(
    title: String,
    close: String,
    onClose: Runnable,
    state: BemSettingsState,
) {
    val palette = LocalBemPalette.current
    Column(
        Modifier.fillMaxWidth().clip(palette.cardShape).background(palette.surface)
            .border(1.dp, palette.border, palette.cardShape),
    ) {
        PageHeader(title, trailing = close, onTrailing = onClose, panel = true)
        Column(Modifier.heightIn(max = (LocalConfiguration.current.screenHeightDp * .65f).dp)
            .verticalScroll(rememberScrollState()).padding(horizontal = 16.dp)) {
            state.current.forEachIndexed { index, row ->
                if (index > 0) BemDivider()
                RowContent(row)
            }
            Spacer(Modifier.height(10.dp))
        }
    }
}

@Composable
private fun ToggleRow(row: BemToggle) {
    val palette = LocalBemPalette.current
    SettingRow(Modifier.alpha(if (row.available) 1f else .52f)) {
        Txt(
            row.title,
            palette.text,
            16,
            weight = FontWeight.Medium,
            modifier = Modifier.weight(1f).padding(end = 12.dp),
        )
        SquareSwitch(
            checked = row.checked,
            onToggle = { row.onChanged.onChanged(!row.checked) },
            enabled = row.available,
            label = row.title,
        )
    }
}

@Composable
private fun SliderRow(row: BemSlider) {
    val palette = LocalBemPalette.current
    Column(
        Modifier
            .fillMaxWidth()
            .alpha(if (row.available) 1f else .52f)
            .padding(vertical = 10.dp),
    ) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Txt(row.title, palette.text, 15, modifier = Modifier.weight(1f))
            Spacer(Modifier.width(6.dp))
            Txt(row.valueText, palette.accent, 14, mono = true, modifier = Modifier
                .background(palette.field, palette.controlShape)
                .border(1.dp, palette.border, palette.controlShape)
                .padding(horizontal = 9.dp, vertical = 4.dp))
        }
        Spacer(Modifier.height(6.dp))
        ThinSlider(
            value = row.fraction,
            onChange = { row.onChanged.onChanged(it) },
            enabled = row.available,
            label = row.title,
            modifier = Modifier.fillMaxWidth(),
        )
    }
}

@Composable
private fun ActionRow(row: BemAction) {
    Box(Modifier.fillMaxWidth().padding(vertical = 10.dp)) {
        ActionButton(
            text = row.title,
            primary = row.primary,
            modifier = Modifier.fillMaxWidth(),
            onClick = { row.onClick.run() },
        )
    }
}

@Composable
private fun ActionsRow(row: BemActions) {
    BoxWithConstraints(Modifier.fillMaxWidth().padding(vertical = 8.dp)) {
        val available = maxWidth.value / LocalDensity.current.fontScale
        val columns = when {
            available < 236f -> 1
            available < 328f && row.items.size > 2 -> 2
            available < 428f && row.items.size > 3 -> 2
            else -> row.items.size.coerceAtLeast(1)
        }
        Column {
            row.items.chunked(columns).forEachIndexed { line, actions ->
                if (line > 0) Spacer(Modifier.height(7.dp))
                Row(Modifier.fillMaxWidth().height(IntrinsicSize.Min)) {
                    actions.forEachIndexed { index, item ->
                        if (index > 0) Spacer(Modifier.width(7.dp))
                        ActionButton(
                            text = item.text, primary = item.primary,
                            modifier = Modifier.weight(1f).fillMaxHeight(),
                            onClick = { item.onClick.run() },
                        )
                    }
                }
            }
        }
    }
}

@Composable
private fun CaptionRow(row: BemCaption) {
    GroupLabel(row.text)
}

@Composable
private fun ChoiceRow(row: BemChoice) {
    val p = LocalBemPalette.current
    Row(
        Modifier.fillMaxWidth().heightIn(min = 52.dp)
            .clickable(role = Role.Button) { row.onClick.run() }.padding(vertical = 8.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Txt(row.title, p.text, 15, modifier = Modifier.weight(1f).padding(end = 8.dp))
        Box(Modifier.weight(if (row.wideValue) 1.8f else 1.1f), contentAlignment = Alignment.CenterEnd) {
            Row(
                Modifier.clip(p.controlShape).background(p.field).border(1.dp, p.border, p.controlShape),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Txt(row.value, if (row.wideValue && p == BemLight) p.text else p.accent, 14,
                    maxLines = if (row.wideValue) Int.MAX_VALUE else 2,
                    modifier = Modifier.weight(1f, fill = false).padding(horizontal = 8.dp, vertical = 6.dp))
                Box(
                    Modifier.background(if (p.isBa) p.signal.copy(alpha = .42f) else p.borderSoft)
                        .width(25.dp).height(34.dp),
                    contentAlignment = Alignment.Center,
                ) { Txt("›", p.text, 18) }
            }
        }
    }
}

@Composable
private fun TextRow(row: BemText) {
    Box(Modifier.fillMaxWidth().padding(vertical = 10.dp)) {
        Txt(row.text, LocalBemPalette.current.text2, 13, mono = true)
    }
}

@Composable
private fun PickRow(row: BemPick) {
    val p = LocalBemPalette.current
    Row(
        Modifier.fillMaxWidth().heightIn(min = 48.dp)
            .alpha(if (row.available) 1f else .52f).padding(vertical = 7.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Box(
            Modifier.size(37.dp, 42.dp).semantics { contentDescription = row.title }
                .toggleable(row.checked, enabled = row.available, role = Role.Checkbox) {
                    row.onChecked.onChanged(it)
                },
            contentAlignment = Alignment.CenterStart,
        ) {
            Box(
                Modifier.size(22.dp).background(if (row.checked) p.signal else p.field, p.controlShape)
                    .border(1.dp, if (row.checked) p.accent else p.border, p.controlShape),
                contentAlignment = Alignment.Center,
            ) {
                if (row.checked) Txt("✓", p.signalInk, 14, weight = FontWeight.Bold)
            }
        }
        Column(Modifier.weight(1f).padding(end = 10.dp)) {
            Txt(row.title, p.text, 15, maxLines = 2)
            if (row.value.isNotEmpty()) Txt(row.value, p.text2, 12, mono = true)
        }
        ActionButton(row.action, false, Modifier.widthIn(min = 62.dp, max = 120.dp), row.available) {
            row.onAction.run()
        }
    }
}

@Composable
private fun VoicePackRow(row: BemVoicePack) {
    val p = LocalBemPalette.current
    @Composable fun controls(modifier: Modifier) {
        Row(modifier.height(IntrinsicSize.Min), verticalAlignment = Alignment.CenterVertically) {
            listOf(row.up, row.down, row.remove).forEachIndexed { i, action ->
                if (i != 0) Spacer(Modifier.width(6.dp))
                ActionButton(
                    text = action.text, primary = false,
                    modifier = Modifier.weight(1f).fillMaxHeight(),
                    enabled = row.available && when (i) {
                        0 -> row.position > 1
                        1 -> row.canMoveDown
                        else -> true
                    },
                ) { action.onClick.run() }
            }
        }
    }
    BoxWithConstraints(Modifier.fillMaxWidth().padding(vertical = 8.dp)) {
        val wide = maxWidth.value / LocalDensity.current.fontScale >= 498f
        Column {
            Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                Txt(row.position.toString().padStart(2, '0'), p.text3, 13, mono = true,
                    modifier = Modifier.padding(end = 10.dp))
                Column(Modifier.weight(1f).padding(end = 6.dp)) {
                    Txt(row.title, p.text, 15, weight = FontWeight.Medium, maxLines = 2)
                    val activeInk = if (p == BemLight) p.text else p.accent
                    Txt(row.detail, if (row.checked) activeInk else p.text2, 12, maxLines = 2)
                }
                SquareSwitch(row.checked, { row.onChanged.onChanged(!row.checked) },
                    enabled = row.available, label = row.title)
                if (wide) controls(Modifier.padding(start = 10.dp).width(252.dp))
            }
            if (!wide) controls(Modifier.fillMaxWidth().padding(top = 6.dp))
        }
    }
}

@Composable
private fun EntryRow(row: BemEntry) {
    val p = LocalBemPalette.current
    Row(
        Modifier.fillMaxWidth().heightIn(min = 52.dp).padding(vertical = 7.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Column(Modifier.weight(1f).padding(end = 12.dp)) {
            Txt(row.title, p.text, 15)
            if (row.value.isNotEmpty()) Txt(row.value, p.accent, 13, mono = true)
        }
        ActionButton(row.action, false, Modifier.widthIn(min = 62.dp, max = 120.dp)) {
            row.onAction.run()
        }
    }
}

@Composable
private fun BrandRow(row: BemBrand) {
    val palette = LocalBemPalette.current
    Row(
        Modifier.fillMaxWidth().padding(vertical = 12.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Image(
            painter = painterResource(row.icon),
            contentDescription = row.title,
            contentScale = ContentScale.Crop,
            modifier = Modifier.size(56.dp),
        )
        Spacer(Modifier.width(14.dp))
        Column(Modifier.weight(1f)) {
            Txt(row.title, palette.text, 20, weight = FontWeight.Medium)
            Spacer(Modifier.height(4.dp))
            Txt(row.subtitle, palette.text2, 13)
            Txt(row.meta, palette.text3, 13, mono = true)
        }
    }
}

@Composable
private fun InputRow(row: BemInput) {
    val p = LocalBemPalette.current
    var focused by remember { mutableStateOf(false) }
    val invalid = row.error.isNotEmpty()
    val errorInk = if (p.bg == BemDark.bg) Color(0xFFFF9F91) else Color(0xFF9F332D)
    val stroke = when {
        invalid -> errorInk
        focused -> p.accent
        else -> p.border
    }
    Column(Modifier.fillMaxWidth().padding(vertical = 10.dp)) {
        Txt(row.title, p.text2, 12)
        Spacer(Modifier.height(6.dp))
        BasicTextField(
            value = row.field.text,
            onValueChange = {
                row.field.text = it
                row.onChange.onChanged(it)
            },
            singleLine = true,
            textStyle = TextStyle(color = p.text, fontSize = 15.sp),
            cursorBrush = SolidColor(p.accent),
            modifier = Modifier.fillMaxWidth()
                .semantics {
                    contentDescription = row.title
                    if (invalid) error(row.error)
                }
                .onFocusChanged { focused = it.isFocused }
                .clip(p.controlShape)
                .background(if (focused) p.surface else p.field)
                .border(if (focused) 2.dp else 1.dp, stroke, p.controlShape)
                .drawBehind {
                    if (p.isBa || p.technical) {
                        drawRect(if (invalid) errorInk else if (focused) p.signal else p.border,
                            Offset(0f, 7.dp.toPx()), Size(4.dp.toPx(), size.height - 14.dp.toPx()))
                    }
                }
                .padding(horizontal = 12.dp, vertical = 11.dp),
        )
        if (invalid) {
            Spacer(Modifier.height(4.dp))
            Txt(row.error, errorInk, 12)
        }
    }
}

@Composable
private fun SwatchRow(row: BemSwatches) {
    val p = LocalBemPalette.current
    Column(Modifier.fillMaxWidth().padding(vertical = 10.dp)) {
        Txt(row.title, p.text2, 12)
        Spacer(Modifier.height(6.dp))
        Row(Modifier.fillMaxWidth()) {
            row.colors.forEach { color ->
                val checked = color.equals(row.selected, ignoreCase = true)
                val shape = if (p.isBa || p.isRhine) CircleShape else p.controlShape
                Box(
                    Modifier.weight(1f).height(44.dp).semantics { contentDescription = color }
                        .selectable(checked, role = Role.RadioButton) { row.onPick.onChanged(color) },
                    contentAlignment = Alignment.Center,
                ) {
                    Box(
                        Modifier.padding(2.dp).size(38.dp)
                            .border(if (checked) 2.dp else 1.dp, if (checked) p.text else p.border, shape)
                            .padding(if (checked) 4.dp else 1.dp)
                            .background(Color(android.graphics.Color.parseColor(color)), shape),
                    )
                }
            }
        }
    }
}

@Composable
private fun NativeRow(row: BemNative) {
    key(row.view) {
        AndroidView(
            factory = { row.view },
            modifier = Modifier.fillMaxWidth().padding(vertical = 10.dp),
        )
    }
}
