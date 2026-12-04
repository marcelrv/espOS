/*
 * SPDX-FileCopyrightText: 2026 Marcel Verpaalen
 * SPDX-License-Identifier: Apache-2.0
 *
 * The SignalK clock fallback believes navigation.datetime only when it is not
 * this device's own and its source has moved on from an earlier value on the
 * same connection (sk_time_gate.c, issue #375).
 */
#include "unity.h"
#include "espos_sk_priv.h"

#define T0 1796240536000LL /* 2026-12-02T19:42:16Z */

static espos_sk_time_gate_t g;

static void fresh(void)
{
    espos_sk_time_gate_reset(&g, "seatalk-bridge");
}

TEST_CASE("the first value is only the reference", "[sk_time]")
{
    fresh();
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_WAIT, espos_sk_time_gate_offer(&g, "gps.GP", T0));
}

TEST_CASE("a value that moved on from its source's first sets the clock", "[sk_time]")
{
    fresh();
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_WAIT, espos_sk_time_gate_offer(&g, "gps.GP", T0));
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_TAKE, espos_sk_time_gate_offer(&g, "gps.GP", T0 + 1000));
    /* and a live source keeps doing so */
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_TAKE, espos_sk_time_gate_offer(&g, "gps.GP", T0 + 2000));
}

TEST_CASE("the device's own value is never taken", "[sk_time]")
{
    fresh();
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_OWN, espos_sk_time_gate_offer(&g, "seatalk-bridge", T0));
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_OWN, espos_sk_time_gate_offer(&g, "seatalk-bridge", T0 + 1000));
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_OWN, espos_sk_time_gate_offer(&g, "seatalk-bridge.XX", T0 + 2000));
}

TEST_CASE("a label that only starts like ours is someone else's", "[sk_time]")
{
    fresh();
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_WAIT, espos_sk_time_gate_offer(&g, "seatalk-bridge2", T0));
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_TAKE, espos_sk_time_gate_offer(&g, "seatalk-bridge2", T0 + 1000));
}

TEST_CASE("our own value does not count as a reference for another source", "[sk_time]")
{
    fresh();
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_OWN, espos_sk_time_gate_offer(&g, "seatalk-bridge", T0));
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_WAIT, espos_sk_time_gate_offer(&g, "gps.GP", T0 + 1000));
}

TEST_CASE("the same value twice proves nothing", "[sk_time]")
{
    fresh();
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_WAIT, espos_sk_time_gate_offer(&g, "gps.GP", T0));
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_WAIT, espos_sk_time_gate_offer(&g, "gps.GP", T0));
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_TAKE, espos_sk_time_gate_offer(&g, "gps.GP", T0 + 1000));
}

TEST_CASE("a value that goes backwards becomes the new reference", "[sk_time]")
{
    fresh();
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_WAIT, espos_sk_time_gate_offer(&g, "gps.GP", T0));
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_WAIT, espos_sk_time_gate_offer(&g, "gps.GP", T0 - 3600000));
    /* moving on from the earlier value, still behind the first: taken */
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_TAKE, espos_sk_time_gate_offer(&g, "gps.GP", T0 - 3599000));
}

TEST_CASE("two sources' cached values do not pass for a moving one", "[sk_time]")
{
    fresh();
    /* the initial state: one stale value per source, the later one second */
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_WAIT, espos_sk_time_gate_offer(&g, "plotter.II", T0 - 86400000));
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_WAIT, espos_sk_time_gate_offer(&g, "gps.GP", T0));
}

TEST_CASE("interleaved sources are followed one by one", "[sk_time]")
{
    fresh();
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_WAIT, espos_sk_time_gate_offer(&g, "plotter.II", T0 - 86400000));
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_WAIT, espos_sk_time_gate_offer(&g, "gps.GP", T0));
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_WAIT, espos_sk_time_gate_offer(&g, "plotter.II", T0 - 86400000));
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_TAKE, espos_sk_time_gate_offer(&g, "gps.GP", T0 + 1000));
}

TEST_CASE("updates without a $source are one source", "[sk_time]")
{
    fresh();
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_WAIT, espos_sk_time_gate_offer(&g, NULL, T0));
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_TAKE, espos_sk_time_gate_offer(&g, NULL, T0 + 1000));
}

TEST_CASE("a reconnect starts over", "[sk_time]")
{
    fresh();
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_WAIT, espos_sk_time_gate_offer(&g, "gps.GP", T0));
    espos_sk_time_gate_reset(&g, "seatalk-bridge");
    /* the new connection's cached value is a reference again, not a move */
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_WAIT, espos_sk_time_gate_offer(&g, "gps.GP", T0 + 1000));
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_TAKE, espos_sk_time_gate_offer(&g, "gps.GP", T0 + 2000));
}

TEST_CASE("more sources than slots: the oldest one starts over", "[sk_time]")
{
    fresh();
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_WAIT, espos_sk_time_gate_offer(&g, "a", T0));
    for (int i = 1; i < ESPOS_SK_TIME_GATE_SOURCES; i++) {
        char src[8] = { (char)('a' + i), '\0' };
        TEST_ASSERT_EQUAL(ESPOS_SK_TIME_WAIT, espos_sk_time_gate_offer(&g, src, T0));
    }
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_WAIT, espos_sk_time_gate_offer(&g, "z", T0));
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_WAIT, espos_sk_time_gate_offer(&g, "a", T0 + 1000)); /* forgotten */
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_TAKE, espos_sk_time_gate_offer(&g, "z", T0 + 1000));
}

TEST_CASE("no own label: nothing is taken for ours", "[sk_time]")
{
    espos_sk_time_gate_reset(&g, NULL);
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_WAIT, espos_sk_time_gate_offer(&g, "", T0));
    TEST_ASSERT_EQUAL(ESPOS_SK_TIME_TAKE, espos_sk_time_gate_offer(&g, "", T0 + 1000));
}
