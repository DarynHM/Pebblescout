package com.pebblaps.companion

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/**
 * The JSON here mirrors DetermineBasalResult.json(), which serialises the RT
 * result including predBGs. Those arrays are mg/dL on a 5-minute grid starting
 * at the APS run time.
 *
 * Runs under Robolectric for real org.json and android.util.Log; the stubbed
 * android.jar throws on both.
 */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [34])
class PredictionParserTest {

    private val sample = """
        {
          "temp": "absolute",
          "rate": 0.85,
          "predBGs": {
            "IOB": [120, 115, 108, 100, 92, 85],
            "ZT":  [120, 118, 117, 116, 116, 116],
            "UAM": [120, 126, 134, 145, 158, 170],
            "COB": [120, 124, 130, 138, 147, 155]
          }
        }
    """.trimIndent()

    @Test
    fun `extracts IOB and UAM curves`() {
        val p = PredictionParser.parse(sample, runEpochSeconds = 1_000_000)
        assertEquals(listOf(120, 115, 108, 100, 92, 85), p.iob)
        assertEquals(listOf(120, 126, 134, 145, 158, 170), p.uam)
        assertEquals(1_000_000L, p.startEpochSeconds)
    }

    @Test
    fun `tolerates every way the extra can be absent or malformed`() {
        assertTrue(PredictionParser.parse(null, 1_000_000).isEmpty)
        assertTrue(PredictionParser.parse("", 1_000_000).isEmpty)
        // TizenPlugin does `json().toString()`, which yields "null" when the
        // loop has not run rather than omitting the extra.
        assertTrue(PredictionParser.parse("null", 1_000_000).isEmpty)
        assertTrue(PredictionParser.parse("not json at all", 1_000_000).isEmpty)
        assertTrue(PredictionParser.parse("""{"rate":0.5}""", 1_000_000).isEmpty)
        // No run time means the points cannot be placed on a time axis.
        assertTrue(PredictionParser.parse(sample, 0).isEmpty)
    }

    @Test
    fun `drops leading points that are already in the past`() {
        // Predictions start at the APS run time, which is typically a few
        // minutes ago; those points must not be drawn ahead of now.
        // Bucket-aligned start (divisible by 300) so the indices are exact.
        val start = 1_800_000L
        val now = start + 10 * 60          // ran 10 min = 2 buckets ago
        val values = listOf(100, 110, 120, 130, 140, 150, 160)

        val buckets = PredictionParser.toFutureBuckets(values, start, now)

        // First future bucket is 15 min after start, i.e. index 3 = 130.
        assertEquals(PebbleProtocol.encodeHistoryByte(130), buckets[0])
        assertEquals(PebbleProtocol.encodeHistoryByte(140), buckets[1])
        assertEquals(PebbleProtocol.encodeHistoryByte(150), buckets[2])
        assertEquals(PebbleProtocol.encodeHistoryByte(160), buckets[3])
        // Beyond the supplied data, stays "no data" rather than repeating.
        assertEquals(0.toByte(), buckets[4])
    }

    @Test
    fun `future buckets are the width the watch expects`() {
        val buckets = PredictionParser.toFutureBuckets(
            List(40) { 100 }, 1_000_000, 1_000_000)
        assertEquals(PebbleProtocol.FUTURE_BUCKETS, buckets.size)
    }

    @Test
    fun `empty input yields an all-zero window`() {
        val buckets = PredictionParser.toFutureBuckets(emptyList(), 1_000_000, 1_000_000)
        assertEquals(PebbleProtocol.FUTURE_BUCKETS, buckets.size)
        assertTrue(buckets.all { it.toInt() == 0 })
    }

    @Test
    fun `history encoding round-trips within its 2 mgdl resolution`() {
        // The watch reads these as uint8_t and multiplies by 2. Kotlin's Byte is
        // signed, so anything above 127 mg/dL x2 reads negative on this side -
        // the `and 0xFF` is what the C side does implicitly, and forgetting it
        // is the easy way to misread this encoding.
        for (mgdl in listOf(40, 72, 112, 180, 243, 400)) {
            val decoded = (PebbleProtocol.encodeHistoryByte(mgdl).toInt() and 0xFF) * 2
            assertTrue("$mgdl decoded to $decoded", kotlin.math.abs(decoded - mgdl) <= 2)
        }
        assertEquals(0.toByte(), PebbleProtocol.encodeHistoryByte(null))
        assertEquals(0.toByte(), PebbleProtocol.encodeHistoryByte(0))
    }
}
