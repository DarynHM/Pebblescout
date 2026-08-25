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
    val phoneBattery: Int = -1,
    val reservoirX10: Int = -1,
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
         * Parses the bundle AAPS broadcasts on `info.nightscout.androidaps.status`.
         *
         * Every extra is optional on purpose. TizenPlugin builds the bundle from
         * five independent sections, each of which returns early when its data
         * is unavailable, so any subset can be missing. Returns null only when
         * there is no usable glucose value, since that is the one field this
         * display cannot do without.
         */
        fun fromAapsBundle(bundle: Bundle): GlucoseSnapshot? {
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
            val runningBasal = when {
                tbrAbsolute != null -> tbrAbsolute
                tbrPercent != null -> baseBasal * tbrPercent / 100.0
                else -> baseBasal
            }

            // AAPS only includes the enacted keys when the loop actually changed
            // something on the pump; a suggestion alone carries only "suggested".
            val enactedMs = optLong(bundle, "enactedTimeStamp")
            val suggestedMs = optLong(bundle, "suggestedTimeStamp")
            val loopState = when {
                enactedMs != null && enactedMs > 0 -> PebbleProtocol.LoopState.ENACTED
                suggestedMs != null && suggestedMs > 0 -> PebbleProtocol.LoopState.SUGGESTED
                else -> PebbleProtocol.LoopState.UNKNOWN
            }
            val loopMs = (enactedMs?.takeIf { it > 0 }) ?: (suggestedMs?.takeIf { it > 0 }) ?: 0L

            val profileName = bundle.getString("profile").orEmpty()

            // Both extras carry the same request.json() in TizenPlugin, but
            // only one is present when nothing was enacted.
            val predictions = PredictionParser.parse(
                bundle.getString("enacted") ?: bundle.getString("suggested"),
                loopMs / 1000L,
            )

            return GlucoseSnapshot(
                bgMgdl = Math.round(bg).toInt(),
                trend = PebbleProtocol.resolveTrend(bundle.getString("slopeArrow"), delta),
                deltaMgdl = Math.round(delta ?: 0.0).toInt(),
                epochSeconds = timestampMs / 1000L,
                mmol = mmol,
                highMgdl = readThresholdMgdl(bundle, "high", mmol, DEFAULT_HIGH_MGDL),
                lowMgdl = readThresholdMgdl(bundle, "low", mmol, DEFAULT_LOW_MGDL),

                iobX100 = Math.round((optDouble(bundle, "iob") ?: 0.0) * 100).toInt(),
                // AAPS sends -1 for "COB not available"; keep that distinct from 0 g.
                cobG = (optDouble(bundle, "cob") ?: -1.0).let {
                    if (it < 0) -1 else Math.round(it).toInt()
                },
                basalX100 = Math.round(runningBasal * 100).toInt(),
                tbrActive = tbrActive,

                loopEpochSeconds = loopMs / 1000L,
                loopState = loopState,

                pumpBattery = if (bundle.containsKey("pumpBattery")) bundle.getInt("pumpBattery") else -1,
                phoneBattery = if (bundle.containsKey("phoneBattery")) bundle.getInt("phoneBattery") else -1,
                reservoirX10 = optDouble(bundle, "pumpReservoir")
                    ?.let { Math.round(it * 10).toInt() } ?: -1,
                pumpText = bundle.getString("pumpStatus").orEmpty().trim().take(MAX_TEXT),

                profileText = profileName.take(MAX_TEXT),
                tempProfile = isTempProfile(profileName),

                predIob = predictions.iob,
                predUam = predictions.uam,
                predStartEpochSeconds = predictions.startEpochSeconds,
            )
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
