package dev.betterendfield.next

import android.app.AlertDialog
import android.content.SharedPreferences
import android.graphics.Bitmap
import android.os.Bundle
import android.widget.Toast
import androidx.activity.OnBackPressedCallback
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.compose.setContent
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.lifecycle.ViewModel
import androidx.lifecycle.ViewModelProvider
import androidx.lifecycle.viewModelScope
import dev.betterendfield.next.ui.*
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlin.math.roundToInt

/** A document import may outlive the current rotation or a change of skin. */
internal class WallpaperImport : ViewModel() {
    var busy by mutableStateOf(false)
        private set

    fun add(context: android.content.Context, skin: UiSkin, uris: List<android.net.Uri>) {
        if (busy || uris.isEmpty()) return
        val app = context.applicationContext
        busy = true
        viewModelScope.launch {
            try {
                val imported = ThemeBackgrounds.add(app, skin, uris)
                val skipped = uris.distinct().size - imported
                if (skipped > 0) {
                    val message = if (imported == 0) app.getString(R.string.wallpaper_error)
                        else app.getString(R.string.wallpaper_import_count, imported, skipped)
                    Toast.makeText(app, message, Toast.LENGTH_SHORT).show()
                }
            } finally {
                busy = false
            }
        }
    }
}

internal class PersonalizationActivity : ModuleActivity() {
    private val intro by lazy { ThemeIntro(this) }
    private val importer by lazy { ViewModelProvider(this)[WallpaperImport::class.java] }

    override fun onCreate(state: Bundle?) {
        super.onCreate(state)
        onBackPressedDispatcher.addCallback(this, object : OnBackPressedCallback(true) {
            override fun handleOnBackPressed() {
                if (!intro.skip()) finish()
            }
        })
        setContent { BemTheme { Settings() } }
    }

    @Composable
    private fun Settings() {
        val skin = LocalBemPalette.current.skin
        val list = rememberLazyListState()
        var preview by rememberSaveable { mutableStateOf(false) }
        var background by remember { mutableStateOf(ThemeBackgrounds.state(this, skin)) }
        val picker = rememberLauncherForActivityResult(ActivityResultContracts.OpenMultipleDocuments()) {
            importer.add(this, skin, it)
        }
        // Imports and decoder fallbacks may finish after the picker closes or the
        // activity is recreated. Read the same selection as the wallpaper view.
        DisposableEffect(skin) {
            val prefs = AppTheme.preferences(this@PersonalizationActivity)
            val listener = SharedPreferences.OnSharedPreferenceChangeListener { _, _ ->
                val latest = ThemeBackgrounds.state(this@PersonalizationActivity, skin)
                if (latest != background) {
                    background = latest
                    ThemeBackgrounds.attach(this@PersonalizationActivity)
                }
            }
            prefs.registerOnSharedPreferenceChangeListener(listener)
            onDispose { prefs.unregisterOnSharedPreferenceChangeListener(listener) }
        }
        Box(Modifier.fillMaxSize().windowInsetsPadding(WindowInsets.safeDrawing), contentAlignment = Alignment.TopCenter) {
            if (preview) {
                BackHandler { preview = false }
                Box(Modifier.fillMaxSize().clickable { preview = false }) {
                    ActionButton(stringResource(R.string.wallpaper_preview_close), true,
                        Modifier.align(Alignment.BottomCenter).padding(24.dp).widthIn(min = 184.dp)) { preview = false }
                }
                return@Box
            }
            Column(Modifier.widthIn(max = 820.dp).fillMaxSize()) {
                PageHeader(stringResource(R.string.personalization), "‹", Runnable { finish() },
                    stringResource(R.string.wallpaper_preview), Runnable { preview = true })
                LazyColumn(Modifier.fillMaxWidth(), state = list,
                    contentPadding = PaddingValues(start = 12.dp, end = 12.dp, bottom = 24.dp),
                    verticalArrangement = Arrangement.spacedBy(12.dp)) {
                    item("theme") { ThemeChoices(skin) }
                    item("intro") { IntroChoices(skin) }
                    item("wallpaper") { WallpaperOptions(background) }
                    item("library") {
                        val count = background.pictures.count { skin in it.skins }
                        BemCard {
                            GroupLabel(stringResource(R.string.wallpaper_library))
                            SettingRow {
                                Txt(pluralStringResource(R.plurals.wallpaper_theme_count, count, stringResource(skin.label), count),
                                    LocalBemPalette.current.text2, 13, modifier = Modifier.weight(1f))
                                ActionButton(stringResource(if (importer.busy) R.string.wallpaper_importing
                                    else R.string.wallpaper_add), true, Modifier.widthIn(min = 120.dp), !importer.busy) {
                                    picker.launch(arrayOf("image/*"))
                                }
                            }
                            if (count > 0) {
                                BemDivider()
                                SwitchRow(R.string.wallpaper_shuffle, background.shuffle) {
                                    ThemeBackgrounds.setShuffle(this@PersonalizationActivity, skin, it)
                                    if (it) ThemeBackgrounds.next(this@PersonalizationActivity, skin)
                                }
                                Row(Modifier.fillMaxWidth().padding(bottom = 8.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                                    ActionButton(stringResource(R.string.wallpaper_reset), false, Modifier.weight(1f)) {
                                        ThemeBackgrounds.select(this@PersonalizationActivity, skin, null)
                                        ThemeBackgrounds.setPlain(this@PersonalizationActivity, false)
                                    }
                                    ActionButton(stringResource(R.string.wallpaper_next), false, Modifier.weight(1f)) {
                                        ThemeBackgrounds.next(this@PersonalizationActivity, skin)
                                    }
                                }
                            }
                        }
                    }
                    items(background.pictures, key = { it.id }) { pic ->
                        PictureRow(pic, skin, pic.id == background.selected && !background.plain)
                    }
                }
            }
        }
    }

    @Composable
    private fun ThemeChoices(current: UiSkin) {
        var rotate by remember { mutableStateOf(AppTheme.rotating(this)) }
        var queue by remember { mutableStateOf(AppTheme.queue(this).toSet()) }
        val skins = UiSkin.values().toList()
        BemCard {
            GroupLabel(stringResource(R.string.skin_section))
            AdaptiveGrid(skins.size, illustrated = true) { index ->
                val skin = skins[index]
                val selected = current == skin
                val p = LocalBemPalette.current
                val art by produceState<Bitmap?>(null, skin) {
                    value = withContext(Dispatchers.IO) { ThemeArtwork.read(applicationContext, null, 480, skin) }
                }
                Column(Modifier.fillMaxWidth().clip(p.controlShape).background(p.field)
                    .border(if (selected) 2.dp else 1.dp, if (selected) p.accent else p.border, p.controlShape)
                    .selectable(selected, role = Role.RadioButton) {
                        if (!selected) {
                            AppTheme.choose(this@PersonalizationActivity, skin)
                            recreate()
                        }
                    }) {
                    Box(Modifier.fillMaxWidth().height(66.dp)) {
                        art?.let { Image(it.asImageBitmap(), null, Modifier.fillMaxSize(), contentScale = ContentScale.Crop,
                            alignment = if (skin == UiSkin.RHINE) Alignment.Center else Alignment.TopCenter) }
                        if (selected) Box(Modifier.align(Alignment.TopEnd).padding(6.dp).size(16.dp)
                            .background(p.accent, CircleShape).border(2.dp, p.accentInk, CircleShape))
                    }
                    Txt(stringResource(skin.label), if (selected) p.accentInk else p.text, 13,
                        weight = FontWeight.SemiBold, align = TextAlign.Center,
                        modifier = Modifier.fillMaxWidth().background(if (selected) p.accent else Color.Transparent)
                            .padding(vertical = 6.dp, horizontal = 3.dp))
                }
            }
            if (current == UiSkin.DEFAULT) {
                val modes = listOf(AppTheme.SYSTEM, AppTheme.LIGHT, AppTheme.DARK)
                GroupLabel(stringResource(R.string.skin_appearance))
                Choices(listOf(R.string.skin_system, R.string.skin_light, R.string.skin_dark),
                    { modes[it] == AppTheme.selected(this@PersonalizationActivity) }) {
                    if (modes[it] != AppTheme.selected(this@PersonalizationActivity)) {
                        AppTheme.select(this@PersonalizationActivity, modes[it])
                        recreate()
                    }
                }
            }
            SwitchRow(R.string.skin_rotate, rotate) {
                AppTheme.setRotating(this@PersonalizationActivity, it)
                rotate = it
            }
            if (rotate) {
                BemDivider()
                GroupLabel(stringResource(R.string.skin_queue))
                Choices(skins.map { it.label }, { skins[it].key in queue }, multi = true) {
                    val key = skins[it].key
                    queue = if (key in queue) queue - key else queue + key
                    AppTheme.setQueue(this@PersonalizationActivity, queue)
                }
                if (queue.isEmpty()) Txt(stringResource(R.string.skin_fixed), LocalBemPalette.current.text2, 13)
            }
        }
    }

    @Composable
    private fun IntroChoices(skin: UiSkin) {
        var enabled by remember { mutableStateOf(AppTheme.introEnabled(this)) }
        var variant by remember { mutableStateOf(AppTheme.baIntro(this)) }
        BemCard {
            GroupLabel(stringResource(R.string.skin_intro))
            SwitchRow(R.string.skin_play_intro, enabled) {
                enabled = it
                AppTheme.setIntroEnabled(this@PersonalizationActivity, it)
            }
            if (skin == UiSkin.BA) {
                GroupLabel(stringResource(R.string.skin_ba_intro))
                val types = listOf("random", "arona", "plana")
                Choices(listOf(R.string.skin_variant_random, R.string.skin_variant_arona, R.string.skin_variant_plana),
                    { types[it] == variant }) {
                    variant = types[it]
                    AppTheme.setBaIntro(this@PersonalizationActivity, variant)
                }
            }
            ActionButton(stringResource(R.string.skin_preview), false, Modifier.fillMaxWidth().padding(bottom = 8.dp)) {
                intro.play(skin, variant, true)
            }
        }
    }

    @Composable
    private fun WallpaperOptions(state: ThemeBackgrounds.State) {
        BemCard {
            GroupLabel(stringResource(R.string.wallpaper_section))
            SwitchRow(R.string.wallpaper_plain, state.plain) {
                ThemeBackgrounds.setPlain(this@PersonalizationActivity, it)
            }
            if (!state.plain) {
                BemDivider()
                Level(R.string.wallpaper_opacity, state.opacity) {
                    ThemeBackgrounds.setOpacity(this@PersonalizationActivity, it)
                }
                Level(R.string.wallpaper_clarity, state.clarity) {
                    ThemeBackgrounds.setClarity(this@PersonalizationActivity, it)
                }
            }
        }
    }

    @Composable
    private fun PictureRow(pic: ThemeBackgrounds.Picture, skin: UiSkin, active: Boolean) {
        val p = LocalBemPalette.current
        val image by produceState<Bitmap?>(null, pic.id) { value = ThemeBackgrounds.thumbnail(applicationContext, pic.id) }
        fun use() {
            ThemeBackgrounds.select(this@PersonalizationActivity, skin, pic.id)
        }
        BemCard {
            Row(Modifier.fillMaxWidth().padding(top = 8.dp), verticalAlignment = Alignment.CenterVertically) {
                Box(Modifier.size(88.dp, 62.dp).clip(p.controlShape).background(p.field)
                    .clickable(role = Role.Button, onClick = ::use)) {
                    image?.let { Image(it.asImageBitmap(), pic.name, Modifier.fillMaxSize(), contentScale = ContentScale.Crop) }
                }
                Spacer(Modifier.width(12.dp))
                Column(Modifier.weight(1f)) {
                    Txt(pic.name, p.text, 14, maxLines = 1, weight = FontWeight.SemiBold)
                    Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                        Txt(stringResource(if (active) R.string.wallpaper_current else R.string.wallpaper_use),
                            p.accent, 13, weight = FontWeight.Bold,
                            modifier = Modifier.weight(1f).clickable(enabled = !active, role = Role.Button,
                                onClick = ::use).padding(vertical = 12.dp))
                        Txt(stringResource(R.string.wallpaper_remove), p.text2, 13,
                            modifier = Modifier.clickable(role = Role.Button) {
                                AlertDialog.Builder(this@PersonalizationActivity)
                                    .setMessage(getString(R.string.wallpaper_remove_title, pic.name))
                                    .setNegativeButton(R.string.wallpaper_remove_cancel, null)
                                    .setPositiveButton(R.string.wallpaper_remove) { _, _ ->
                                        ThemeBackgrounds.remove(this@PersonalizationActivity, pic.id)
                                    }.show()
                            }.padding(vertical = 12.dp, horizontal = 6.dp))
                    }
                }
            }
            GroupLabel(stringResource(R.string.wallpaper_assigned))
            val skins = UiSkin.values()
            Choices(skins.map { it.label }, { skins[it] in pic.skins }, multi = true) {
                ThemeBackgrounds.assign(this@PersonalizationActivity, pic.id, skins[it], skins[it] !in pic.skins)
            }
        }
    }
}

@Composable
private fun SwitchRow(label: Int, checked: Boolean, onChange: (Boolean) -> Unit) {
    val text = stringResource(label)
    SettingRow {
        Txt(text, LocalBemPalette.current.text, modifier = Modifier.weight(1f).padding(end = 8.dp))
        SquareSwitch(checked, { onChange(!checked) }, label = text)
    }
}

@Composable
private fun Level(label: Int, amount: Int, onChange: (Int) -> Unit) {
    val title = stringResource(label)
    val p = LocalBemPalette.current
    Row(Modifier.padding(top = 10.dp)) {
        Txt(title, p.text, modifier = Modifier.weight(1f))
        Txt("$amount%", p.accent, 14, mono = true)
    }
    ThinSlider(amount / 100f, { v ->
        val next = (v * 100).roundToInt()
        if (amount != next) onChange(next)
    }, Modifier.fillMaxWidth(), label = title)
}

@Composable
private fun Choices(labels: List<Int>, active: (Int) -> Boolean, multi: Boolean = false, change: (Int) -> Unit) {
    val p = LocalBemPalette.current
    AdaptiveGrid(labels.size) { index ->
        val selected = active(index)
        val touch = if (multi) Modifier.toggleable(selected, role = Role.Checkbox) { change(index) }
            else Modifier.selectable(selected, role = Role.RadioButton) { change(index) }
        Box(Modifier.fillMaxWidth().heightIn(min = 42.dp).clip(p.controlShape)
            .background(if (selected) p.signal else p.field)
            .border(1.dp, if (selected) p.accent else p.border, p.controlShape)
            .then(touch).padding(horizontal = 4.dp, vertical = 6.dp),
            contentAlignment = Alignment.Center) {
            Txt(stringResource(labels[index]), if (selected) p.signalInk else p.text2, 13,
                weight = if (selected) FontWeight.Bold else FontWeight.Normal, align = TextAlign.Center)
        }
    }
}

@Composable
private fun AdaptiveGrid(count: Int, illustrated: Boolean = false, cell: @Composable (Int) -> Unit) {
    BoxWithConstraints(Modifier.fillMaxWidth().padding(bottom = 8.dp)) {
        val density = androidx.compose.ui.platform.LocalDensity.current
        val minimum = if (illustrated) 137.dp else if (AppLanguage.isEnglish()) 100.dp else 66.dp
        val columns = if (count == 4 && maxWidth < (minimum * density.fontScale + 6.dp) * count) 2 else count
        Column(verticalArrangement = Arrangement.spacedBy(7.dp)) {
            for (start in 0 until count step columns) {
                Row(horizontalArrangement = Arrangement.spacedBy(7.dp)) {
                    for (i in start until start + columns) Box(Modifier.weight(1f)) { cell(i) }
                }
            }
        }
    }
}
