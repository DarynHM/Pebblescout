package com.pebblaps.companion

import org.junit.Assert.assertEquals
import org.junit.Test

/**
 * The trend strings here are the `text` values of AAPS's TrendArrow enum
 * (core/data/.../model/TrendArrow.kt). If AAPS ever renames one, this test is
 * what catches it, since a mismatch otherwise degrades silently to a fallback.
 */
class PebbleProtocolTest {

    @Test
    fun `maps every AAPS trend arrow string`() {
        val expected = mapOf(
            "TripleDown" to PebbleProtocol.Trend.TRIPLE_DOWN,
            "DoubleDown" to PebbleProtocol.Trend.DOUBLE_DOWN,
            "SingleDown" to PebbleProtocol.Trend.SINGLE_DOWN,
            "FortyFiveDown" to PebbleProtocol.Trend.FORTY_FIVE_DOWN,
            "Flat" to PebbleProtocol.Trend.FLAT,
            "FortyFiveUp" to PebbleProtocol.Trend.FORTY_FIVE_UP,
            "SingleUp" to PebbleProtocol.Trend.SINGLE_UP,
            "DoubleUp" to PebbleProtocol.Trend.DOUBLE_UP,
            "TripleUp" to PebbleProtocol.Trend.TRIPLE_UP,
        )
        expected.forEach { (text, code) ->
            assertEquals(text, code, PebbleProtocol.resolveTrend(text, null))
        }
    }

    @Test
    fun `arrow wins over delta when both are present`() {
        // A sharply negative delta must not override an explicit flat arrow.
        assertEquals(
            PebbleProtocol.Trend.FLAT,
            PebbleProtocol.resolveTrend("Flat", -20.0)
        )
    }

    @Test
    fun `falls back to delta when AAPS reports NONE`() {
        // Common right after a sensor start, where a derived arrow beats a
        // question mark on screen.
        assertEquals(PebbleProtocol.Trend.DOUBLE_UP, PebbleProtocol.resolveTrend("NONE", 20.0))
        assertEquals(PebbleProtocol.Trend.SINGLE_UP, PebbleProtocol.resolveTrend("NONE", 10.0))
        assertEquals(PebbleProtocol.Trend.FORTY_FIVE_UP, PebbleProtocol.resolveTrend("NONE", 4.0))
        assertEquals(PebbleProtocol.Trend.FLAT, PebbleProtocol.resolveTrend("NONE", 0.0))
        assertEquals(PebbleProtocol.Trend.FORTY_FIVE_DOWN, PebbleProtocol.resolveTrend("NONE", -4.0))
        assertEquals(PebbleProtocol.Trend.SINGLE_DOWN, PebbleProtocol.resolveTrend("NONE", -10.0))
        assertEquals(PebbleProtocol.Trend.DOUBLE_DOWN, PebbleProtocol.resolveTrend("NONE", -20.0))
    }

    @Test
    fun `falls back to delta for an unrecognised arrow string`() {
        assertEquals(
            PebbleProtocol.Trend.SINGLE_UP,
            PebbleProtocol.resolveTrend("SomethingNewInAaps", 10.0)
        )
    }

    @Test
    fun `reports NONE when there is nothing to go on`() {
        assertEquals(PebbleProtocol.Trend.NONE, PebbleProtocol.resolveTrend(null, null))
        assertEquals(PebbleProtocol.Trend.NONE, PebbleProtocol.resolveTrend("NONE", null))
    }

    @Test
    fun `trend codes are monotonic so the watch can derive an angle`() {
        // main.c indexes its angle table by these values and assumes
        // down..up ordering; keep them ascending.
        val ordered = listOf(
            PebbleProtocol.Trend.TRIPLE_DOWN,
            PebbleProtocol.Trend.DOUBLE_DOWN,
            PebbleProtocol.Trend.SINGLE_DOWN,
            PebbleProtocol.Trend.FORTY_FIVE_DOWN,
            PebbleProtocol.Trend.FLAT,
            PebbleProtocol.Trend.FORTY_FIVE_UP,
            PebbleProtocol.Trend.SINGLE_UP,
            PebbleProtocol.Trend.DOUBLE_UP,
            PebbleProtocol.Trend.TRIPLE_UP,
        )
        assertEquals(ordered.sorted(), ordered)
        assertEquals(9, PebbleProtocol.Trend.TRIPLE_UP)
    }

    @Test
    fun `message keys match the watchapp package json`() {
        // These numbers are frozen. Changing one without changing
        // watchapp/package.json produces a watch that silently shows nothing.
        assertEquals(0u, PebbleProtocol.KEY_BG_MGDL)
        assertEquals(1u, PebbleProtocol.KEY_TREND)
        assertEquals(2u, PebbleProtocol.KEY_DELTA_MGDL)
        assertEquals(3u, PebbleProtocol.KEY_BG_EPOCH)
        assertEquals(4u, PebbleProtocol.KEY_UNITS_MMOL)
        assertEquals(5u, PebbleProtocol.KEY_HIGH_MGDL)
        assertEquals(6u, PebbleProtocol.KEY_LOW_MGDL)
        assertEquals(16u, PebbleProtocol.KEY_REQUEST)
    }
}
