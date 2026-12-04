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

/* What this device publishes carries its label: "$source" is the label, or
 * "label.<src>" from a server that adds the source's own address to it. */
static bool is_own(const espos_sk_time_gate_t *g, const char *source)
{
    size_t n = strlen(g->own);
    return n > 0 && strncmp(source, g->own, n) == 0 && (source[n] == '\0' || source[n] == '.');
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
    for (size_t i = 0; i < ESPOS_SK_TIME_GATE_SOURCES; i++) {
        if (g->seen[i].last_ms > 0 && strncmp(g->seen[i].src, source, sizeof(g->seen[i].src) - 1) == 0) {
            int64_t prev = g->seen[i].last_ms;
            g->seen[i].last_ms = ms;
            return ms > prev ? ESPOS_SK_TIME_TAKE : ESPOS_SK_TIME_WAIT;
        }
    }
    /* First value from this source: remember it, believe nothing yet. With
     * every slot taken, the oldest-claimed one starts over. */
    size_t i = g->next;
    g->next = (uint8_t)((i + 1) % ESPOS_SK_TIME_GATE_SOURCES);
    strncpy(g->seen[i].src, source, sizeof(g->seen[i].src) - 1);
    g->seen[i].src[sizeof(g->seen[i].src) - 1] = '\0';
    g->seen[i].last_ms = ms;
    return ESPOS_SK_TIME_WAIT;
}
