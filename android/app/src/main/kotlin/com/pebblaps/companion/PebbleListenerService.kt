package com.pebblaps.companion

import android.util.Log
import io.rebble.pebblekit2.client.BasePebbleListenerService
import io.rebble.pebblekit2.common.model.PebbleDictionary
import io.rebble.pebblekit2.common.model.ReceiveResult
import io.rebble.pebblekit2.common.model.WatchIdentifier
import java.util.UUID

/**
 * Receives messages from the watchapp.
 *
 * The Pebble mobile app binds into this service, which is also what keeps our
 * process alive while the watchapp is open - hence no foreground service.
 */
class PebbleListenerService : BasePebbleListenerService() {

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
            replayLastSnapshot()
        } else {
            Log.d(TAG, "unhandled message from watch: $data")
        }

        return ReceiveResult.Ack
    }

    /**
     * The watchapp asks for data as soon as it opens, so it shows the current
     * reading straight away rather than sitting empty until AAPS next
     * broadcasts, which can be five minutes.
     */
    override fun onAppOpened(watchappUUID: UUID, watch: WatchIdentifier) {
        if (watchappUUID != PebbleProtocol.WATCHAPP_UUID) return
        Log.d(TAG, "watchapp opened")
    }

    override fun onAppClosed(watchappUUID: UUID, watch: WatchIdentifier) {
        Log.d(TAG, "watchapp closed")
    }

    private suspend fun replayLastSnapshot() {
        val store = SnapshotStore(applicationContext)
        val snapshot = store.load()
        if (snapshot == null) {
            Log.i(TAG, "no cached reading yet; watch will keep waiting")
            return
        }
        val result = WatchBridge.get(applicationContext).pushWithHistory(snapshot)
        store.lastSendResult = result
        store.lastSendAtMillis = System.currentTimeMillis()
        Log.i(TAG, "replayed cached reading -> $result")
    }

    private companion object {
        const val TAG = "PebblAPS/Listener"
    }
}
