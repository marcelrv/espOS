/*
 * SPDX-FileCopyrightText: 2026 Marcel Verpaalen
 * SPDX-License-Identifier: Apache-2.0
 *
 * Which navigation.datetime values the SignalK clock fallback may believe.
 * Pure C, host-tested; sk_time.c feeds it.
 *
 * Two kinds of value look like the time and are not:
 *
 *  - Our own. A device that publishes navigation.datetime (a bridge that
 *    decodes it from a bus) gets it back from the server, and after a restart
 *    that is whatever it last published, however long ago.
 *  - The server's cached one. A subscription opens with the last value the
 *    server holds for each source, and a source that has gone away (a GPS
 *    without a fix, a plotter switched off) left a value that can be hours
 *    or days old.
 *
 * A live source keeps sending; a cached value arrives once. So a value is
 * believed only when the same $source has already sent an earlier one on this
 * connection: it has moved on. Per source, because the initial state holds one
 * cached value per source, and two of those are different values without
 * either being live. The same value again proves nothing; one that goes
 * backwards becomes the new reference and is not taken either.
 *
 * The server lets one value per subscription period through for the whole
 * path, whichever source sent it, so sources take turns. A slot therefore
 * goes to a new source only by evicting the one seen longest ago, and there
 * are more slots than a boat has time sources.
 *
 * Everything here runs on the stream task: the callback, and the reset on
 * every connect and disconnect (a new connection replays the cache).
 */
#include <string.h>

#include "espos_sk_priv.h"

void espos_sk_time_gate_reset(espos_sk_time_gate_t *g, const char *own_label)
{
    memset(g, 0, sizeof(*g));
    if (own_label) {
        strncpy(g->own, own_label, sizeof(g->own) - 1);
    }
}

/* What this device publishes comes back as "<label>.XX": signalk-server's
 * getSourceId() for a source with a label and no talker, src or canName,
 * which is what sk_delta.c writes. The bare label covers a server that leaves
 * the suffix off. Nothing broader: "<label>.GP" is an NMEA provider that
 * happens to share the name. */
static bool is_own(const espos_sk_time_gate_t *g, const char *source)
{
    size_t n = strlen(g->own);
    return n > 0 && strncmp(source, g->own, n) == 0 && (strcmp(source + n, "") == 0 || strcmp(source + n, ".XX") == 0);
}

/* FNV-1a over the whole $source: no length limit, and two sources that only
 * differ past some prefix stay apart. */
static uint64_t key_of(const char *s)
{
    uint64_t h = 14695981039346656037ULL;
    for (; *s; s++) {
        h = (h ^ (uint8_t)*s) * 1099511628211ULL;
    }
    return h;
}

espos_sk_time_verdict_t espos_sk_time_gate_offer(espos_sk_time_gate_t *g, const char *source, int64_t ms)
{
    if (!source) {
        source = ""; /* no $source is one source too */
    }
    if (is_own(g, source)) {
        return ESPOS_SK_TIME_OWN;
    }
    if (ms <= 0) {
        return ESPOS_SK_TIME_WAIT;
    }
    uint64_t key = key_of(source);
    uint32_t now = ++g->tick;
    size_t victim = 0;
    for (size_t i = 0; i < ESPOS_SK_TIME_GATE_SOURCES; i++) {
        if (g->seen[i].last_ms > 0 && g->seen[i].key == key) {
            int64_t prev = g->seen[i].last_ms;
            g->seen[i].last_ms = ms;
            g->seen[i].tick = now;
            return ms > prev ? ESPOS_SK_TIME_TAKE : ESPOS_SK_TIME_WAIT;
        }
        if (g->seen[i].tick < g->seen[victim].tick) {
            victim = i; /* a free slot has tick 0 and wins */
        }
    }
    /* First value from this source: remember it, believe nothing yet. */
    g->seen[victim].key = key;
    g->seen[victim].last_ms = ms;
    g->seen[victim].tick = now;
    return ESPOS_SK_TIME_NEW;
}
