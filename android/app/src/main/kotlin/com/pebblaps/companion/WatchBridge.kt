package com.pebblaps.companion

import android.content.Context
import android.util.Log
import io.rebble.pebblekit2.client.DefaultPebbleSender
import io.rebble.pebblekit2.client.PebbleSender
import io.rebble.pebblekit2.common.model.PebbleDictionaryItem
import io.rebble.pebblekit2.common.model.TransmissionResult

/**
 * Everything that talks to the watch.
 *
 * Kept deliberately thin and free of app-specific dependencies: in phase 2 this
 * class moves into the AAPS PebblePlugin more or less unchanged, with only the
 * source of the [GlucoseSnapshot] differing.
 *
 * Process-wide singleton because [DefaultPebbleSender] binds a service, and
 * rebinding on every broadcast would pay the bind cost (up to a 10s timeout)
 * every five minutes.
 */
class WatchBridge private constructor(context: Context) {

    private val appContext: Context = context.applicationContext
    private val sender: PebbleSender = DefaultPebbleSender(appContext)

    /**
     * The normal send: current reading plus the accumulated graph history.
     * Every caller should use this rather than [push] so the watch never ends
     * up with a stale graph beside a fresh number.
     */
    suspend fun pushWithHistory(snapshot: GlucoseSnapshot): String {
        val now = System.currentTimeMillis() / 1000
        val history = HistoryStore(appContext)
        return push(snapshot, history.toBuckets(now), now, history.toIobBuckets(now))
    }

    /**
     * Pushes a reading to the watchapp.
     *
     * @return a short human-readable outcome, for the diagnostics screen.
     */
    suspend fun push(
        snapshot: GlucoseSnapshot,
        history: ByteArray? = null,
        nowSeconds: Long = System.currentTimeMillis() / 1000,
        iobHistory: ByteArray? = null,
    ): String {
        val data = buildMap {
            put(PebbleProtocol.KEY_BG_MGDL, PebbleDictionaryItem.Int32(snapshot.bgMgdl))
            put(PebbleProtocol.KEY_TREND, PebbleDictionaryItem.UInt8(snapshot.trend))
            put(PebbleProtocol.KEY_DELTA_MGDL, PebbleDictionaryItem.Int32(snapshot.deltaMgdl))
            // Int32 is signed and epoch seconds stay well inside it until 2038.
            put(PebbleProtocol.KEY_BG_EPOCH, PebbleDictionaryItem.Int32(snapshot.epochSeconds.toInt()))
            put(PebbleProtocol.KEY_UNITS_MMOL, PebbleDictionaryItem.UInt8(if (snapshot.mmol) 1 else 0))
            put(PebbleProtocol.KEY_HIGH_MGDL, PebbleDictionaryItem.Int32(snapshot.highMgdl))
            put(PebbleProtocol.KEY_LOW_MGDL, PebbleDictionaryItem.Int32(snapshot.lowMgdl))

            put(PebbleProtocol.KEY_IOB_X100, PebbleDictionaryItem.Int32(snapshot.iobX100))
            put(PebbleProtocol.KEY_COB_G, PebbleDictionaryItem.Int32(snapshot.cobG))
            put(PebbleProtocol.KEY_BASAL_X100, PebbleDictionaryItem.Int32(snapshot.basalX100))
            put(PebbleProtocol.KEY_TBR_ACTIVE, PebbleDictionaryItem.UInt8(if (snapshot.tbrActive) 1 else 0))

            put(PebbleProtocol.KEY_LOOP_EPOCH, PebbleDictionaryItem.Int32(snapshot.loopEpochSeconds.toInt()))
            put(PebbleProtocol.KEY_LOOP_STATE, PebbleDictionaryItem.UInt8(snapshot.loopState))

            put(PebbleProtocol.KEY_PUMP_BATTERY, PebbleDictionaryItem.Int32(snapshot.pumpBattery))
            put(PebbleProtocol.KEY_RESERVOIR_X10, PebbleDictionaryItem.Int32(snapshot.reservoirX10))
            if (snapshot.profileText.isNotEmpty()) {
                put(PebbleProtocol.KEY_PROFILE_TEXT, PebbleDictionaryItem.Text(snapshot.profileText))
            }
            put(PebbleProtocol.KEY_TEMP_PROFILE, PebbleDictionaryItem.UInt8(if (snapshot.tempProfile) 1 else 0))

            if (history != null) {
                put(PebbleProtocol.KEY_BG_HISTORY, PebbleDictionaryItem.Bytes(history))
                put(
                    PebbleProtocol.KEY_HISTORY_STEP_MIN,
                    PebbleDictionaryItem.UInt8(PebbleProtocol.HISTORY_STEP_MINUTES),
                )
                // Same grid and window, so it rides along with the step key
                // rather than carrying one of its own. Omitted when every bucket
                // is empty, which leaves the watch hiding the band entirely
                // instead of drawing a flat line at nothing.
                if (iobHistory != null && iobHistory.any { it.toInt() != 0 }) {
                    put(PebbleProtocol.KEY_IOB_HISTORY, PebbleDictionaryItem.Bytes(iobHistory))
                }
            }

            // Only send prediction arrays that actually contain something, so a
            // loop that produced no forecast leaves the future half of the
            // graph blank rather than flat at zero.
            val predIob = PredictionParser.toFutureBuckets(
                snapshot.predIob, snapshot.predStartEpochSeconds, nowSeconds)
            if (predIob.any { it.toInt() != 0 }) {
                put(PebbleProtocol.KEY_PRED_IOB, PebbleDictionaryItem.Bytes(predIob))
            }
            val predUam = PredictionParser.toFutureBuckets(
                snapshot.predUam, snapshot.predStartEpochSeconds, nowSeconds)
            if (predUam.any { it.toInt() != 0 }) {
                put(PebbleProtocol.KEY_PRED_UAM, PebbleDictionaryItem.Bytes(predUam))
            }
        }

        val results = try {
            sender.sendDataToPebble(PebbleProtocol.WATCHAPP_UUID, data)
        } catch (e: Exception) {
            Log.e(TAG, "send threw", e)
            return "error: ${e.message}"
        }

        return describe(results)
    }

    /**
     * Brings the watchapp to the foreground on the watch.
     *
     * AppMessage only ever reaches the foreground app, so a send while the user
     * is on their watchface comes back as FailedDifferentAppOpen. This is here
     * for the manual test button, not for the broadcast path: having the phone
     * yank the watch to a different app every five minutes would be hostile.
     */
    suspend fun launchOnWatch(): String {
        val results = try {
            sender.startAppOnTheWatch(PebbleProtocol.WATCHAPP_UUID)
        } catch (e: Exception) {
            Log.e(TAG, "startApp threw", e)
            return "error: ${e.message}"
        }
        return describe(results)
    }

    private fun describe(results: Map<*, TransmissionResult>?): String {
        // A null map means the Pebble mobile app itself could not be reached -
        // not installed, too old, or not the selected app.
        if (results == null) return "no Pebble app reachable"
        if (results.isEmpty()) return "no watch connected"

        val outcome = results.values.first()
        val text = when (outcome) {
            is TransmissionResult.Success -> "sent"
            is TransmissionResult.FailedWatchNotConnected -> "watch not connected"
            is TransmissionResult.FailedWatchNacked -> "watch NACKed"
            is TransmissionResult.FailedTimeout -> "timed out"
            // Expected and benign: AppMessage only reaches the foreground app,
            // so this just means the user is not looking at PebblAPS.
            is TransmissionResult.FailedDifferentAppOpen -> "PebblAPS not open on watch"
            // Almost always a package.json companionApp mismatch.
            is TransmissionResult.FailedNoPermissions ->
                "not authorised - check companionApp package in watchapp package.json"
            is TransmissionResult.Unknown -> "unknown: ${outcome.message}"
        }
        Log.d(TAG, "send result: $text")
        return text
    }

    companion object {
        private const val TAG = "PebblAPS/Bridge"

        @Volatile
        private var instance: WatchBridge? = null

        fun get(context: Context): WatchBridge =
            instance ?: synchronized(this) {
                instance ?: WatchBridge(context).also { instance = it }
            }
    }
}
