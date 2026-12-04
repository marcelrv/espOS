/*
 * SPDX-FileCopyrightText: 2026 Marcel Verpaalen
 * SPDX-License-Identifier: Apache-2.0
 *
 * The SignalK clock fallback believes navigation.datetime only when it is not
 * this device's own and its source has moved on from an earlier value on the
 * same connection (sk_time_gate.c, issue #375).
 */
#include <stdio.h>
#include <string.h>

#include "unity.h"
#include "espos_sk_priv.h"

#define T0 1796240536000LL /* 2026-12-02T19:42:16Z */
#define MIN 60000LL

static espos_sk_time_gate_t g;

static void fresh(void)
{
    espos_sk_time_gate_reset(&g, "seatalk-bridge");
}

static espos_sk_time_verdict_t offer(const char *src, int64_t ms)
{
    return espos_sk_time_gate_offer(&g, src, ms);
}

TEST_CASE("the first value is only the reference", "[sk_time]")
{
    fresh();
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_NEW, offer("gps.GP", T0));
}

TEST_CASE("a value that moved on from its source's first sets the clock", "[sk_time]")
{
    fresh();
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_NEW, offer("gps.GP", T0));
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_TAKE, offer("gps.GP", T0 + 1000));
    /* and a live source keeps doing so */
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_TAKE, offer("gps.GP", T0 + 2000));
}

TEST_CASE("the device's own value is never taken", "[sk_time]")
{
    fresh();
    /* signalk-server gives a label-only source "<label>.XX" */
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_OWN, offer("seatalk-bridge.XX", T0));
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_OWN, offer("seatalk-bridge.XX", T0 + 1000));
    /* a server that leaves the suffix off */
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_OWN, offer("seatalk-bridge", T0 + 2000));
}

TEST_CASE("a provider that shares our name is not us", "[sk_time]")
{
    espos_sk_time_gate_reset(&g, "gps");
    /* an NMEA 0183 provider with id "gps" and talker GP */
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_NEW, offer("gps.GP", T0));
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_TAKE, offer("gps.GP", T0 + 1000));
}

TEST_CASE("a label that only starts like ours is someone else's", "[sk_time]")
{
    fresh();
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_NEW, offer("seatalk-bridge2.XX", T0));
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_TAKE, offer("seatalk-bridge2.XX", T0 + 1000));
}

TEST_CASE("our own value does not count as a reference for another source", "[sk_time]")
{
    fresh();
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_OWN, offer("seatalk-bridge.XX", T0));
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_NEW, offer("gps.GP", T0 + 1000));
}

TEST_CASE("the same value twice proves nothing", "[sk_time]")
{
    fresh();
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_NEW, offer("gps.GP", T0));
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_WAIT, offer("gps.GP", T0));
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_TAKE, offer("gps.GP", T0 + 1000));
}

TEST_CASE("a value that goes backwards becomes the new reference", "[sk_time]")
{
    fresh();
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_NEW, offer("gps.GP", T0));
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_WAIT, offer("gps.GP", T0 - 3600000));
    /* moving on from the earlier value, still behind the first: taken */
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_TAKE, offer("gps.GP", T0 - 3599000));
}

TEST_CASE("two sources' cached values do not pass for a moving one", "[sk_time]")
{
    fresh();
    /* the initial state: one stale value per source, the later one second */
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_NEW, offer("plotter.II", T0 - 86400000));
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_NEW, offer("gps.GP", T0));
}

TEST_CASE("interleaved sources are followed one by one", "[sk_time]")
{
    fresh();
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_NEW, offer("plotter.II", T0 - 86400000));
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_NEW, offer("gps.GP", T0));
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_WAIT, offer("plotter.II", T0 - 86400000));
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_TAKE, offer("gps.GP", T0 + 1000));
}

TEST_CASE("five live sources taking turns: the second round sets the clock", "[sk_time]")
{
    /* The server lets one value per period through for the whole path, so
     * the sources of an N2K network arrive in turn. */
    static const char *const src[] = { "n2k.1", "n2k.2", "n2k.3", "n2k.4", "n2k.5" };
    fresh();
    for (int i = 0; i < 5; i++) {
        TEST_ASSERT_EQUAL(ESPOS_SK_TIME_NEW, offer(src[i], T0 + i * MIN));
    }
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_TAKE, offer(src[0], T0 + 5 * MIN));
}

TEST_CASE("a new source evicts the one seen longest ago", "[sk_time]")
{
    char src[16];
    fresh();
    for (int i = 0; i < ESPOS_SK_TIME_GATE_SOURCES; i++) {
        snprintf(src, sizeof(src), "s%d", i);
        TEST_ASSERT_EQUAL(ESPOS_SK_TIME_NEW, offer(src, T0));
    }
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_WAIT, offer("s0", T0)); /* s0 seen again: s1 is now the oldest */
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_NEW, offer("extra", T0));
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_TAKE, offer("s0", T0 + 1000)); /* kept */
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_NEW, offer("s1", T0 + 1000));  /* forgotten */
}

TEST_CASE("long $source names that differ only at the end stay apart", "[sk_time]")
{
    char a[160], b[160];
    memset(a, 'x', sizeof(a) - 1);
    a[sizeof(a) - 1] = '\0';
    memcpy(b, a, sizeof(b));
    a[sizeof(a) - 2] = 'a';
    b[sizeof(b) - 2] = 'b';
    fresh();
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_NEW, offer(a, T0 - 86400000));
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_NEW, offer(b, T0));
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_TAKE, offer(b, T0 + 1000));
}

TEST_CASE("updates without a $source are one source", "[sk_time]")
{
    fresh();
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_NEW, offer(NULL, T0));
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_TAKE, offer(NULL, T0 + 1000));
}

TEST_CASE("a reconnect starts over", "[sk_time]")
{
    fresh();
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_NEW, offer("gps.GP", T0));
    espos_sk_time_gate_reset(&g, "seatalk-bridge");
    /* the new connection's cached value is a reference again, not a move */
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_NEW, offer("gps.GP", T0 + 1000));
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_TAKE, offer("gps.GP", T0 + 2000));
}

TEST_CASE("a new label is recognised as ours after a reset", "[sk_time]")
{
    fresh();
    espos_sk_time_gate_reset(&g, "renamed");
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_OWN, offer("renamed.XX", T0));
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_NEW, offer("seatalk-bridge.XX", T0));
}

TEST_CASE("no own label: nothing is taken for ours", "[sk_time]")
{
    espos_sk_time_gate_reset(&g, NULL);
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_NEW, offer("", T0));
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_TAKE, offer("", T0 + 1000));
}
