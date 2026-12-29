package dev.betterendfield.next

import android.os.Message
import android.os.Messenger
import android.os.RemoteException
import androidx.compose.runtime.*
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.delay
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withTimeoutOrNull
import org.json.JSONArray
import org.json.JSONObject

/** One outstanding exchange per host. A late reply cannot update a different detail page. */
internal class OverlayDrivers(private val game: Messenger, val sceneProbe: Boolean) {
    fun capture() {
        if (sceneProbe) try { game.send(Message.obtain(null, OverlayModelSurface.SCENE_PROBE)) }
        catch (_: RemoteException) { /* The surface handles binder death. */ }
    }

    private val serial = Mutex()
    private var sequence = 0
    private var pending: CompletableDeferred<String?>? = null

    fun receive(reply: Message) {
        if (reply.arg1 == sequence) pending?.complete(reply.data.getString("drivers"))
    }

    suspend fun request(generation: String, id: String?, state: Int, speed: Int): String? = serial.withLock {
        val reply = CompletableDeferred<String?>()
        pending = reply
        try {
            game.send(Message.obtain(null, OverlayModelSurface.DRIVERS, ++sequence, 0).apply {
                data.putString("generation", generation)
                data.putString("id", id)
                data.putInt("state", state)
                data.putInt("speed", speed)
            })
            withTimeoutOrNull(2500) { reply.await() }
        } catch (_: RemoteException) { null }
        finally { pending = null }
    }
}

/** Only the host chooses the generation. Both native controls and SDK v1 use live driver state. */
internal class ModelPlayback(private val bridge: OverlayDrivers, private val generation: String) {
    var json by mutableStateOf("[]")
        private set

    suspend fun watch() {
        while (true) {
            json = bridge.request(generation, null, -1, 0) ?: "[]"
            delay(500)
        }
    }

    suspend fun command(method: String, args: JSONObject): String? {
        val id = args.opt("id") as? String ?: return "Unknown driver"
        val drivers = JSONArray(json)
        if ((0 until drivers.length()).none { drivers.getJSONObject(it).getString("id") == id })
            return "Unknown driver"
        val state = when (method) {
            "play" -> 1
            "pause" -> 2
            "stop" -> 0
            "speed" -> -1
            else -> return "Invalid driver command"
        }
        val speed = if (state == -1) {
            val value = args.opt("speed") as? Number ?: return "Invalid speed"
            if (value.toDouble() != value.toInt().toDouble() || value.toInt() !in 250..4000) return "Invalid speed"
            value.toInt()
        } else 0
        json = bridge.request(generation, id, state, speed) ?: return "Invalid driver command"
        return null
    }
}
