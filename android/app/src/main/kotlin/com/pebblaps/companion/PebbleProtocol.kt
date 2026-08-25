package com.pebblaps.companion

import java.util.UUID

/**
 * The PebblAPS wire protocol.
 *
 * Key numbers are frozen and must match `messageKeys` in the watchapp's
 * package.json exactly. Android builds separately from the watchapp, so there
 * is no build-time checking of this - a mismatch shows up as a watch that
 * silently displays nothing.
 *
 * Everything numeric travels in mg/dL. The watch converts for display, so the
 * wire format never depends on a display preference. This mirrors AAPS itself,
 * whose internal glucose values are always mg/dL.
 *
 * This file is deliberately free of Android dependencies so it can move into
 * the AAPS PebblePlugin unchanged.
 */
object PebbleProtocol {

    /** Must never change: the watch identifies the app by this. */
    val WATCHAPP_UUID: UUID = UUID.fromString("fc44c4a5-3cb9-4269-a230-5a2aeaf9bb2f")

    // Phone -> watch, 0..15.
    const val KEY_BG_MGDL = 0u
    const val KEY_TREND = 1u
    const val KEY_DELTA_MGDL = 2u
    const val KEY_BG_EPOCH = 3u
    const val KEY_UNITS_MMOL = 4u
    const val KEY_HIGH_MGDL = 5u
    const val KEY_LOW_MGDL = 6u

    /** Insulin on board x100, so the wire stays integral. */
    const val KEY_IOB_X100 = 7u
    const val KEY_COB_G = 8u
    /** Currently running basal rate in U/h x100 (temp basal if one is active). */
    const val KEY_BASAL_X100 = 9u
    /** Unix seconds of the last loop run. */
    const val KEY_LOOP_EPOCH = 10u
    const val KEY_LOOP_STATE = 11u
    const val KEY_PUMP_BATTERY = 12u
    const val KEY_PHONE_BATTERY = 13u
    const val KEY_RESERVOIR_X10 = 14u
    const val KEY_PUMP_TEXT = 15u

    // Watch -> phone, 16..21.
    const val KEY_REQUEST = 16u
    // 17..21 reserved: carbs, temp target + duration, pump disconnect, confirm token.

    // Phone -> watch continued. Display keys resume at 22 because 16..21 were
    // already frozen for the command block before these fields were added.

    /**
     * BG history, oldest to newest, one byte per fixed-width bucket.
     *
     * 0 means no reading in that bucket, which is drawn as a gap rather than
     * interpolated - CGM dropouts are real and the graph should not invent a
     * line across one. Otherwise mg/dL = value * 2, giving 2..510 mg/dL at a
     * resolution far finer than one pixel on an 80px-tall plot.
     */
    const val KEY_BG_HISTORY = 22u
    const val KEY_HISTORY_STEP_MIN = 23u
    const val KEY_PROFILE_TEXT = 24u
    const val KEY_TEMP_PROFILE = 25u
    const val KEY_TBR_ACTIVE = 26u

    /**
     * Predicted BG, same encoding and bucket width as [KEY_BG_HISTORY] but
     * running forward from now. Sourced from AAPS's own predBGs, so these are
     * the same curves the AAPS home screen plots.
     */
    const val KEY_PRED_IOB = 27u
    const val KEY_PRED_UAM = 28u

    /** Minutes per bucket, past and future alike. */
    const val HISTORY_STEP_MINUTES = 5

    /** 2 hours of history at 5 minutes a bucket. */
    const val HISTORY_BUCKETS = 24

    /** 1 hour of prediction at 5 minutes a bucket. */
    const val FUTURE_BUCKETS = 12

    /** Loop state, mirroring what AAPS reports about its last run. */
    object LoopState {
        const val UNKNOWN = 0
        /** A suggestion was produced but nothing was enacted on the pump. */
        const val SUGGESTED = 1
        /** The loop enacted a change on the pump. */
        const val ENACTED = 2
    }

    /** Encodes mg/dL into one history byte. Returns 0 for "no data". */
    fun encodeHistoryByte(bgMgdl: Int?): Byte {
        if (bgMgdl == null || bgMgdl <= 0) return 0
        return ((bgMgdl / 2).coerceIn(1, 255)).toByte()
    }

    /**
     * Trend encoded as a monotonic 0..9 so the watch can derive an arrow angle
     * arithmetically rather than carrying a lookup of its own.
     */
    object Trend {
        const val NONE = 0
        const val TRIPLE_DOWN = 1
        const val DOUBLE_DOWN = 2
        const val SINGLE_DOWN = 3
        const val FORTY_FIVE_DOWN = 4
        const val FLAT = 5
        const val FORTY_FIVE_UP = 6
        const val SINGLE_UP = 7
        const val DOUBLE_UP = 8
        const val TRIPLE_UP = 9
    }

    /**
     * Maps the `slopeArrow` string AAPS broadcasts onto [Trend].
     *
     * These strings are the `text` values of AAPS's own TrendArrow enum
     * (core/data/.../model/TrendArrow.kt), not Nightscout direction strings,
     * though the two happen to coincide.
     */
    private val TREND_BY_AAPS_TEXT = mapOf(
        "NONE" to Trend.NONE,
        "TripleDown" to Trend.TRIPLE_DOWN,
        "DoubleDown" to Trend.DOUBLE_DOWN,
        "SingleDown" to Trend.SINGLE_DOWN,
        "FortyFiveDown" to Trend.FORTY_FIVE_DOWN,
        "Flat" to Trend.FLAT,
        "FortyFiveUp" to Trend.FORTY_FIVE_UP,
        "SingleUp" to Trend.SINGLE_UP,
        "DoubleUp" to Trend.DOUBLE_UP,
        "TripleUp" to Trend.TRIPLE_UP,
    )

    /**
     * Resolves a trend, falling back to the delta when the arrow is missing or
     * unrecognised. AAPS emits "NONE" whenever the CGM has not reported a
     * direction, which is common right after a sensor start, and showing a
     * derived arrow beats showing a question mark in that window.
     *
     * @param slopeArrow the raw AAPS `slopeArrow` extra, may be null
     * @param deltaMgdl change since the previous reading, mg/dL per ~5 min
     */
    fun resolveTrend(slopeArrow: String?, deltaMgdl: Double?): Int {
        val mapped = slopeArrow?.let { TREND_BY_AAPS_TEXT[it] }
        if (mapped != null && mapped != Trend.NONE) return mapped
        val delta = deltaMgdl ?: return Trend.NONE
        return when {
            delta >= 15.0 -> Trend.DOUBLE_UP
            delta >= 8.0 -> Trend.SINGLE_UP
            delta >= 3.0 -> Trend.FORTY_FIVE_UP
            delta > -3.0 -> Trend.FLAT
            delta > -8.0 -> Trend.FORTY_FIVE_DOWN
            delta > -15.0 -> Trend.SINGLE_DOWN
            else -> Trend.DOUBLE_DOWN
        }
    }
}
