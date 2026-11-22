package com.pebblaps.companion

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.util.Log
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withTimeoutOrNull
import kotlin.math.exp
import kotlin.math.sin

/**
 * Test harness, debug builds only.
 *
 * Lets the watchapp be launched and fed a synthetic reading from adb, which is
 * the only way to drive the display states on real hardware without waiting for
 * a real hypo. Lives in src/debug so it is absent from release builds entirely.
 *
 * Broadcast receivers run while the device is locked, so this also works
 * without unlocking the phone.
 *
 *   adb shell am broadcast -a com.pebblaps.companion.DEBUG_SEND \
 *     -n com.pebblaps.companion/.DebugTriggerReceiver \
 *     --ei bg 58 --ei trend 2 --ei delta -14 --ez launch true --ez fakeHistory true
 */
class DebugTriggerReceiver : BroadcastReceiver() {

    override fun onReceive(context: Context, intent: Intent) {
        if (intent.action != ACTION) return

        val appContext = context.applicationContext
        val store = SnapshotStore(appContext)
        val cached = store.load()

        val nowSeconds = System.currentTimeMillis() / 1000
        val ageMin = intent.getIntExtra("ageMin", 0)
        val bg = intent.getIntExtra("bg", cached?.bgMgdl ?: 112)

        val snapshot = GlucoseSnapshot(
            bgMgdl = bg,
            trend = intent.getIntExtra("trend", cached?.trend ?: PebbleProtocol.Trend.FLAT),
            deltaMgdl = intent.getIntExtra("delta", cached?.deltaMgdl ?: 0),
            epochSeconds = nowSeconds - (ageMin * 60L),
            mmol = intent.getBooleanExtra("mmol", cached?.mmol ?: false),
            highMgdl = intent.getIntExtra("high", cached?.highMgdl ?: GlucoseSnapshot.DEFAULT_HIGH_MGDL),
            lowMgdl = intent.getIntExtra("low", cached?.lowMgdl ?: GlucoseSnapshot.DEFAULT_LOW_MGDL),

            iobX100 = intent.getIntExtra("iob100", 191),
            cobG = intent.getIntExtra("cob", 24),
            basalX100 = intent.getIntExtra("basal100", 85),
            tbrActive = intent.getBooleanExtra("tbr", true),

            loopEpochSeconds = nowSeconds - intent.getIntExtra("loopAgeMin", 3) * 60L,
            loopState = intent.getIntExtra("loopState", PebbleProtocol.LoopState.ENACTED),

            pumpBattery = intent.getIntExtra("pumpBattery", 87),
            reservoirX10 = intent.getIntExtra("reservoir10", 1430),
            pumpText = intent.getStringExtra("pumpText") ?: "Omnipod 143U",

            profileText = intent.getStringExtra("profile") ?: "Default (90%)",
            tempProfile = intent.getBooleanExtra("tempProfile", true),
        )

        // The real graph fills in over three hours of wear. For testing, fake a
        // plausible curve so the plot can be checked immediately.
        if (intent.getBooleanExtra("fakeHistory", false)) {
            seedFakeHistory(appContext, nowSeconds, bg, snapshot.iobX100)
        }

        val launch = intent.getBooleanExtra("launch", false)
        val pending = goAsync()
        scope.launch {
            try {
                val bridge = WatchBridge.get(appContext)
                val result = withTimeoutOrNull(25_000) {
                    val launchResult = if (launch) {
                        val r = bridge.launchOnWatch()
                        // Give the watchapp time to start and open its inbox.
                        delay(2500)
                        r
                    } else {
                        "skipped"
                    }
                    "launch=$launchResult send=${bridge.pushWithHistory(snapshot)}"
                } ?: "timed out"

                store.save(snapshot)
                store.lastSendResult = result
                store.lastSendAtMillis = System.currentTimeMillis()
                Log.i(TAG, "DEBUG bg=${snapshot.bgMgdl} trend=${snapshot.trend} " +
                        "delta=${snapshot.deltaMgdl} ageMin=$ageMin mmol=${snapshot.mmol} -> $result")
            } catch (e: Exception) {
                Log.e(TAG, "debug send failed", e)
            } finally {
                pending.finish()
            }
        }
    }

    /**
     * Writes a sine-ish excursion across the whole window, ending at [endBg],
     * with a deliberate gap so the no-data path gets exercised too.
     */
    private fun seedFakeHistory(
        context: Context,
        nowSeconds: Long,
        endBg: Int,
        endIobX100: Int,
    ) {
        val history = HistoryStore(context)
        val step = PebbleProtocol.HISTORY_STEP_MINUTES * 60L
        val count = PebbleProtocol.HISTORY_BUCKETS

        for (i in 0 until count) {
            // Leave a hole a third of the way in to represent a CGM dropout.
            if (i in 11..13) continue
            // A full cycle so the curve returns to endBg at the right-hand edge
            // rather than running into the clamp and flatlining.
            val progress = i.toDouble() / (count - 1)
            val swing = sin(progress * 2 * Math.PI) * 45.0
            val value = (endBg + swing).toInt().coerceIn(40, 350)
            val epoch = nowSeconds - (count - 1 - i) * step
            history.record(epoch, if (i == count - 1) endBg else value)
        }

        // A bolus partway in, decaying towards the IOB being sent, so the band
        // has a shape rather than a flat line. Its own gap, in different buckets
        // from the glucose one, so the two are visibly independent.
        for (i in 0 until count) {
            if (i in 4..5) continue
            val epoch = nowSeconds - (count - 1 - i) * step
            val iob = when {
                i == count - 1 -> endIobX100
                i < BOLUS_BUCKET -> 40 + i * 8
                else -> (endIobX100 + (360 - endIobX100) * exp(-(i - BOLUS_BUCKET) / 7.0)).toInt()
            }
            history.recordIob(epoch, iob)
        }
    }

    private companion object {
        const val TAG = "PebblAPS/Debug"
        /** Where the synthetic bolus lands in the two-hour window. */
        const val BOLUS_BUCKET = 8
        const val ACTION = "com.pebblaps.companion.DEBUG_SEND"
        val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO)
    }
}
