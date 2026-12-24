/*
 * Xiphos Bible Study Tool
 * phos_hlc.c - hybrid logical clock of the Phos-Nextcloud sync
 *
 * Copyright (C) 2026 Xiphos Developer Team
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU Library General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, see <https://www.gnu.org/licenses/>.
 */

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <string.h>
#include "main/phos_hlc.h"

static gint64 now_ms(void)
{
	return g_get_real_time() / 1000;
}

gboolean phos_hlc_parse(const gchar *s, gint64 *ms, guint *counter)
{
	int i;

	/* 13 digits, '-', 4 lowercase hex, '-', 16 hex */
	if (!s || strlen(s) != 35 || s[13] != '-' || s[18] != '-')
		return FALSE;
	for (i = 0; i < 13; i++)
		if (!g_ascii_isdigit(s[i]))
			return FALSE;
	for (i = 14; i < 18; i++)
		if (!g_ascii_isxdigit(s[i]))
			return FALSE;
	*ms = g_ascii_strtoll(s, NULL, 10);
	*counter = (guint)g_ascii_strtoull(s + 14, NULL, 16);
	return TRUE;
}

void phos_hlc_init(PhosHlc *h, const gchar *device, const gchar *saved)
{
	h->ms = 0;
	h->counter = 0;
	g_strlcpy(h->device, device, sizeof h->device);
	if (!phos_hlc_parse(saved, &h->ms, &h->counter)) {
		h->ms = 0;
		h->counter = 0;
	}
}

gchar *phos_hlc_format(const PhosHlc *h)
{
	return g_strdup_printf("%013" G_GINT64_FORMAT "-%04x-%s", h->ms,
			       h->counter & 0xffff, h->device);
}

static void carry(PhosHlc *h)
{
	if (h->counter > 0xffff) {
		h->ms++;
		h->counter = 0;
	}
}

gchar *phos_hlc_tick(PhosHlc *h)
{
	gint64 now = now_ms();

	if (now > h->ms) {
		h->ms = now;
		h->counter = 0;
	} else
		h->counter++;
	carry(h);
	return phos_hlc_format(h);
}

static void observe(PhosHlc *h, gint64 rms, guint rc)
{
	gint64 now = now_ms();
	gint64 ms = MAX(MAX(h->ms, rms), now);

	if (ms == h->ms && ms == rms)
		h->counter = MAX(h->counter, rc) + 1;
	else if (ms == h->ms)
		h->counter++;
	else if (ms == rms)
		h->counter = rc + 1;
	else
		h->counter = 0;
	h->ms = ms;
	carry(h);
}

void phos_hlc_observe(PhosHlc *h, const gchar *remote)
{
	gint64 ms;
	guint c;

	if (phos_hlc_parse(remote, &ms, &c))
		observe(h, ms, c);
}

void phos_hlc_observe_ms(PhosHlc *h, gint64 server_ms)
{
	observe(h, server_ms, 0);
}
