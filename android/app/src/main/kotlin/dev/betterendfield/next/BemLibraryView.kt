package dev.betterendfield.next

import android.app.Activity
import android.app.AlertDialog
import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.Bundle
import android.view.View
import android.view.ViewGroup
import android.widget.ScrollView
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.platform.ComposeView
import androidx.core.view.doOnNextLayout
import androidx.lifecycle.lifecycleScope
import dev.betterendfield.next.ui.BemSettingsState
import dev.betterendfield.next.ui.BemTheme
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.json.JSONArray
import org.json.JSONObject
import java.io.File

internal class LibraryModel(val entry: JSONObject, names: JSONObject, context: Context) {
    val generation = entry.getString("generation")
    val id = entry.optString("library_id", generation)
    val name = entry.getString("name")
    val enabled = entry.optBoolean("enabled", true)
    val tags = if (entry.optBoolean("global_scope")) context.getString(R.string.bem_global_changes) else ""
    val targetKey = BemOptions.targetKey(entry)
    val target = if (!targetKey.startsWith("character:")) {
        val id = BemOptions.targetId(entry)
        entry.optString("target_name").ifBlank { names.optString(id, BemOptions.targetLabel(targetKey)) }
    } else {
        val character = BemOptions.targetId(entry)
        Text.of(names.optString(character, character))
    }
    private val metadata = BemPackageAssets.metadata(context, entry)
    val appearanceNames: JSONObject? = metadata.optJSONObject("appearance_names")
    val author = metadata.optString("author")
    val version = metadata.optString("version")
    val cover: File? = BemPackageAssets.cover(context, entry)
    val coverStamp = cover?.let { it.lastModified() to it.length() }
    val custom = BemPackageAssets.hasCustomCover(context, entry)
    val web = BemPackageAssets.webRoot(context, entry) != null
    private val searchTerms = listOf(name, target, author, targetKey, entry.optString("package_id"))
    fun matches(query: String) = query.isBlank() || searchTerms.any { it.contains(query, ignoreCase = true) }
}

internal fun modelTargetCatalog(context: Context): Map<String, String> {
    // The character-only core predates weapon targets. Share the workshop's
    // display labels for those items and any new targets missing from the core.
    return try {
        val records = context.assets.open("icons/targets.json").bufferedReader().use { JSONArray(it.readText()) }
        buildMap {
            for (i in 0 until records.length()) {
                val item = records.getJSONObject(i)
                val label = if (AppLanguage.isEnglish()) item.optString("nameEn") else ""
                put(item.getString("id"), label.ifBlank { item.getString("name") })
            }
        }
    } catch (_: Exception) { emptyMap<String, String>() }
}

internal fun libraryModels(context: Context, entries: JSONArray, names: JSONObject): List<LibraryModel> =
    List(entries.length()) { LibraryModel(entries.getJSONObject(it), names, context) }
        .sortedWith(compareBy<LibraryModel> { it.target }
            .thenBy(java.text.Collator.getInstance()) { it.name }.thenBy { it.entry.optString("package_id") })

internal interface ModelCardActions {
    val shelf: BemLibraryGroups
    val busy: Boolean
    fun open(model: LibraryModel)
    fun setEnabled(items: List<LibraryModel>, enable: Boolean)
}

/** The two activity hosts share this controller. Package changes always go through BemInstaller. */
internal class BemLibraryView(
    private val activity: Activity,
    private val root: View,
    private val page: BemInstallPage,
    state: BemSettingsState,
    saved: Bundle?,
    private val leave: Runnable,
    private val refresh: Runnable,
) : ModelCardActions {
    companion object {
        const val MODELS = 0
        const val SETTINGS = 1
        const val SOURCES = 2
        private const val PICK_COVER = 7419
        const val STARRED = "favorites"
        const val ACTIVE = "active"
        const val UNGROUPED = "none"
        const val GROUP = "group:"
    }

    override val shelf = BemLibraryGroups(activity)
    var section by mutableIntStateOf(saved?.getInt("bem.section") ?: MODELS)
        private set
    private var detailId by mutableStateOf(saved?.getString("bem.detail"))
    private var pendingCover = saved?.getString("bem.cover")
    private var offset = saved?.getInt("bem.offset") ?: 0
    private var closed = false
    private var cachedIndex: String? = null
    private val catalog by lazy { modelTargetCatalog(activity) }
    private var checkedGenerations: List<String>? = null
    var models by mutableStateOf(emptyList<LibraryModel>())
        private set
    override var busy by mutableStateOf(false)
        private set
    var query by mutableStateOf(saved?.getString("bem.search").orEmpty())
    var target by mutableStateOf(saved?.getString("bem.character_filter").orEmpty())
    var filter by mutableStateOf(saved?.getString("bem.filter").orEmpty())
    var editor by mutableStateOf<LibraryEditor?>(null)
    val current get() = models.firstOrNull { it.id == detailId }
    val group get() = if (filter.startsWith(GROUP)) filter.removePrefix(GROUP) else ""
    val members get() = models.filter { it.id in shelf.groups[group].orEmpty() }
    val isBrowsing get() = section == MODELS && detailId == null

    init {
        if (root is ViewGroup) {
            root.removeAllViews()
            val view = ComposeView(activity)
            view.setContent { BemTheme { ModelLibrary(this, state) } }
            root.addView(view, ViewGroup.LayoutParams(-1, -2))
        }
    }

    fun saveState(out: Bundle) {
        out.putInt("bem.section", section)
        out.putString("bem.detail", detailId)
        out.putString("bem.cover", pendingCover)
        out.putInt("bem.offset", offset)
        out.putString("bem.character_filter", target)
        out.putString("bem.search", query)
        out.putString("bem.filter", filter)
    }

    fun revision() = shelf.revision()

    fun resume() { checkedGenerations = null }

    fun update(entries: JSONArray, names: JSONObject, working: Boolean, active: Boolean): JSONObject? {
        busy = working
        val settings = FrameworkSettings.open(activity)
        val snapshot = settings.getString(BemInstaller.INDEX, "[]").orEmpty()
        if (shelf.reload() || snapshot != cachedIndex) {
            if (entries.length() > 0) {
                for ((id, label) in catalog) if (!names.has(id)) names.put(id, label)
            }
            models = libraryModels(activity, entries, names)
            if (models.none { it.targetKey == target }) target = ""
            if (group.isNotEmpty() && group !in shelf.groups) filter = ""
            if (detailId != null && current == null) {
                detailId = null
                // An external removal can also turn a single-model page back into the library.
                root.post { if (!closed) refresh.run() }
                restoreOffset(offset)
            }
            cachedIndex = snapshot
        }
        if (active && !working) {
            val generations = models.map { it.generation }
            if (checkedGenerations != generations) {
                checkedGenerations = generations
                BemPackageAssets.ensure(activity, entries, ::assetsChanged)
            }
        }
        return current?.entry
    }

    private fun assetsChanged() {
        if (closed || activity.isFinishing || activity.isDestroyed) return
        cachedIndex = null
        refresh.run()
    }

    private fun viewport() = generateSequence(root.parent) { it.parent }
        .filterIsInstance<ScrollView>().firstOrNull()

    private fun restoreOffset(y: Int) {
        root.doOnNextLayout { viewport()?.scrollTo(0, y) }
        root.requestLayout()
    }

    fun browse() {
        section = MODELS
        detailId = null
        restoreOffset(0)
    }

    fun tab(next: Int) {
        if (next == section) return
        section = next
        refresh.run()
        restoreOffset(0)
    }

    fun onBackPressed(): Boolean {
        if (detailId != null) {
            detailId = null
            refresh.run()
            restoreOffset(offset)
        } else if (section != MODELS) tab(MODELS)
        else return false
        return true
    }

    fun back() { if (!onBackPressed()) leave.run() }

    fun showDetails(generation: String) {
        val model = models.firstOrNull { it.generation == generation }
        if (model == null) {
            Toast.makeText(activity, R.string.library_removed, Toast.LENGTH_SHORT).show()
            return
        }
        if (detailId == null) offset = viewport()?.scrollY ?: 0
        section = MODELS
        detailId = model.id
        refresh.run()
        restoreOffset(0)
    }

    override fun open(model: LibraryModel) {
        if (model.web) {
            try {
                BemWebActivity.open(activity, model.generation)
                return
            } catch (_: RuntimeException) {
                Toast.makeText(activity, R.string.library_unavailable, Toast.LENGTH_SHORT).show()
            }
        }
        showDetails(model.generation)
    }

    fun menu(model: LibraryModel) {
        val options = linkedMapOf<Int, () -> Unit>(
            R.string.library_standard to { showDetails(model.generation) },
            R.string.library_preview to { BemPreviewActivity.open(activity, model.generation) },
            R.string.library_group_add to { assign(model) },
            R.string.library_cover to { pickCover(model) },
        )
        if (model.custom) options[R.string.library_reset_cover] = { cover(model, null) }
        options[R.string.library_remove] = { page.confirmRemove(model.generation, model.name) }
        AlertDialog.Builder(activity).setTitle(model.name)
            .setItems(options.keys.map(activity::getString).toTypedArray()) { _, index ->
                options.values.elementAt(index)()
            }.show()
    }

    fun pickCover(model: LibraryModel) {
        pendingCover = model.id
        try {
            activity.startActivityForResult(Intent(Intent.ACTION_OPEN_DOCUMENT)
                .setType("image/*").addCategory(Intent.CATEGORY_OPENABLE), PICK_COVER)
        } catch (_: RuntimeException) {
            pendingCover = null
            Toast.makeText(activity, R.string.library_cover_failed, Toast.LENGTH_SHORT).show()
        }
    }

    fun coverResult(request: Int, result: Int, data: Intent?): Boolean {
        if (request != PICK_COVER) return false
        val model = models.firstOrNull { it.id == pendingCover }
        pendingCover = null
        if (result == Activity.RESULT_OK && data?.data != null) {
            if (model != null && data.data?.scheme == "content") cover(model, data.data)
            else Toast.makeText(activity, R.string.library_cover_failed, Toast.LENGTH_SHORT).show()
        }
        return true
    }

    fun cover(model: LibraryModel, uri: Uri?) {
        (activity as ComponentActivity).lifecycleScope.launch {
            try {
                withContext(Dispatchers.IO) {
                    if (uri == null) BemPackageAssets.resetCustomCover(activity, model.entry)
                    else BemPackageAssets.setCustomCover(activity, model.entry, uri)
                }
                shelf.coverChanged()
                assetsChanged()
            } catch (cancelled: CancellationException) {
                throw cancelled
            } catch (_: Exception) {
                Toast.makeText(activity, R.string.library_cover_failed, Toast.LENGTH_SHORT).show()
            }
        }
    }

    fun assign(model: LibraryModel) {
        val groups = shelf.groups.keys.toList()
        val included = BooleanArray(groups.size) { model.id in shelf.groups.getValue(groups[it]) }
        if (groups.isEmpty()) {
            editor = LibraryEditor("", models, setOf(model.id))
            return
        }
        AlertDialog.Builder(activity).setTitle(R.string.library_group_add)
            .setMultiChoiceItems(groups.toTypedArray(), included) { _, i, checked -> included[i] = checked }
            .setPositiveButton(R.string.library_save) { _, _ ->
                shelf.assign(model.id, groups.filterIndexed { index, _ -> included[index] })
            }
            .setNeutralButton(R.string.library_new_group) { _, _ ->
                editor = LibraryEditor("", models, setOf(model.id))
            }
            .setNegativeButton(android.R.string.cancel, null).show()
    }

    fun deleteGroup() {
        val name = group
        AlertDialog.Builder(activity).setTitle(R.string.library_delete_group)
            .setMessage(activity.getString(R.string.library_delete_note, name))
            .setPositiveButton(R.string.library_delete) { _, _ ->
                shelf.edit(name, "", emptySet())
                filter = ""
            }.setNegativeButton(android.R.string.cancel, null).show()
    }

    fun saveSelection(name: String, selected: Set<String>) {
        val edit = editor ?: return
        editor = null
        if (edit.choosing) {
            // This picker already confirmed replacements within the group. Still
            // ask before disabling any unreviewed model outside that selection.
            val reviewed = edit.items.filter { it.enabled && it.id in edit.conflicts }.mapTo(hashSetOf()) { it.generation }
            requestModelToggle(activity, edit.items.filter { it.id in selected }.map { it.generation },
                true, page::saveChanges, page::saveError, reviewed)
        } else {
            shelf.edit(edit.name, name, selected)
            if (detailId == null) {
                filter = GROUP + name
                target = ""
                query = ""
            }
        }
    }

    override fun setEnabled(items: List<LibraryModel>, enable: Boolean) {
        if (items.isEmpty()) return
        try {
            if (enable && items.size > 1) {
                val choose = LibraryEditor.choose(items)
                if (choose != null) {
                    editor = choose
                    return
                }
            }
            requestModelToggle(activity, items.map { it.generation }, enable, page::saveChanges, page::saveError)
        } catch (error: Exception) { page.saveError(error) }
    }

    fun disableAll() {
        try {
            BemInstaller.disableAll(activity)
            BemInstaller.status = activity.getString(R.string.bem_all_disabled)
            Toast.makeText(activity, R.string.bem_all_disabled, Toast.LENGTH_SHORT).show()
            refresh.run()
        } catch (error: Exception) { page.saveError(error) }
    }

    fun removed(generation: String) {
        models.firstOrNull { it.generation == generation }?.let { shelf.forget(it.id) }
        if (current?.generation == generation) {
            detailId = null
            restoreOffset(offset)
        }
    }

    fun close() { closed = true }
}
