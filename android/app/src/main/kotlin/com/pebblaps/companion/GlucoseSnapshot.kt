package com.pebblaps.companion

import android.os.Bundle

/**
 * One AAPS status update as PebblAPS understands it. All glucose quantities are
 * mg/dL; [mmol] only records how the user wants it displayed.
 */
data class GlucoseSnapshot(
    val bgMgdl: Int,
    val trend: Int,
    val deltaMgdl: Int,
    /** Unix seconds of the reading, not milliseconds. */
    val epochSeconds: Long,
    val mmol: Boolean,
    val highMgdl: Int,
    val lowMgdl: Int,

    val iobX100: Int = 0,
    val cobG: Int = 0,
    /** Running basal in U/h x100 - the temp basal rate when one is active. */
    val basalX100: Int = 0,
    val tbrActive: Boolean = false,

    /** Unix seconds of the last loop run, 0 if unknown. */
    val loopEpochSeconds: Long = 0,
    val loopState: Int = PebbleProtocol.LoopState.UNKNOWN,

    val pumpBattery: Int = -1,
    val reservoirX10: Int = -1,
    /** Parsed and stored, but no longer sent: the watch stopped rendering it. */
    val pumpText: String = "",

    val profileText: String = "",
    val tempProfile: Boolean = false,

    /** AAPS predBGs, mg/dL on a 5-minute grid from [predStartEpochSeconds]. */
    val predIob: List<Int> = emptyList(),
    val predUam: List<Int> = emptyList(),
    val predStartEpochSeconds: Long = 0,
) {
    companion object {
        const val DEFAULT_HIGH_MGDL = 180
        const val DEFAULT_LOW_MGDL = 72

        private const val MAX_TEXT = 20

        /**
         * How long a carried-forward forecast stays usable. Matches the watch
         * side STALE_AFTER_SECONDS: past that, a prediction is no longer
         * something to draw ahead of a current reading.
         */
        private const val PREDICTION_MAX_AGE_SECONDS = 15 * 60

        /**
         * Parses the bundle AAPS broadcasts on `info.nightscout.androidaps.status`.
         *
         * Every extra is optional on purpose. TizenPlugin builds the bundle from
         * five independent sections, each of which returns early when its data
         * is unavailable, so any subset can be missing. Returns null only when
         * there is no usable glucose value, since that is the one field this
         * display cannot do without.
         *
         * [previous] is the last snapshot we built, if any. Sections absent from
         * this bundle are carried forward from it rather than reset to zero:
         * AAPS also broadcasts on bolus and autosens events, and those bundles
         * routinely omit the loop and pump sections. Without this a healthy loop
         * blinks to "No loop data" and IOB drops to 0.00U several times an hour,
         * stating something false rather than merely something slightly old.
         *
         * Glucose itself is never carried forward: a stale reading must not be
         * dressed up as a current one.
         */
        fun fromAapsBundle(bundle: Bundle, previous: GlucoseSnapshot? = null): GlucoseSnapshot? {
            // getDouble returns 0.0 for a missing key, which is indistinguishable
            // from a real zero, so presence has to be checked explicitly.
            if (!bundle.containsKey("glucoseMgdl")) return null

            val bg = bundle.getDouble("glucoseMgdl")
            if (bg <= 0.0 || bg.isNaN()) return null

            val delta = optDouble(bundle, "deltaMgdl")
            val mmol = bundle.getString("units")?.startsWith("mmol", ignoreCase = true) == true

            val timestampMs = if (bundle.containsKey("glucoseTimeStamp")) {
                bundle.getLong("glucoseTimeStamp")
            } else {
                System.currentTimeMillis()
            }

            // A temp basal supersedes the profile basal as "what is running now".
            val baseBasal = optDouble(bundle, "baseBasal") ?: 0.0
            val tbrAbsolute = optDouble(bundle, "tempBasalAbsolute")
            val tbrPercent = if (bundle.containsKey("tempBasalPercent")) {
                bundle.getInt("tempBasalPercent")
            } else {
                null
            }
            val tbrActive = tbrAbsolute != null || tbrPercent != null
            // baseBasal is what tells us the basal section was included at all.
            // "no temp basal running" and "no basal data in this broadcast" look
            // identical otherwise, and only the second should carry forward.
            val hasBasalSection = bundle.containsKey("baseBasal") || tbrActive
            val runningBasal = when {
                tbrAbsolute != null -> tbrAbsolute
                tbrPercent != null -> baseBasal * tbrPercent / 100.0
                else -> baseBasal
            }

            // AAPS only includes the enacted keys when the loop actually changed
            // something on the pump; a suggestion alone carries only "suggested".
            val enactedMs = optLong(bundle, "enactedTimeStamp")
            val suggestedMs = optLong(bundle, "suggestedTimeStamp")
            val hasLoopSection = enactedMs != null || suggestedMs != null
            val loopState = when {
                enactedMs != null && enactedMs > 0 -> PebbleProtocol.LoopState.ENACTED
                suggestedMs != null && suggestedMs > 0 -> PebbleProtocol.LoopState.SUGGESTED
                else -> PebbleProtocol.LoopState.UNKNOWN
            }
            val loopMs = (enactedMs?.takeIf { it > 0 }) ?: (suggestedMs?.takeIf { it > 0 }) ?: 0L

            val profileName = bundle.getString("profile")?.takeIf { it.isNotEmpty() }

            // Both extras carry the same request.json() in TizenPlugin, but
            // only one is present when nothing was enacted.
            val parsed = PredictionParser.parse(
                bundle.getString("enacted") ?: bundle.getString("suggested"),
                loopMs / 1000L,
            )
            val predictions = if (parsed.isEmpty) carriedPredictions(previous) else parsed

            return GlucoseSnapshot(
                bgMgdl = Math.round(bg).toInt(),
                trend = PebbleProtocol.resolveTrend(bundle.getString("slopeArrow"), delta),
                deltaMgdl = Math.round(delta ?: 0.0).toInt(),
                epochSeconds = timestampMs / 1000L,
                mmol = mmol,
                highMgdl = readThresholdMgdl(
                    bundle, "high", mmol, previous?.highMgdl ?: DEFAULT_HIGH_MGDL),
                lowMgdl = readThresholdMgdl(
                    bundle, "low", mmol, previous?.lowMgdl ?: DEFAULT_LOW_MGDL),

                iobX100 = optDouble(bundle, "iob")?.let { Math.round(it * 100).toInt() }
                    ?: previous?.iobX100 ?: 0,
                // AAPS sends -1 for "COB not available"; keep that distinct from 0 g.
                cobG = optDouble(bundle, "cob")?.let { if (it < 0) -1 else Math.round(it).toInt() }
                    ?: previous?.cobG ?: -1,
                basalX100 = if (hasBasalSection) Math.round(runningBasal * 100).toInt()
                    else previous?.basalX100 ?: 0,
                tbrActive = if (hasBasalSection) tbrActive else previous?.tbrActive ?: false,

                loopEpochSeconds = if (hasLoopSection) loopMs / 1000L
                    else previous?.loopEpochSeconds ?: 0L,
                loopState = if (hasLoopSection) loopState
                    else previous?.loopState ?: PebbleProtocol.LoopState.UNKNOWN,

                pumpBattery = if (bundle.containsKey("pumpBattery")) bundle.getInt("pumpBattery")
                    else previous?.pumpBattery ?: -1,
                reservoirX10 = optDouble(bundle, "pumpReservoir")
                    ?.let { Math.round(it * 10).toInt() } ?: previous?.reservoirX10 ?: -1,
                pumpText = bundle.getString("pumpStatus")?.trim()?.takeIf { it.isNotEmpty() }
                    ?.take(MAX_TEXT) ?: previous?.pumpText.orEmpty(),

                profileText = profileName?.take(MAX_TEXT) ?: previous?.profileText.orEmpty(),
                tempProfile = if (profileName != null) isTempProfile(profileName)
                    else previous?.tempProfile ?: false,

                predIob = predictions.iob,
                predUam = predictions.uam,
                predStartEpochSeconds = predictions.startEpochSeconds,
            )
        }

        /**
         * The previous broadcast forecast, if it is still recent enough to mean
         * anything.
         *
         * [PredictionParser.toFutureBuckets] already drops points that have
         * fallen into the past, so a carried curve shortens honestly as it ages.
         * The cap stops a long-dead one lingering on the graph after the loop
         * has stopped running.
         */
        private fun carriedPredictions(previous: GlucoseSnapshot?): PredictionParser.Predictions {
            if (previous == null || previous.predStartEpochSeconds <= 0) {
                return PredictionParser.Predictions.NONE
            }
            val ageSeconds = System.currentTimeMillis() / 1000L - previous.predStartEpochSeconds
            if (ageSeconds > PREDICTION_MAX_AGE_SECONDS) return PredictionParser.Predictions.NONE
            return PredictionParser.Predictions(
                previous.predIob, previous.predUam, previous.predStartEpochSeconds)
        }

        /**
         * AAPS appends the percentage and time shift to the profile name when a
         * profile switch modifies it, e.g. "MyProfile (90%)". There is no
         * dedicated flag in the broadcast, so the suffix is the only signal
         * available without an in-AAPS plugin.
         */
        private fun isTempProfile(profileName: String): Boolean =
            profileName.contains('%') || Regex("""\(.*\)""").containsMatchIn(profileName)

        /**
         * The `high` and `low` extras come from UnitDoubleKey preferences, which
         * are stored in the user's display unit rather than mg/dL like every
         * other glucose field in the bundle. Left unconverted, an mmol/L user's
         * thresholds arrive as ~10 and ~4 and every reading colours as high.
         */
        private fun readThresholdMgdl(
            bundle: Bundle,
            key: String,
            mmol: Boolean,
            fallback: Int,
        ): Int {
            val raw = optDouble(bundle, key) ?: return fallback
            if (raw <= 0.0) return fallback
            return Math.round(if (mmol) raw * 18.0 else raw).toInt()
        }

        private fun optDouble(bundle: Bundle, key: String): Double? {
            if (!bundle.containsKey(key)) return null
            return bundle.getDouble(key).takeUnless { it.isNaN() }
        }

        private fun optLong(bundle: Bundle, key: String): Long? {
            if (!bundle.containsKey(key)) return null
            return bundle.getLong(key)
        }
    }
}
