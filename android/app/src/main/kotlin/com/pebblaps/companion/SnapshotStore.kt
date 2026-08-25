package com.pebblaps.companion

import android.content.Context

/**
 * Last known status, persisted so a REQUEST from the watch can be answered
 * immediately instead of waiting up to five minutes for AAPS to broadcast
 * again. Also survives our process being killed between broadcasts.
 */
class SnapshotStore(context: Context) {

    private val prefs = context.applicationContext
        .getSharedPreferences("pebblaps_snapshot", Context.MODE_PRIVATE)

    var lastSendResult: String?
        get() = prefs.getString(KEY_LAST_RESULT, null)
        set(value) = prefs.edit().putString(KEY_LAST_RESULT, value).apply()

    var lastSendAtMillis: Long
        get() = prefs.getLong(KEY_LAST_SEND_AT, 0L)
        set(value) = prefs.edit().putLong(KEY_LAST_SEND_AT, value).apply()

    fun save(snapshot: GlucoseSnapshot) {
        prefs.edit()
            .putInt(KEY_BG, snapshot.bgMgdl)
            .putInt(KEY_TREND, snapshot.trend)
            .putInt(KEY_DELTA, snapshot.deltaMgdl)
            .putLong(KEY_EPOCH, snapshot.epochSeconds)
            .putBoolean(KEY_MMOL, snapshot.mmol)
            .putInt(KEY_HIGH, snapshot.highMgdl)
            .putInt(KEY_LOW, snapshot.lowMgdl)

            .putInt(KEY_IOB, snapshot.iobX100)
            .putInt(KEY_COB, snapshot.cobG)
            .putInt(KEY_BASAL, snapshot.basalX100)
            .putBoolean(KEY_TBR, snapshot.tbrActive)

            .putLong(KEY_LOOP_EPOCH, snapshot.loopEpochSeconds)
            .putInt(KEY_LOOP_STATE, snapshot.loopState)

            .putInt(KEY_PUMP_BATTERY, snapshot.pumpBattery)
            .putInt(KEY_PHONE_BATTERY, snapshot.phoneBattery)
            .putInt(KEY_RESERVOIR, snapshot.reservoirX10)
            .putString(KEY_PUMP_TEXT, snapshot.pumpText)

            .putString(KEY_PROFILE_TEXT, snapshot.profileText)
            .putBoolean(KEY_TEMP_PROFILE, snapshot.tempProfile)

            .putString(KEY_PRED_IOB, snapshot.predIob.joinToString(","))
            .putString(KEY_PRED_UAM, snapshot.predUam.joinToString(","))
            .putLong(KEY_PRED_START, snapshot.predStartEpochSeconds)
            .apply()
    }

    fun load(): GlucoseSnapshot? {
        if (!prefs.contains(KEY_BG)) return null
        return GlucoseSnapshot(
            bgMgdl = prefs.getInt(KEY_BG, 0),
            trend = prefs.getInt(KEY_TREND, PebbleProtocol.Trend.NONE),
            deltaMgdl = prefs.getInt(KEY_DELTA, 0),
            epochSeconds = prefs.getLong(KEY_EPOCH, 0L),
            mmol = prefs.getBoolean(KEY_MMOL, false),
            highMgdl = prefs.getInt(KEY_HIGH, GlucoseSnapshot.DEFAULT_HIGH_MGDL),
            lowMgdl = prefs.getInt(KEY_LOW, GlucoseSnapshot.DEFAULT_LOW_MGDL),

            iobX100 = prefs.getInt(KEY_IOB, 0),
            cobG = prefs.getInt(KEY_COB, -1),
            basalX100 = prefs.getInt(KEY_BASAL, 0),
            tbrActive = prefs.getBoolean(KEY_TBR, false),

            loopEpochSeconds = prefs.getLong(KEY_LOOP_EPOCH, 0L),
            loopState = prefs.getInt(KEY_LOOP_STATE, PebbleProtocol.LoopState.UNKNOWN),

            pumpBattery = prefs.getInt(KEY_PUMP_BATTERY, -1),
            phoneBattery = prefs.getInt(KEY_PHONE_BATTERY, -1),
            reservoirX10 = prefs.getInt(KEY_RESERVOIR, -1),
            pumpText = prefs.getString(KEY_PUMP_TEXT, "").orEmpty(),

            profileText = prefs.getString(KEY_PROFILE_TEXT, "").orEmpty(),
            tempProfile = prefs.getBoolean(KEY_TEMP_PROFILE, false),

            predIob = readIntList(KEY_PRED_IOB),
            predUam = readIntList(KEY_PRED_UAM),
            predStartEpochSeconds = prefs.getLong(KEY_PRED_START, 0L),
        )
    }

    private fun readIntList(key: String): List<Int> {
        val raw = prefs.getString(key, null)
        if (raw.isNullOrEmpty()) return emptyList()
        return raw.split(',').mapNotNull { it.toIntOrNull() }
    }

    private companion object {
        const val KEY_BG = "bg_mgdl"
        const val KEY_TREND = "trend"
        const val KEY_DELTA = "delta_mgdl"
        const val KEY_EPOCH = "epoch_seconds"
        const val KEY_MMOL = "mmol"
        const val KEY_HIGH = "high_mgdl"
        const val KEY_LOW = "low_mgdl"
        const val KEY_IOB = "iob_x100"
        const val KEY_COB = "cob_g"
        const val KEY_BASAL = "basal_x100"
        const val KEY_TBR = "tbr_active"
        const val KEY_LOOP_EPOCH = "loop_epoch"
        const val KEY_LOOP_STATE = "loop_state"
        const val KEY_PUMP_BATTERY = "pump_battery"
        const val KEY_PHONE_BATTERY = "phone_battery"
        const val KEY_RESERVOIR = "reservoir_x10"
        const val KEY_PUMP_TEXT = "pump_text"
        const val KEY_PROFILE_TEXT = "profile_text"
        const val KEY_TEMP_PROFILE = "temp_profile"
        const val KEY_PRED_IOB = "pred_iob"
        const val KEY_PRED_UAM = "pred_uam"
        const val KEY_PRED_START = "pred_start"
        const val KEY_LAST_RESULT = "last_send_result"
        const val KEY_LAST_SEND_AT = "last_send_at"
    }
}
