package com.pebblaps.companion

import android.util.Log
import io.rebble.pebblekit2.client.BasePebbleListenerService
import io.rebble.pebblekit2.common.model.PebbleDictionary
import io.rebble.pebblekit2.common.model.ReceiveResult
import io.rebble.pebblekit2.common.model.WatchIdentifier
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.launch
import kotlinx.coroutines.withTimeoutOrNull
import java.util.UUID

/**
 * Receives messages from the watchapp.
 *
 * The Pebble mobile app binds into this service, which is also what keeps our
 * process alive while the watchapp is open - hence no foreground service.
 */
class PebbleListenerService : BasePebbleListenerService() {

    /**
     * The base class runs every suspend callback on `MainScope()`. This path
     * does two cold SharedPreferences reads and then waits on an AIDL round
     * trip, none of which belongs on the UI thread. Mirrors the scope
     * [AapsStatusReceiver] and [DebugTriggerReceiver] already use.
     */
    override val coroutineScope: CoroutineScope =
        CoroutineScope(SupervisorJob() + Dispatchers.IO)

    override fun onCreate() {
        super.onCreate()
        // The Pebble app binding us is usually what starts this process, so
        // everything the replay needs is cold at this point. Touch it now, off
        // the critical path.
        //
        // The sender's own service bind cannot be primed the same way:
        // DefaultPebbleSender only constructs its connector, and the actual
        // bindService happens lazily inside the first request. Constructing the
        // bridge here still saves doing it later.
        coroutineScope.launch {
            WatchBridge.get(applicationContext)
            SnapshotStore(applicationContext).load()
            HistoryStore(applicationContext).load()
        }
    }

    override suspend fun onMessageReceived(
        watchappUUID: UUID,
        data: PebbleDictionary,
        watch: WatchIdentifier,
    ): ReceiveResult {
        if (watchappUUID != PebbleProtocol.WATCHAPP_UUID) {
            return ReceiveResult.Nack
        }

        // Numbers always arrive as Int32/UInt32 regardless of the width the
        // watch sent, so don't pattern-match on UInt8 here.
        if (data.containsKey(PebbleProtocol.KEY_REQUEST)) {
            Log.d(TAG, "watch requested an update")
            replayLastSnapshot("request")
        } else {
            Log.d(TAG, "unhandled message from watch: $data")
        }

        return ReceiveResult.Ack
    }

    /**
     * The watchapp asks for data as soon as it opens, so it shows the current
     * reading straight away rather than sitting empty until AAPS next
     * broadcasts, which can be five minutes.
     *
     * Answering here as well as on the watch's own REQUEST means the reply does
     * not depend on that request surviving the trip: this signal comes straight
     * from the Pebble app, with no watch-to-phone hop to lose it. Whichever
     * arrives first wins and the other is debounced away.
     */
    override fun onAppOpened(watchappUUID: UUID, watch: WatchIdentifier) {
        if (watchappUUID != PebbleProtocol.WATCHAPP_UUID) return
        Log.d(TAG, "watchapp opened")
        coroutineScope.launch { replayLastSnapshot("opened") }
    }

    override fun onAppClosed(watchappUUID: UUID, watch: WatchIdentifier) {
        Log.d(TAG, "watchapp closed")
    }

    private suspend fun replayLastSnapshot(trigger: String) {
        if (!claimReplaySlot()) {
            Log.d(TAG, "replay ($trigger) skipped, one just went out")
            return
        }

        val store = SnapshotStore(applicationContext)
        val snapshot = store.load()
        if (snapshot == null) {
            Log.i(TAG, "no cached reading yet; watch will keep waiting")
            return
        }
        // The AIDL request underneath has no timeout of its own, so without
        // this a Pebble app that never invokes the callback leaves the coroutine
        // hanging forever and logs nothing after "watch requested an update".
        // Capped below PebbleKit's own 10s bind timeout, as in AapsStatusReceiver.
        val result = withTimeoutOrNull(SEND_TIMEOUT_MS) {
            WatchBridge.get(applicationContext).pushWithHistory(snapshot)
        } ?: "timed out waiting for Pebble app"
        store.lastSendResult = result
        store.lastSendAtMillis = System.currentTimeMillis()
        Log.i(TAG, "replayed cached reading ($trigger) -> $result")
    }

    /**
     * Lets one replay through per [REPLAY_DEBOUNCE_MS].
     *
     * `onAppOpened` and the watch's REQUEST normally land within milliseconds of
     * each other and both mean the same thing; sending twice would just make the
     * watch redraw the same reading.
     *
     * The window has to stay under the watch's shortest retry gap, which is
     * 1.5s (`REFRESH_BACKOFF_MS` in main.c). Any longer and a genuine retry -
     * sent because the first reply never landed - gets swallowed as a duplicate,
     * which is the opposite of what this is for.
     */
    private fun claimReplaySlot(): Boolean = synchronized(REPLAY_LOCK) {
        val now = System.currentTimeMillis()
        if (now - lastReplayAtMillis < REPLAY_DEBOUNCE_MS) return false
        lastReplayAtMillis = now
        true
    }

    private companion object {
        const val TAG = "PebblAPS/Listener"
        const val SEND_TIMEOUT_MS = 8_000L
        const val REPLAY_DEBOUNCE_MS = 1_200L

        val REPLAY_LOCK = Any()

        @Volatile
        var lastReplayAtMillis = 0L
    }
}
