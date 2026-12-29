package dev.betterendfield.next

import android.content.Context
import android.content.SharedPreferences
import android.widget.Toast
import androidx.compose.runtime.*
import kotlinx.coroutines.*
import org.json.JSONArray
import org.json.JSONObject

/** Runs in the manager. Neither the installation index nor private asset paths cross Binder. */
internal class OverlayLibraryState(
    private val context: Context,
    private val scope: CoroutineScope,
    val preview: Boolean,
    private val unavailable: (Throwable) -> Unit,
) : ModelCardActions {
    override val shelf = BemLibraryGroups(context)
    private val settings = FrameworkSettings.open(context)
    private val local = context.getSharedPreferences("bem_library", Context.MODE_PRIVATE)
    var compatibilityMode by mutableStateOf(settings.getBoolean(BemInstaller.COMPATIBILITY_MODE, false))
        private set
    private var writing by mutableStateOf(false)
    private var installing by mutableStateOf(BemInstaller.busy)
    override val busy get() = preview || writing || installing
    private val names by lazy {
        val labels = runCatching {
            GameResourceStore.openCore(context, "model/character-names.json").bufferedReader().use {
                JSONObject(it.readText())
            }
        }.getOrDefault(JSONObject())
        for ((id, name) in modelTargetCatalog(context)) if (!labels.has(id)) labels.put(id, name)
        labels
    }
    private var read: Job? = null
    private var checked: List<String>? = null
    private val observer = SharedPreferences.OnSharedPreferenceChangeListener { prefs, key ->
        if (prefs == settings && (key == BemInstaller.COMPATIBILITY_MODE || key == null))
            compatibilityMode = prefs.getBoolean(BemInstaller.COMPATIBILITY_MODE, false)
        if (key == BemInstaller.INDEX || key == null || prefs == local && key == "revision" && shelf.reload()) reload()
    }
    var models by mutableStateOf<List<LibraryModel>?>(null)
        private set
    var generation by mutableStateOf<String?>(null)
    var author by mutableStateOf(false)
    var query by mutableStateOf("")
    var target by mutableStateOf("")
    var filter by mutableStateOf("")
    var chooser by mutableStateOf<LibraryEditor?>(null)
    var replacement by mutableStateOf<Replacement?>(null)
    data class Replacement(val names: List<String>, val globals: List<String>, val confirm: () -> Unit)

    fun start() {
        settings.registerOnSharedPreferenceChangeListener(observer)
        local.registerOnSharedPreferenceChangeListener(observer)
        reload()
        scope.launch {
            while (isActive) {
                delay(500)
                if (installing != BemInstaller.busy) {
                    installing = BemInstaller.busy
                    if (!installing) reload()
                }
            }
        }
    }

    fun close() {
        settings.unregisterOnSharedPreferenceChangeListener(observer)
        local.unregisterOnSharedPreferenceChangeListener(observer)
    }

    private fun reload() {
        read?.cancel()
        read = scope.launch {
            try {
                val entries = withContext(Dispatchers.IO) { BemInstaller.index(context) }
                val list = withContext(Dispatchers.IO) { libraryModels(context, entries, names) }
                models = list
                if (list.none { it.generation == generation }) generation = null
                if (list.none { it.targetKey == target }) target = ""
                if (filter.startsWith(BemLibraryView.GROUP) && filter.removePrefix(BemLibraryView.GROUP) !in shelf.groups)
                    filter = ""
                val ids = list.map { it.generation }
                if (!installing && checked != ids) {
                    checked = ids
                    withContext(Dispatchers.IO) { BemPackageAssets.ensure(context, entries, ::reload) }
                }
            } catch (e: CancellationException) { throw e }
            catch (error: Exception) { unavailable(error) }
        }
    }

    override fun open(model: LibraryModel) {
        generation = model.generation
        author = model.web
    }

    private fun write(action: () -> Replacement?) {
        if (busy) return
        writing = true
        scope.launch {
            try {
                replacement = withContext(Dispatchers.IO) {
                    synchronized(BemInstaller::class.java) { action() }
                }
            } catch (e: CancellationException) { throw e }
            catch (error: Exception) {
                Toast.makeText(context, error.message ?: context.getString(R.string.bem_page_save_error), Toast.LENGTH_SHORT).show()
                reload()
            } finally { writing = false }
        }
    }

    fun switchCompatibility() {
        val next = !compatibilityMode
        write {
            check(!BemInstaller.busy && settings.edit().putBoolean(BemInstaller.COMPATIBILITY_MODE, next).commit())
            null
        }
    }

    override fun setEnabled(items: List<LibraryModel>, enable: Boolean) {
        if (busy || items.isEmpty()) return
        if (enable && items.size > 1) {
            chooser = LibraryEditor.choose(items)
            if (chooser != null) return
        }
        toggle(items.map { it.generation }, enable)
    }

    fun choose(edit: LibraryEditor, selected: Set<String>) {
        chooser = null
        val reviewed = edit.items.filter { it.enabled && it.id in edit.conflicts }.mapTo(hashSetOf()) { it.generation }
        toggle(edit.items.filter { it.id in selected }.map { it.generation }, true, reviewed)
    }

    private fun toggle(ids: List<String>, enable: Boolean, reviewed: Set<String> = emptySet(), confirmed: String? = null) {
        write {
            val current = BemInstaller.index(context)
            val (patch, replaced, globals) = previewModelToggle(current, ids, enable, reviewed)
            if ((replaced.isNotEmpty() || globals.isNotEmpty()) && confirmed != current.toString()) {
                Replacement(replaced, globals) { toggle(ids, enable, reviewed, current.toString()) }
            } else {
                BemInstaller.saveAll(context, patch)
                null
            }
        }
    }

    fun change(model: LibraryModel, patch: JSONObject?) {
        write {
            val entries = BemInstaller.index(context)
            val current = (0 until entries.length()).map { entries.getJSONObject(it) }
                .firstOrNull { it.getString("generation") == model.generation }
                ?: error(context.getString(R.string.library_removed))
            val change = BemWebModel.change(current, if (patch == null) "reset" else "apply", patch ?: JSONObject())
            BemInstaller.saveAll(context, JSONArray().put(change))
            null
        }
    }
}
