package com.pebblaps.companion

import android.content.Context

/**
 * Rolling buffer of recent readings, used to draw the graph on the watch.
 *
 * Phase 1 has to accumulate this itself: the AAPS status broadcast carries only
 * the current reading, and AAPS exposes no ContentProvider or other query
 * interface for history. So the graph starts empty on a fresh install and fills
 * in over the next few hours.
 *
 * Two series are kept, on the same grid and window: glucose, and IOB for the
 * insulin band. They are stored separately rather than as one point because
 * they are timestamped differently - see [record] and [recordIob].
 *
 * Phase 2 removes this entirely - an in-AAPS plugin can read the glucose table
 * directly, the way the Garmin plugin does via LoopHub.getGlucoseValues().
 */
class HistoryStore(context: Context) {

    private val prefs = context.applicationContext
        .getSharedPreferences("pebblaps_history", Context.MODE_PRIVATE)

    /**
     * Records a reading, ignoring one already stored.
     *
     * Dedup matters: AAPS broadcasts on three separate events
     * (EventLoopUpdateGui, EventAutosensCalculationFinished,
     * EventOverviewBolusProgress), so the same reading arrives several times
     * between CGM samples.
     */
    fun record(epochSeconds: Long, bgMgdl: Int) {
        if (bgMgdl <= 0 || epochSeconds <= 0) return
        append(KEY_POINTS, epochSeconds, bgMgdl)
    }

    /**
     * Records the current IOB.
     *
     * Timestamped with the broadcast's own wall clock, not the glucose
     * timestamp: IOB is a now-value, and the three broadcasts AAPS fires per CGM
     * sample share one `glucoseTimeStamp` while carrying *different* IOB. Keying
     * on the reading would collapse them onto each other and throw away the
     * newest one.
     *
     * Unlike glucose, 0 and negative are both legitimate here - IOB goes below
     * zero after a zero temp - so only the timestamp is validated.
     */
    fun recordIob(nowSeconds: Long, iobX100: Int) {
        if (nowSeconds <= 0) return
        append(KEY_IOB_POINTS, nowSeconds, iobX100)
    }

    fun load(): List<Pair<Long, Int>> = loadSeries(KEY_POINTS)

    fun loadIob(): List<Pair<Long, Int>> = loadSeries(KEY_IOB_POINTS)

    /**
     * Resamples the glucose buffer onto fixed-width buckets ending at
     * [nowSeconds], oldest first.
     *
     * Fixed buckets rather than raw points because it makes the x-axis honest:
     * CGM readings are only nominally five minutes apart, and plotting them
     * evenly spaced would quietly compress a dropout into looking like normal
     * sampling. Empty buckets stay 0 and are drawn as gaps.
     */
    fun toBuckets(nowSeconds: Long): ByteArray =
        bucket(loadSeries(KEY_POINTS), nowSeconds, PebbleProtocol::encodeHistoryByte)

    /** The IOB series on the same grid, for the insulin band under the graph. */
    fun toIobBuckets(nowSeconds: Long): ByteArray =
        bucket(loadSeries(KEY_IOB_POINTS), nowSeconds, PebbleProtocol::encodeIobByte)

    private fun append(key: String, epochSeconds: Long, value: Int) {
        val cutoff = epochSeconds - RETENTION_SECONDS
        val kept = loadSeries(key)
            .filter { it.first > cutoff && it.first != epochSeconds }
            .toMutableList()

        kept.add(epochSeconds to value)
        kept.sortBy { it.first }

        // Guard against unbounded growth if timestamps ever look strange.
        val trimmed = if (kept.size > MAX_ENTRIES) kept.takeLast(MAX_ENTRIES) else kept

        prefs.edit()
            .putString(key, trimmed.joinToString(";") { "${it.first},${it.second}" })
            .apply()
    }

    private fun loadSeries(key: String): List<Pair<Long, Int>> {
        val raw = prefs.getString(key, null) ?: return emptyList()
        if (raw.isEmpty()) return emptyList()
        return raw.split(';').mapNotNull { entry ->
            val parts = entry.split(',')
            if (parts.size != 2) return@mapNotNull null
            val epoch = parts[0].toLongOrNull() ?: return@mapNotNull null
            val value = parts[1].toIntOrNull() ?: return@mapNotNull null
            epoch to value
        }
    }

    private fun bucket(
        points: List<Pair<Long, Int>>,
        nowSeconds: Long,
        encode: (Int?) -> Byte,
    ): ByteArray {
        val step = PebbleProtocol.HISTORY_STEP_MINUTES * 60L
        val count = PebbleProtocol.HISTORY_BUCKETS
        val newestStart = (nowSeconds / step) * step
        val oldestStart = newestStart - (count - 1) * step

        // Latest reading wins within a bucket.
        val best = HashMap<Int, Pair<Long, Int>>()
        for ((epoch, value) in points) {
            if (epoch < oldestStart || epoch > newestStart + step) continue
            val index = ((epoch - oldestStart) / step).toInt().coerceIn(0, count - 1)
            val existing = best[index]
            if (existing == null || epoch >= existing.first) {
                best[index] = epoch to value
            }
        }

        val out = ByteArray(count)
        for (i in 0 until count) {
            out[i] = encode(best[i]?.second)
        }
        return out
    }

    private companion object {
        const val KEY_POINTS = "points"
        const val KEY_IOB_POINTS = "iob_points"
        val RETENTION_SECONDS =
            PebbleProtocol.HISTORY_STEP_MINUTES.toLong() * PebbleProtocol.HISTORY_BUCKETS * 60
        const val MAX_ENTRIES = 300
    }
}
