package dev.betterendfield.next

import android.app.Activity
import android.content.Intent
import android.os.Bundle
import android.widget.Toast
import androidx.activity.compose.setContent
import androidx.compose.foundation.layout.*
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import dev.betterendfield.next.ui.*

/** An author page is bound to one installed generation for the entire activity. */
internal class BemWebActivity : ModuleActivity() {
    companion object {
        private const val REQUEST = 7421
        private const val GENERATION = "generation"

        @JvmStatic fun open(activity: Activity, generation: String) {
            activity.startActivityForResult(
                Intent(activity, BemWebActivity::class.java).putExtra(GENERATION, generation), REQUEST)
        }

        @JvmStatic fun handleResult(page: BemInstallPage, request: Int, result: Int, data: Intent?): Boolean {
            if (request != REQUEST) return false
            if (result == RESULT_OK) data?.getStringExtra(GENERATION)?.let(page::showDetails)
            return true
        }
    }

    private val generation by lazy { intent.getStringExtra(GENERATION).orEmpty() }

    override fun onCreate(state: Bundle?) {
        super.onCreate(state)
        setContent {
            BemTheme {
                Panel(rememberBemWebPanel(generation, readOnly = false, onStandard = ::standard))
            }
        }
    }

    @Composable
    private fun Panel(page: BemWebPanel) {
        Column(Modifier.fillMaxSize().windowInsetsPadding(WindowInsets.safeDrawing)) {
            Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                Box(Modifier.weight(1f)) {
                    PageHeader(page.name, "‹", Runnable { finish() }, stringResource(R.string.library_standard),
                        Runnable { standard() })
                }
                SquareSwitch(page.enabled, {
                    requestModelToggle(this@BemWebActivity, listOf(generation), !page.enabled,
                        page::toggle, { page.saveFailed() })
                }, Modifier.padding(end = 12.dp),
                    enabled = page.loaded, label = stringResource(R.string.bem_page_enable))
            }
            page.Content(Modifier.weight(1f).fillMaxWidth().padding(horizontal = 12.dp).padding(bottom = 12.dp))
        }
    }

    private fun standard(message: Int = 0) {
        if (isFinishing || isDestroyed) return
        if (message != 0) Toast.makeText(this, message, Toast.LENGTH_SHORT).show()
        setResult(RESULT_OK, Intent().putExtra(GENERATION, generation))
        finish()
    }
}
