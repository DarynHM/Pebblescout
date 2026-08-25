package com.pebblaps.companion

import android.content.Intent
import android.os.Bundle
import android.provider.Settings
import android.widget.Button
import android.widget.TextView
import androidx.appcompat.app.AppCompatActivity
import androidx.lifecycle.lifecycleScope
import io.rebble.pebblekit2.client.DefaultPebbleAndroidAppPicker
import io.rebble.pebblekit2.client.DefaultPebbleInfoRetriever
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlinx.coroutines.withTimeoutOrNull
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/**
 * Diagnostics only. There is no user-facing configuration yet; this screen
 * exists to answer "why is my watch not showing anything", which otherwise
 * involves guessing between four independent failure points: AAPS's Tizen
 * plugin being off, the Pebble app not being installed or selected, the watch
 * being disconnected, and the watchapp not being in the foreground.
 */
class MainActivity : AppCompatActivity() {

    private lateinit var statusView: TextView
    private lateinit var store: SnapshotStore

    private val timeFormat = SimpleDateFormat("HH:mm:ss", Locale.getDefault())

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.activity_main)

        store = SnapshotStore(this)
        statusView = findViewById(R.id.status)

        findViewById<Button>(R.id.refresh).setOnClickListener { refresh() }

        findViewById<Button>(R.id.resend).setOnClickListener {
            lifecycleScope.launch {
                val snapshot = store.load()
                if (snapshot == null) {
                    statusView.text = "No reading cached yet - nothing to send."
                    return@launch
                }
                val result = withContext(Dispatchers.IO) {
                    WatchBridge.get(applicationContext).pushWithHistory(snapshot)
                }
                store.lastSendResult = result
                store.lastSendAtMillis = System.currentTimeMillis()
                refresh()
            }
        }

        findViewById<Button>(R.id.launch).setOnClickListener {
            lifecycleScope.launch {
                val snapshot = store.load()
                val result = withContext(Dispatchers.IO) {
                    val bridge = WatchBridge.get(applicationContext)
                    val launched = bridge.launchOnWatch()
                    if (snapshot == null) {
                        "launch: $launched (no reading cached to send)"
                    } else {
                        // The watchapp needs a moment to come up and open its
                        // AppMessage inbox before it can receive anything.
                        kotlinx.coroutines.delay(1500)
                        "launch: $launched / send: ${bridge.pushWithHistory(snapshot)}"
                    }
                }
                store.lastSendResult = result
                store.lastSendAtMillis = System.currentTimeMillis()
                refresh()
            }
        }

        findViewById<Button>(R.id.battery).setOnClickListener {
            // AAPS broadcasts can be deferred in Doze; exempting this app is
            // the same step AAPS itself asks users to take.
            runCatching {
                startActivity(Intent(Settings.ACTION_IGNORE_BATTERY_OPTIMIZATION_SETTINGS))
            }
        }
    }

    override fun onResume() {
        super.onResume()
        refresh()
    }

    private fun refresh() {
        lifecycleScope.launch {
            val report = withContext(Dispatchers.IO) { buildReport() }
            statusView.text = report
        }
    }

    private suspend fun buildReport(): String = buildString {
        appendLine("WATCHAPP")
        appendLine("  uuid: ${PebbleProtocol.WATCHAPP_UUID}")
        appendLine("  companion package: $packageName")
        appendLine()

        appendLine("PEBBLE MOBILE APP")
        val picker = DefaultPebbleAndroidAppPicker.getInstance(applicationContext)
        val eligible = runCatching { picker.getAllEligibleApps() }.getOrDefault(emptyList())
        val selected = runCatching { picker.getCurrentlySelectedApp() }.getOrNull()
        if (eligible.isEmpty()) {
            appendLine("  none installed - install the Pebble (Core) app 1.0.7.7+")
        } else {
            appendLine("  selected: ${selected ?: "(none)"}")
            eligible.forEach { appendLine("  eligible: $it") }
        }
        appendLine()

        appendLine("CONNECTED WATCHES")
        val watches = runCatching {
            DefaultPebbleInfoRetriever(applicationContext).getConnectedWatches().firstOrEmpty()
        }.getOrDefault(emptyList())
        if (watches.isEmpty()) {
            appendLine("  none")
        } else {
            val retriever = DefaultPebbleInfoRetriever(applicationContext)
            watches.forEach { watch ->
                appendLine("  ${watch.name} [${watch.platform}] fw ${watch.firmwareVersionMajor}.${watch.firmwareVersionMinor}.${watch.firmwareVersionPatch}")
                // Which app is in the foreground decides whether a send can
                // land at all, so it belongs in the diagnostics.
                val active = runCatching {
                    withTimeoutOrNull(3_000) { retriever.getActiveApp(watch.id).first() }
                }.getOrNull()
                if (active == null) {
                    appendLine("    foreground app: unknown")
                } else {
                    val ours = if (active.id == PebbleProtocol.WATCHAPP_UUID) "  <-- PebblAPS" else ""
                    appendLine("    foreground app: ${active.name ?: active.id}$ours")
                }
            }
        }
        appendLine()

        appendLine("LAST READING FROM AAPS")
        val snapshot = store.load()
        if (snapshot == null) {
            appendLine("  none received yet")
            appendLine("  enable the Tizen plugin in AAPS:")
            appendLine("  Config Builder -> Sync -> Tizen")
        } else {
            val ageMin = (System.currentTimeMillis() / 1000 - snapshot.epochSeconds) / 60
            appendLine("  ${snapshot.bgMgdl} mg/dL  delta ${snapshot.deltaMgdl}  trend ${snapshot.trend}")
            appendLine("  range ${snapshot.lowMgdl}-${snapshot.highMgdl} mg/dL")
            appendLine("  display units: ${if (snapshot.mmol) "mmol/L" else "mg/dL"}")
            appendLine("  age: $ageMin min")
        }
        appendLine()

        appendLine("LAST SEND TO WATCH")
        val at = store.lastSendAtMillis
        appendLine("  result: ${store.lastSendResult ?: "never attempted"}")
        if (at > 0) appendLine("  at: ${timeFormat.format(Date(at))}")
    }
}

/**
 * getConnectedWatches() is a Flow that re-emits on change; for a one-shot
 * status read we only want whatever it has right now, and we must not block
 * the screen forever if the Pebble app never answers.
 */
private suspend fun <T> Flow<List<T>>.firstOrEmpty(): List<T> =
    withTimeoutOrNull(3_000) { first() } ?: emptyList()
