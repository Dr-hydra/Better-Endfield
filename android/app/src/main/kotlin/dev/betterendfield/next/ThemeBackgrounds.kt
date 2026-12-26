package dev.betterendfield.next

import android.content.Context
import android.content.SharedPreferences
import android.graphics.Bitmap
import android.net.Uri
import android.provider.OpenableColumns
import android.view.ViewGroup
import androidx.activity.ComponentActivity
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.withContext
import org.json.JSONArray
import org.json.JSONException
import org.json.JSONObject
import java.io.File
import java.io.IOException
import java.util.UUID

/** Local to the manager. Neither document URIs nor preferences are sent to the game. */
object ThemeBackgrounds {
    data class Picture(
        val id: String,
        val name: String,
        val skins: Set<UiSkin>,
        internal val source: String,
    )

    data class State(
        val pictures: List<Picture>,
        val selected: String?,
        val shuffle: Boolean,
        val plain: Boolean,
        val opacity: Int,
        val clarity: Int,
    )

    private const val GALLERY = "wallpaper.gallery"
    private const val LAST = "wallpaper.last"
    private const val PLAIN = "wallpaper.plain"
    private const val OPACITY = "wallpaper.opacity"
    private const val CLARITY = "wallpaper.clarity"
    private val UiSkin.selectedKey get() = "wallpaper.selected.$key"
    private val UiSkin.usedKey get() = "wallpaper.used.$key"
    private val UiSkin.shuffleKey get() = "wallpaper.shuffle.$key"
    private val validId = Regex("[0-9a-f-]{36}")

    private fun prefs(context: Context) = AppTheme.preferences(context)

    // Never use a user-supplied filename as a path, including when removing a picture.
    internal fun imageFile(context: Context, id: String): File {
        require(validId.matches(id))
        return File(File(context.filesDir, "wallpapers"), id)
    }

    // SharedPreferences reuses the stored string while a user drags a slider.
    private var cachedGallery = ""
    private var cachedPictures: List<Picture> = emptyList()

    @Synchronized
    private fun pictures(prefs: SharedPreferences): List<Picture> {
        val json = prefs.getString(GALLERY, null) ?: return emptyList()
        if (cachedGallery == json) return cachedPictures
        val entries = try { JSONArray(json) } catch (_: JSONException) { return emptyList() }
        val items = mutableListOf<Picture>()
        val seen = mutableSetOf<String>()
        for (i in 0 until entries.length()) {
            val obj = entries.optJSONObject(i) ?: continue
            val id = obj.optString("id")
            if (!validId.matches(id) || !seen.add(id)) continue
            val keys = obj.optString("skins").split(',')
            items += Picture(id, obj.optString("name"), UiSkin.values().filter { it.key in keys }.toSet(),
                obj.optString("source"))
        }
        cachedGallery = json
        cachedPictures = items
        return items
    }

    fun state(context: Context, skin: UiSkin): State {
        val prefs = prefs(context)
        val pictures = pictures(prefs)
        val id = prefs.getString(skin.selectedKey, null)
        // An empty selection explicitly restores the theme's original illustration.
        val selected = when {
            id == "" -> null
            id != null && pictures.any { it.id == id && skin in it.skins } -> id
            else -> pictures.firstOrNull { skin in it.skins }?.id
        }
        return State(pictures, selected, prefs.getBoolean(skin.shuffleKey, false),
            prefs.getBoolean(PLAIN, false), prefs.getInt(OPACITY, 42), prefs.getInt(CLARITY, 100))
    }

    private fun updateGallery(
        prefs: SharedPreferences, items: List<Picture>, replacements: Map<String, String> = emptyMap(),
    ): SharedPreferences.Editor {
        val entries = JSONArray()
        items.forEach { pic ->
            entries.put(JSONObject().put("id", pic.id).put("source", pic.source)
                .put("name", pic.name).put("skins", pic.skins.joinToString(",") { it.key }))
        }
        val editor = prefs.edit().putString(GALLERY, entries.toString())
        // Remove stale references in the same edit. Re-importing retains cross-theme choices.
        for (skin in UiSkin.values()) {
            val ids = items.filter { skin in it.skins }.mapTo(hashSetOf()) { it.id }
            val selected = prefs.getString(skin.selectedKey, null)
            if (!selected.isNullOrEmpty()) {
                val id = replacements[selected] ?: selected
                if (id !in ids) editor.remove(skin.selectedKey) else editor.putString(skin.selectedKey, id)
            }
            val used = prefs.getStringSet(skin.usedKey, null).orEmpty()
            editor.putStringSet(skin.usedKey, used.map { replacements[it] ?: it }.intersect(ids))
        }
        val last = prefs.getString(LAST, null)
        if (last != null) editor.putString(LAST, replacements[last] ?: last.takeIf { id -> items.any { it.id == id } })
        return editor
    }

    /**
     * Keep a private copy because the picker can grant a temporary URI (including
     * cloud providers). A bad item must not discard the rest of a multi-selection.
     */
    suspend fun add(context: Context, skin: UiSkin, uris: List<Uri>): Int = withContext(Dispatchers.IO) {
        val app = context.applicationContext
        val incoming = mutableListOf<Picture>()
        val discard = mutableListOf<File>()
        try {
            for (uri in uris.distinct()) {
                ensureActive()
                val id = UUID.randomUUID().toString()
                val file = imageFile(app, id)
                discard.add(file)
                try {
                    file.parentFile?.mkdirs()
                    val input = app.contentResolver.openInputStream(uri) ?: continue
                    input.use { stream -> file.outputStream().use { stream.copyTo(it) } }
                    val preview = ThemeArtwork.read(app, id, 160) ?: continue
                    preview.recycle()
                    incoming += Picture(id, displayName(app, uri), setOf(skin), uri.toString())
                } catch (_: IOException) {
                    // The provider disappeared, or no space was available for this copy.
                } catch (_: RuntimeException) {
                    // Revoked grants and provider failures must not cancel the rest of the selection.
                    ensureActive()
                }
            }
            if (incoming.isNotEmpty()) withContext(Dispatchers.Main.immediate) {
                // Re-read after I/O so simultaneous edits to other themes survive.
                val prefs = prefs(app)
                val items = pictures(prefs).associateByTo(linkedMapOf()) { it.source }
                val replacements = mutableMapOf<String, String>()
                for (pic in incoming) {
                    val old = items[pic.source]
                    if (old != null) replacements[old.id] = pic.id
                    items[pic.source] = pic.copy(skins = old?.skins.orEmpty() + skin)
                }
                updateGallery(prefs, items.values.toList(), replacements)
                    .putString(skin.selectedKey, incoming.first().id)
                    .putBoolean(PLAIN, false).apply()
                val accepted = incoming.mapTo(hashSetOf()) { it.id }
                discard.removeAll { it.name in accepted }
                replacements.keys.forEach { discard.add(imageFile(app, it)) }
            }
            incoming.size
        } finally {
            discard.forEach { it.delete() }
        }
    }

    private fun displayName(context: Context, uri: Uri): String {
        val column = OpenableColumns.DISPLAY_NAME
        val name = try {
            context.contentResolver.query(uri, arrayOf(column), null, null, null)?.use {
                if (it.moveToFirst()) it.getString(0) else null
            }
        } catch (_: RuntimeException) { null }
        return name?.takeIf { it.isNotBlank() } ?: uri.lastPathSegment?.substringAfterLast('/') ?: "Image"
    }

    suspend fun thumbnail(context: Context, id: String): Bitmap? = withContext(Dispatchers.IO) {
        ThemeArtwork.read(context, id, 240)
    }

    fun assign(context: Context, id: String, skin: UiSkin, enabled: Boolean) {
        val prefs = prefs(context)
        val items = pictures(prefs).map { pic ->
            if (pic.id != id) pic else pic.copy(skins = if (enabled) pic.skins + skin else pic.skins - skin)
        }
        updateGallery(prefs, items).apply()
    }

    fun remove(context: Context, id: String) {
        val prefs = prefs(context)
        val items = pictures(prefs)
        if (items.none { it.id == id }) return
        updateGallery(prefs, items.filterNot { it.id == id }).apply()
        imageFile(context, id).delete()
    }

    fun select(context: Context, skin: UiSkin, id: String?) {
        val prefs = prefs(context)
        if (id == null) {
            prefs.edit().putString(skin.selectedKey, "").putBoolean(skin.shuffleKey, false)
                .remove(skin.usedKey).apply()
            return
        }
        val item = pictures(prefs).firstOrNull { it.id == id } ?: return
        if (skin !in item.skins) assign(context, id, skin, true)
        prefs.edit().putBoolean(PLAIN, false).putString(skin.selectedKey, id).apply()
    }

    fun setShuffle(context: Context, skin: UiSkin, enabled: Boolean) {
        val prefs = prefs(context)
        val editor = prefs.edit().putBoolean(skin.shuffleKey, enabled)
        if (enabled && prefs.getString(skin.selectedKey, null) == "") editor.remove(skin.selectedKey)
        editor.apply()
    }

    fun setPlain(context: Context, enabled: Boolean) = prefs(context).edit().putBoolean(PLAIN, enabled).apply()
    fun setOpacity(context: Context, value: Int) = prefs(context).edit().putInt(OPACITY, value.coerceIn(0, 100)).apply()
    fun setClarity(context: Context, value: Int) = prefs(context).edit().putInt(CLARITY, value.coerceIn(0, 100)).apply()

    @JvmStatic
    fun advance(context: Context, skin: UiSkin) {
        val prefs = prefs(context)
        if (!prefs.getBoolean(PLAIN, false) && prefs.getBoolean(skin.shuffleKey, false)) next(context, skin)
    }

    fun next(context: Context, skin: UiSkin) {
        val prefs = prefs(context)
        val pool = pictures(prefs).filter { skin in it.skins }.map { it.id }
        if (pool.isEmpty()) return
        val used = prefs.getStringSet(skin.usedKey, null).orEmpty().toMutableSet()
        val choice = ThemeShuffle.next(pool, state(context, skin).selected, used, prefs.getString(LAST, null))
        prefs.edit().putString(skin.selectedKey, choice).putStringSet(skin.usedKey, used)
            .putBoolean(PLAIN, false).apply()
    }

    internal fun displayed(context: Context, skin: UiSkin, id: String?) {
        val prefs = prefs(context)
        if (id == null) {
            // All eligible copies failed to decode. Keep the library and shuffle
            // setting intact while showing the built-in illustration.
            prefs.edit().putString(skin.selectedKey, "").apply()
        } else if (id != prefs.getString(skin.selectedKey, null) || id != prefs.getString(LAST, null)) {
            prefs.edit().putString(skin.selectedKey, id).putString(LAST, id).apply()
        }
    }

    @JvmStatic
    fun attach(activity: ComponentActivity) {
        val root = activity.findViewById<ViewGroup>(android.R.id.content) ?: return
        val current = root.getChildAt(0) as? ThemeWallpaper
        if (current == null) root.addView(ThemeWallpaper(activity), 0, ViewGroup.LayoutParams(-1, -1))
        else current.refresh()
    }
}
