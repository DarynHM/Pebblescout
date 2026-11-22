package com.pebblaps.companion

import android.os.Bundle
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/**
 * Exercises the parser against the bundle AAPS's TizenPlugin actually builds.
 * Field names and types here are taken from TizenPlugin.bgStatus().
 */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [34])
class GlucoseSnapshotTest {

    private fun aapsBundle(
        glucoseMgdl: Double? = 112.0,
        timestampMs: Long? = 1_754_000_000_000L,
        units: String? = "mg/dl",
        slopeArrow: String? = "Flat",
        deltaMgdl: Double? = -2.0,
        high: Double? = 180.0,
        low: Double? = 72.0,
    ) = Bundle().apply {
        glucoseMgdl?.let { putDouble("glucoseMgdl", it) }
        timestampMs?.let { putLong("glucoseTimeStamp", it) }
        units?.let { putString("units", it) }
        slopeArrow?.let { putString("slopeArrow", it) }
        deltaMgdl?.let { putDouble("deltaMgdl", it) }
        high?.let { putDouble("high", it) }
        low?.let { putDouble("low", it) }
    }

    @Test
    fun `parses a typical mg per dl broadcast`() {
        val s = GlucoseSnapshot.fromAapsBundle(aapsBundle())!!
        assertEquals(112, s.bgMgdl)
        assertEquals(PebbleProtocol.Trend.FLAT, s.trend)
        assertEquals(-2, s.deltaMgdl)
        assertEquals(1_754_000_000L, s.epochSeconds)
        assertEquals(false, s.mmol)
        assertEquals(180, s.highMgdl)
        assertEquals(72, s.lowMgdl)
    }

    @Test
    fun `timestamp is converted from milliseconds to seconds`() {
        val s = GlucoseSnapshot.fromAapsBundle(aapsBundle(timestampMs = 1_700_000_123_456L))!!
        assertEquals(1_700_000_123L, s.epochSeconds)
    }

    /**
     * The regression this guards: `high` and `low` come from UnitDoubleKey
     * preferences and arrive in the user's display unit, unlike every other
     * glucose field in the bundle. Taken literally, an mmol/L user's thresholds
     * would be 10 and 4 mg/dL and every reading would colour as high.
     */
    @Test
    fun `mmol thresholds are converted to mg per dl`() {
        val s = GlucoseSnapshot.fromAapsBundle(
            aapsBundle(units = "mmol", high = 10.0, low = 4.0)
        )!!
        assertEquals(true, s.mmol)
        assertEquals(180, s.highMgdl)
        assertEquals(72, s.lowMgdl)
        // The reading itself is always mg/dL on the wire, converted on the watch.
        assertEquals(112, s.bgMgdl)
    }

    @Test
    fun `returns null when the bundle carries no glucose value`() {
        // TizenPlugin.bgStatus() returns early with no recent reading, so a
        // loop- or pump-only broadcast is normal and must not crash us.
        val pumpOnly = Bundle().apply {
            putLong("pumpTimeStamp", 1_754_000_000_000L)
            putDouble("pumpReservoir", 143.0)
            putInt("pumpBattery", 82)
        }
        assertNull(GlucoseSnapshot.fromAapsBundle(pumpOnly))
    }

    @Test
    fun `returns null for an empty bundle`() {
        assertNull(GlucoseSnapshot.fromAapsBundle(Bundle()))
    }

    @Test
    fun `survives a bundle with only the glucose value`() {
        val s = GlucoseSnapshot.fromAapsBundle(
            aapsBundle(timestampMs = null, units = null, slopeArrow = null,
                       deltaMgdl = null, high = null, low = null)
        )!!
        assertEquals(112, s.bgMgdl)
        assertEquals(0, s.deltaMgdl)
        assertEquals(GlucoseSnapshot.DEFAULT_HIGH_MGDL, s.highMgdl)
        assertEquals(GlucoseSnapshot.DEFAULT_LOW_MGDL, s.lowMgdl)
    }

    @Test
    fun `rejects a zero or negative glucose value`() {
        assertNull(GlucoseSnapshot.fromAapsBundle(aapsBundle(glucoseMgdl = 0.0)))
        assertNull(GlucoseSnapshot.fromAapsBundle(aapsBundle(glucoseMgdl = -5.0)))
    }

    @Test
    fun `rounds rather than truncates`() {
        assertEquals(113, GlucoseSnapshot.fromAapsBundle(aapsBundle(glucoseMgdl = 112.6))!!.bgMgdl)
        assertEquals(112, GlucoseSnapshot.fromAapsBundle(aapsBundle(glucoseMgdl = 112.4))!!.bgMgdl)
    }

    // -----------------------------------------------------------------------
    // Carry-forward
    //
    // AAPS broadcasts on EventOverviewBolusProgress and
    // EventAutosensCalculationFinished as well as on loop runs, and those
    // bundles routinely omit whole sections. Resetting on a partial bundle made
    // the watch blink to "No loop data" and IOB 0.00U several times an hour.
    // -----------------------------------------------------------------------

    private fun fullSnapshot() = GlucoseSnapshot(
        bgMgdl = 100,
        trend = PebbleProtocol.Trend.FLAT,
        deltaMgdl = 1,
        epochSeconds = 1_753_999_000L,
        mmol = false,
        highMgdl = 180,
        lowMgdl = 72,
        iobX100 = 191,
        cobG = 24,
        basalX100 = 85,
        tbrActive = true,
        loopEpochSeconds = 1_753_999_500L,
        loopState = PebbleProtocol.LoopState.ENACTED,
        pumpBattery = 87,
        reservoirX10 = 1430,
        pumpText = "Omnipod 143U",
        profileText = "Default (90%)",
        tempProfile = true,
    )

    @Test
    fun `a partial bundle keeps the previous loop, pump and treatment values`() {
        val s = GlucoseSnapshot.fromAapsBundle(aapsBundle(), fullSnapshot())!!

        assertEquals(1_753_999_500L, s.loopEpochSeconds)
        assertEquals(PebbleProtocol.LoopState.ENACTED, s.loopState)
        assertEquals(87, s.pumpBattery)
        assertEquals(1430, s.reservoirX10)
        assertEquals("Omnipod 143U", s.pumpText)
        assertEquals(191, s.iobX100)
        assertEquals(24, s.cobG)
        assertEquals(85, s.basalX100)
        assertEquals(true, s.tbrActive)
        assertEquals("Default (90%)", s.profileText)
        assertEquals(true, s.tempProfile)
    }

    @Test
    fun `glucose always comes from the new bundle, never the previous one`() {
        val s = GlucoseSnapshot.fromAapsBundle(
            aapsBundle(glucoseMgdl = 143.0, deltaMgdl = 7.0, timestampMs = 1_754_000_300_000L),
            fullSnapshot(),
        )!!
        assertEquals(143, s.bgMgdl)
        assertEquals(7, s.deltaMgdl)
        assertEquals(1_754_000_300L, s.epochSeconds)
    }

    /** Guards the default parameter: no previous must behave exactly as before. */
    @Test
    fun `without a previous snapshot a partial bundle still yields the defaults`() {
        val s = GlucoseSnapshot.fromAapsBundle(aapsBundle())!!
        assertEquals(0L, s.loopEpochSeconds)
        assertEquals(PebbleProtocol.LoopState.UNKNOWN, s.loopState)
        assertEquals(-1, s.pumpBattery)
        assertEquals(-1, s.reservoirX10)
        assertEquals(0, s.iobX100)
        assertEquals(-1, s.cobG)
        assertEquals(0, s.basalX100)
        assertEquals(false, s.tbrActive)
        assertEquals("", s.profileText)
    }

    /**
     * A bundle that does carry the section wins over the previous one, including
     * when the new value is a legitimate zero - the case a naive
     * "carry forward anything falsy" merge would get wrong.
     */
    @Test
    fun `a present section overrides the previous value even when it is zero`() {
        val bundle = aapsBundle().apply {
            putDouble("iob", 0.0)
            putDouble("baseBasal", 0.0)
        }
        val s = GlucoseSnapshot.fromAapsBundle(bundle, fullSnapshot())!!
        assertEquals(0, s.iobX100)
        assertEquals(0, s.basalX100)
        // No temp basal keys in this bundle, but the section was present.
        assertEquals(false, s.tbrActive)
    }

    @Test
    fun `a recent forecast is carried forward and a stale one is dropped`() {
        val nowSeconds = System.currentTimeMillis() / 1000L

        val recent = fullSnapshot().copy(
            predIob = listOf(120, 118, 115),
            predStartEpochSeconds = nowSeconds - 300,
        )
        assertEquals(
            listOf(120, 118, 115),
            GlucoseSnapshot.fromAapsBundle(aapsBundle(), recent)!!.predIob,
        )

        val stale = recent.copy(predStartEpochSeconds = nowSeconds - (30 * 60))
        assertEquals(
            emptyList<Int>(),
            GlucoseSnapshot.fromAapsBundle(aapsBundle(), stale)!!.predIob,
        )
    }
}
