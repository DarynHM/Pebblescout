package com.pebblaps.companion

import org.junit.Assert.assertEquals
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config

/**
 * The two series share a bucketing routine but not their validation rules, and
 * the IOB encoding deliberately differs from the glucose one - 0 U is a real
 * reading, whereas 0 mg/dL is the gap marker. These are the cases where getting
 * that wrong would show up as a wrong-looking graph rather than a crash.
 */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [34])
class HistoryStoreTest {

    private val step = PebbleProtocol.HISTORY_STEP_MINUTES * 60L
    private val count = PebbleProtocol.HISTORY_BUCKETS

    /** Bucket-aligned, so a test never straddles a boundary by accident. */
    private val now = 1_754_000_000L / step * step

    private fun store() = HistoryStore(RuntimeEnvironment.getApplication())

    private fun decodeIob(b: Byte): Int? {
        val raw = b.toInt() and 0xFF
        return if (raw == 0) null else raw - PebbleProtocol.IOB_BYTE_OFFSET
    }

    @Test
    fun `iob buckets land oldest first on the same grid as glucose`() {
        val store = store()
        store.recordIob(now, 191)
        store.recordIob(now - 3 * step, 250)

        val buckets = store.toIobBuckets(now)
        assertEquals(count, buckets.size)
        // x100 in, tenths of a unit out.
        assertEquals(19, decodeIob(buckets[count - 1]))
        assertEquals(25, decodeIob(buckets[count - 4]))
        assertEquals(null, decodeIob(buckets[count - 2]))
    }

    @Test
    fun `zero IOB is a reading, not a gap`() {
        val store = store()
        store.recordIob(now, 0)

        // The whole point of the offset encoding: 0 U must survive the round
        // trip as 0, distinguishable from the empty bucket beside it.
        assertEquals(0, decodeIob(store.toIobBuckets(now)[count - 1]))
        assertEquals(null, decodeIob(store.toIobBuckets(now)[count - 2]))
    }

    @Test
    fun `negative IOB survives, as it does after a zero temp`() {
        val store = store()
        store.recordIob(now, -80)
        assertEquals(-8, decodeIob(store.toIobBuckets(now)[count - 1]))
    }

    @Test
    fun `latest value wins within a bucket`() {
        // AAPS fires three broadcasts per CGM sample carrying different IOB, and
        // they share one five-minute bucket. The newest is the true one.
        val store = store()
        store.recordIob(now - 60, 300)
        store.recordIob(now - 30, 280)
        store.recordIob(now, 260)
        assertEquals(26, decodeIob(store.toIobBuckets(now)[count - 1]))
    }

    @Test
    fun `readings older than the window drop out`() {
        val store = store()
        store.recordIob(now - (count + 5) * step, 500)
        store.recordIob(now, 100)

        val buckets = store.toIobBuckets(now)
        assertEquals(1, buckets.count { it.toInt() != 0 })
    }

    @Test
    fun `glucose and IOB series do not contaminate each other`() {
        val store = store()
        store.record(now, 112)
        store.recordIob(now, 191)

        assertEquals(112 / 2, store.toBuckets(now)[count - 1].toInt() and 0xFF)
        assertEquals(19, decodeIob(store.toIobBuckets(now)[count - 1]))
        assertEquals(1, store.load().size)
        assertEquals(1, store.loadIob().size)
    }
}
