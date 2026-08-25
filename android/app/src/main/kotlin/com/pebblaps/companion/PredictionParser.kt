package com.pebblaps.companion

import android.util.Log
import org.json.JSONObject

/**
 * Pulls AAPS's own predicted BG curves out of the status broadcast.
 *
 * TizenPlugin puts `loop.lastRun.request.json()` into the `suggested` and
 * `enacted` extras. That is DetermineBasalResult.json(), which serialises the
 * whole RT result including `predBGs` - the same arrays the AAPS home screen
 * plots. Each is a list of mg/dL values on a 5-minute grid starting at the APS
 * run time (see APSResult.latestPredictionsTime, which advances by
 * `(size - 1) * 5 * 60 * 1000`).
 */
object PredictionParser {

    private const val TAG = "PebblAPS/Pred"

    data class Predictions(
        val iob: List<Int>,
        val uam: List<Int>,
        /** Unix seconds the first element of each list corresponds to. */
        val startEpochSeconds: Long,
    ) {
        val isEmpty: Boolean get() = iob.isEmpty() && uam.isEmpty()

        companion object {
            val NONE = Predictions(emptyList(), emptyList(), 0)
        }
    }

    /**
     * @param json the `suggested` or `enacted` extra, which may be absent, the
     *   literal string "null", or unparseable if AAPS changes shape.
     * @param runEpochSeconds when the APS ran, i.e. what the first predicted
     *   point corresponds to.
     */
    fun parse(json: String?, runEpochSeconds: Long): Predictions {
        if (json.isNullOrBlank() || json == "null") return Predictions.NONE
        if (runEpochSeconds <= 0) return Predictions.NONE

        return try {
            val predBGs = JSONObject(json).optJSONObject("predBGs")
                ?: return Predictions.NONE
            Predictions(
                iob = readArray(predBGs, "IOB"),
                uam = readArray(predBGs, "UAM"),
                startEpochSeconds = runEpochSeconds,
            )
        } catch (e: Exception) {
            // Never let a shape change in AAPS take out the whole status update;
            // the graph simply loses its forecast.
            Log.w(TAG, "could not parse predBGs: ${e.message}")
            Predictions.NONE
        }
    }

    private fun readArray(parent: JSONObject, key: String): List<Int> {
        val array = parent.optJSONArray(key) ?: return emptyList()
        val out = ArrayList<Int>(array.length())
        for (i in 0 until array.length()) {
            val value = array.optInt(i, -1)
            if (value > 0) out.add(value)
        }
        return out
    }

    /**
     * Resamples a prediction list onto the forward buckets the watch draws,
     * starting at the bucket containing [nowSeconds].
     *
     * Predictions begin at the APS run time, which is usually a few minutes in
     * the past, so the leading points are already history by the time we send
     * them and get dropped here rather than being drawn ahead of now.
     */
    fun toFutureBuckets(values: List<Int>, startEpochSeconds: Long, nowSeconds: Long): ByteArray {
        val step = PebbleProtocol.HISTORY_STEP_MINUTES * 60L
        val count = PebbleProtocol.FUTURE_BUCKETS
        val out = ByteArray(count)
        if (values.isEmpty() || startEpochSeconds <= 0) return out

        val firstBucketStart = (nowSeconds / step) * step + step
        for (i in 0 until count) {
            val bucketStart = firstBucketStart + i * step
            val index = ((bucketStart - startEpochSeconds) / step).toInt()
            if (index < 0 || index >= values.size) continue
            out[i] = PebbleProtocol.encodeHistoryByte(values[index])
        }
        return out
    }
}
