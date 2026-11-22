package com.pebblaps.companion

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.util.Log
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.launch
import kotlinx.coroutines.withTimeoutOrNull

/**
 * Receives the status broadcast from AndroidAPS.
 *
 * This must stay **manifest-declared**. AAPS's TizenPlugin finds its targets
 * with PackageManager.queryBroadcastReceivers(), which only returns
 * manifest-declared receivers, and then sends explicitly to each package it
 * found. A runtime-registered receiver is never discovered, so it would sit
 * there receiving nothing with no error anywhere to explain why.
 *
 * The broadcast only fires if the user has enabled the "Tizen" plugin in
 * AAPS under Config Builder -> Sync. No permission is involved on either side.
 */
class AapsStatusReceiver : BroadcastReceiver() {

    override fun onReceive(context: Context, intent: Intent) {
        if (intent.action != ACTION_AAPS_STATUS) return

        val extras = intent.extras
        if (extras == null) {
            Log.w(TAG, "broadcast with no extras")
            return
        }

        val appContext = context.applicationContext
        val store = SnapshotStore(appContext)

        // Merged over the last snapshot, so a bundle that omits the loop or pump
        // section carries those values forward instead of blanking them. AAPS
        // broadcasts on bolus and autosens events too, and those are partial.
        val snapshot = GlucoseSnapshot.fromAapsBundle(extras, store.load())
        if (snapshot == null) {
            // Entirely normal: AAPS broadcasts on loop and bolus events too,
            // and those carry no glucose fields when there is no recent reading.
            Log.d(TAG, "broadcast without usable glucose data, ignoring")
            return
        }

        store.save(snapshot)
        // Records before sending so the graph always includes the reading the
        // number beside it is showing. Deduped internally, which matters because
        // AAPS broadcasts several times per CGM sample.
        val history = HistoryStore(appContext)
        history.record(snapshot.epochSeconds, snapshot.bgMgdl)
        // IOB is a now-value rather than a property of the reading, so it is
        // stamped with the broadcast's own clock. Note fromAapsBundle carries
        // IOB forward when a bundle omits it, so the curve holds flat across a
        // carry-forward instead of decaying - that is still the last figure AAPS
        // actually reported, which is the honest thing to plot.
        history.recordIob(System.currentTimeMillis() / 1000L, snapshot.iobX100)

        // goAsync keeps the receiver alive past onReceive so the bind-and-send
        // can complete. The budget is ~10s, which is also PebbleKit's bind
        // timeout, so cap our own wait below that to always release cleanly.
        val pending = goAsync()
        scope.launch {
            try {
                val result = withTimeoutOrNull(SEND_TIMEOUT_MS) {
                    WatchBridge.get(appContext).pushWithHistory(snapshot)
                } ?: "timed out waiting for Pebble app"
                store.lastSendResult = result
                store.lastSendAtMillis = System.currentTimeMillis()
                Log.i(TAG, "bg=${snapshot.bgMgdl} trend=${snapshot.trend} -> $result")
            } catch (e: Exception) {
                Log.e(TAG, "failed to relay to watch", e)
                store.lastSendResult = "error: ${e.message}"
            } finally {
                pending.finish()
            }
        }
    }

    companion object {
        private const val TAG = "PebblAPS/Receiver"
        private const val SEND_TIMEOUT_MS = 8_000L

        /** Intents.AAPS_BROADCAST in the AAPS source. */
        const val ACTION_AAPS_STATUS = "info.nightscout.androidaps.status"

        private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO)
    }
}
