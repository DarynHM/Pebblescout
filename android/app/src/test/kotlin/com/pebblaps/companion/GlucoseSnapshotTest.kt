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
            putInt("phoneBattery", 82)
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
}
