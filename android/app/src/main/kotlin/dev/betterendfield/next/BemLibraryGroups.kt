package dev.betterendfield.next

import android.app.Activity
import android.app.AlertDialog
import android.content.Context
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import org.json.JSONArray
import org.json.JSONObject

/** Manager-local organization. An installed package keeps its ID across conversions. */
internal class BemLibraryGroups(context: Context) {
    private val prefs = context.getSharedPreferences("bem_library", Context.MODE_PRIVATE)
    private var seen = revision()
    var favorites by mutableStateOf(readFavorites())
        private set
    var groups by mutableStateOf(readGroups())
        private set

    fun revision() = prefs.getLong("revision", 0L)

    private fun readFavorites() = prefs.getStringSet("favorites", emptySet()).orEmpty().toSet()

    private fun readGroups(): Map<String, Set<String>> {
        val stored = try { JSONObject(prefs.getString("groups", "{}") ?: "{}") }
            catch (_: org.json.JSONException) { return emptyMap() }
        return stored.keys().asSequence().sortedWith(String.CASE_INSENSITIVE_ORDER).associateWith { name ->
            val ids = stored.optJSONArray(name) ?: JSONArray()
            (0 until ids.length()).map { ids.optString(it) }.toSet()
        }
    }

    fun reload(): Boolean {
        val revision = revision()
        if (revision == seen) return false
        seen = revision
        favorites = readFavorites()
        groups = readGroups()
        return true
    }

    fun coverChanged() {
        prefs.edit().putLong("revision", revision() + 1).apply()
    }

    private fun changed() {
        val joined = JSONObject()
        for ((name, ids) in groups) joined.put(name, JSONArray(ids))
        seen = revision() + 1
        prefs.edit().putLong("revision", seen).putStringSet("favorites", favorites)
            .putString("groups", joined.toString()).apply()
    }

    fun star(id: String) {
        reload()
        favorites = if (id in favorites) favorites - id else favorites + id
        changed()
    }

    fun assign(id: String, names: List<String>) {
        reload()
        groups = groups.mapValues { (name, ids) -> if (name in names) ids + id else ids - id }
        changed()
    }

    fun edit(original: String, name: String, members: Set<String>) {
        reload()
        val next = groups.toMutableMap()
        next.remove(original)
        if (name.isNotEmpty()) next[name] = members
        groups = next.toSortedMap(String.CASE_INSENSITIVE_ORDER)
        changed()
    }

    fun forget(id: String) {
        reload()
        favorites = favorites - id
        groups = groups.mapValues { (_, ids) -> ids - id }
        changed()
    }
}

internal class LibraryEditor(
    val name: String,
    val items: List<LibraryModel>,
    val initial: Set<String>,
    val conflicts: Map<String, Set<String>> = emptyMap(),
) {
    val choosing get() = conflicts.isNotEmpty()

    companion object {
        /** Prefer already enabled models and let the user resolve any overlapping targets. */
        fun choose(models: List<LibraryModel>): LibraryEditor? {
            val conflicts = mutableMapOf<String, MutableSet<String>>()
            for (i in models.indices) for (j in 0 until i) {
                val a = models[i]
                val b = models[j]
                if (!BemOptions.conflicts(a.entry, b.entry)) continue
                conflicts.getOrPut(a.id) { mutableSetOf() }.add(b.id)
                conflicts.getOrPut(b.id) { mutableSetOf() }.add(a.id)
            }
            if (conflicts.isEmpty()) return null
            val selected = linkedSetOf<String>()
            for (model in models.sortedByDescending { it.enabled }) {
                if (conflicts[model.id].orEmpty().none { it in selected }) selected.add(model.id)
            }
            return LibraryEditor("", models, selected, conflicts)
        }
    }
}

internal fun previewModelToggle(
    current: JSONArray, generations: List<String>, enabled: Boolean, reviewed: Set<String> = emptySet(),
): Triple<JSONArray, List<String>, List<String>> {
    val changes = JSONArray()
    generations.forEach { changes.put(JSONObject().put("generation", it).put("enabled", enabled)) }
    val next = OverlayWritePolicy.apply(current, changes)
    val replaced = (0 until current.length()).mapNotNull { i ->
        val entry = current.getJSONObject(i)
        if (enabled && entry.optBoolean("enabled", true) && entry.getString("generation") !in reviewed
            && !next.getJSONObject(i).optBoolean("enabled", true))
            entry.optString("name") else null
    }
    val globals = (0 until current.length()).mapNotNull { i ->
        val entry = current.getJSONObject(i)
        if (enabled && entry.optBoolean("global_scope") && !entry.optBoolean("enabled", true)
            && next.getJSONObject(i).optBoolean("enabled", true))
            entry.getString("name") + " · " + BemOptions.targetLabel(BemOptions.targetKey(entry))
        else null
    }
    return Triple(changes, replaced, globals)
}

/** Preview the installer's exact conflict policy, then revalidate when a confirmation is accepted. */
internal fun requestModelToggle(
    activity: Activity,
    generations: List<String>,
    enabled: Boolean,
    save: (JSONArray) -> Unit,
    error: (Exception) -> Unit,
    reviewed: Set<String> = emptySet(),
) {
    if (generations.isEmpty()) return
    try {
        val current = BemInstaller.index(activity)
        val (changes, replaced, globals) = previewModelToggle(current, generations, enabled, reviewed)
        if (replaced.isEmpty() && globals.isEmpty()) {
            save(changes)
            return
        }
        val messages = buildList {
            if (globals.isNotEmpty()) add(activity.getString(R.string.bem_global_warning) + "\n" + globals.joinToString("\n"))
            if (replaced.isNotEmpty()) add(activity.getString(R.string.library_conflict) + "\n" + replaced.joinToString("\n"))
        }
        AlertDialog.Builder(activity).setTitle(if (globals.isEmpty()) R.string.library_replace_title else R.string.bem_enable_global)
            .setMessage(messages.joinToString("\n\n"))
            .setPositiveButton(if (replaced.isEmpty()) R.string.bem_enable else R.string.library_replace) { _, _ ->
                try {
                    if (current.toString() == BemInstaller.index(activity).toString()) save(changes)
                    else requestModelToggle(activity, generations, enabled, save, error, reviewed)
                } catch (failure: Exception) { error(failure) }
            }.setNegativeButton(android.R.string.cancel, null).show()
    } catch (failure: Exception) { error(failure) }
}
