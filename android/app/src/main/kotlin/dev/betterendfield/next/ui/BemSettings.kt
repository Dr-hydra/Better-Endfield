package dev.betterendfield.next.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.Image
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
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
import androidx.compose.foundation.text.BasicText
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.ComposeView
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.viewinterop.AndroidView
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.sp
import androidx.compose.ui.unit.dp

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
class BemChoice(
    override val id: String,
    val title: String,
    val value: String,
    val onClick: Runnable,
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
    val palette = LocalBemPalette.current
    Column(
        Modifier
            .fillMaxSize()
            .background(palette.bg)
            .then(if (insets) Modifier.systemBarsPadding() else Modifier),
    ) {
        PageHeader(title, back, onBack)
        Column(
            Modifier
                .weight(1f)
                .fillMaxWidth()
                .verticalScroll(rememberScrollState())
                .padding(horizontal = 16.dp),
        ) {
            Spacer(Modifier.height(4.dp))
            state.current.forEachIndexed { index, row ->
                if (index > 0) BemDivider()
                RowContent(row)
            }
            Spacer(Modifier.height(28.dp))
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
        Modifier
            .fillMaxWidth()
            .background(palette.bg),
    ) {
        PageHeader(title, trailing = close, onTrailing = onClose)
        Column(Modifier.padding(horizontal = 16.dp)) {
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
    SettingRow(Modifier.alpha(if (row.available) 1f else 0.38f)) {
        Txt(
            row.title,
            palette.text,
            16,
            weight = FontWeight.Medium,
            modifier = Modifier.weight(1f).padding(end = 12.dp),
        )
        SquareSwitch(
            checked = row.checked,
            onToggle = { if (row.available) row.onChanged.onChanged(!row.checked) },
        )
    }
}

@Composable
private fun SliderRow(row: BemSlider) {
    val palette = LocalBemPalette.current
    Column(
        Modifier
            .fillMaxWidth()
            .alpha(if (row.available) 1f else 0.38f)
            .padding(vertical = 10.dp),
    ) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Txt(row.title, palette.text, 15, modifier = Modifier.weight(1f))
            Txt(row.valueText, palette.accent, 14, mono = true)
        }
        Spacer(Modifier.height(6.dp))
        ThinSlider(
            value = row.fraction,
            onChange = { if (row.available) row.onChanged.onChanged(it) },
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
    Row(Modifier.fillMaxWidth().padding(vertical = 10.dp)) {
        row.items.forEachIndexed { index, item ->
            if (index > 0) Spacer(Modifier.width(8.dp))
            ActionButton(
                text = item.text,
                primary = item.primary,
                modifier = Modifier.weight(1f),
                onClick = { item.onClick.run() },
            )
        }
    }
}

@Composable
private fun CaptionRow(row: BemCaption) {
    Box(Modifier.fillMaxWidth().padding(top = 14.dp, bottom = 2.dp)) {
        Txt(row.text, LocalBemPalette.current.text3, 11, mono = true)
    }
}

@Composable
private fun ChoiceRow(row: BemChoice) {
    val palette = LocalBemPalette.current
    Row(
        Modifier
            .fillMaxWidth()
            .heightIn(min = 52.dp)
            .clickable { row.onClick.run() }
            .padding(vertical = 10.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Txt(row.title, palette.text, 15, maxLines = 1,
            modifier = Modifier.weight(1f).padding(end = 12.dp))
        // A long option name must not squeeze the label into a vertical column.
        Txt(row.value, palette.accent, 14, mono = true, maxLines = 1,
            modifier = Modifier.widthIn(max = 190.dp))
        Spacer(Modifier.width(8.dp))
        Txt("›", palette.text3, 20)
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
    val palette = LocalBemPalette.current
    Row(
        Modifier
            .fillMaxWidth()
            .heightIn(min = 48.dp)
            .alpha(if (row.available) 1f else 0.38f)
            .padding(vertical = 8.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Box(
            Modifier
                .size(18.dp)
                .border(1.dp, if (row.checked) palette.accent else palette.border)
                .background(if (row.checked) palette.accent else Color.Transparent)
                .clickable(enabled = row.available) { row.onChecked.onChanged(!row.checked) },
            contentAlignment = Alignment.Center,
        ) {
            if (row.checked) Box(Modifier.size(8.dp).background(palette.accentInk))
        }
        Spacer(Modifier.width(12.dp))
        Column(Modifier.weight(1f).padding(end = 12.dp)) {
            Txt(row.title, palette.text, 15, maxLines = 1)
            if (row.value.isNotEmpty()) Txt(row.value, palette.text2, 12, mono = true)
        }
        Box(
            Modifier
                .border(1.dp, palette.border)
                .clickable(enabled = row.available) { row.onAction.run() }
                .padding(horizontal = 12.dp, vertical = 6.dp),
        ) {
            Txt(row.action, palette.text2, 13)
        }
    }
}

@Composable
private fun EntryRow(row: BemEntry) {
    val palette = LocalBemPalette.current
    Row(
        Modifier.fillMaxWidth().heightIn(min = 52.dp).padding(vertical = 8.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Txt(row.title, palette.text, 15, modifier = Modifier.weight(1f).padding(end = 12.dp))
        Txt(row.value, palette.accent, 14, mono = true)
        Spacer(Modifier.width(12.dp))
        Box(
            Modifier
                .border(1.dp, palette.border)
                .clickable { row.onAction.run() }
                .padding(horizontal = 12.dp, vertical = 6.dp),
        ) {
            Txt(row.action, palette.text2, 13)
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
    val palette = LocalBemPalette.current
    Column(Modifier.fillMaxWidth().padding(vertical = 10.dp)) {
        Txt(row.title, palette.text2, 12)
        Spacer(Modifier.height(6.dp))
        BasicTextField(
            value = row.field.text,
            onValueChange = {
                row.field.text = it
                row.onChange.onChanged(it)
            },
            singleLine = true,
            textStyle = TextStyle(color = palette.text, fontSize = 15.sp),
            cursorBrush = SolidColor(palette.accent),
            modifier = Modifier
                .fillMaxWidth()
                .border(1.dp, if (row.error.isEmpty()) palette.border else palette.accent)
                .padding(horizontal = 10.dp, vertical = 10.dp),
        )
        if (row.error.isNotEmpty()) {
            Spacer(Modifier.height(6.dp))
            Txt(row.error, palette.accent, 12)
        }
    }
}

@Composable
private fun SwatchRow(row: BemSwatches) {
    val palette = LocalBemPalette.current
    Column(Modifier.fillMaxWidth().padding(vertical = 10.dp)) {
        Txt(row.title, palette.text2, 12)
        Spacer(Modifier.height(8.dp))
        Row(Modifier.fillMaxWidth()) {
            row.colors.forEach { color ->
                Box(
                    Modifier
                        .size(40.dp)
                        .background(Color(android.graphics.Color.parseColor(color)))
                        .then(
                            if (color.equals(row.selected, ignoreCase = true))
                                Modifier.border(2.dp, palette.text)
                            else Modifier.border(1.dp, palette.borderSoft)
                        )
                        .clickable { row.onPick.onChanged(color) },
                )
                Spacer(Modifier.width(10.dp))
            }
        }
    }
}

@Composable
private fun NativeRow(row: BemNative) {
    AndroidView(
        factory = { row.view },
        modifier = Modifier.fillMaxWidth().padding(vertical = 10.dp),
    )
}
