/*
 * Xiphos Bible Study Tool
 * phos_hlc.h - hybrid logical clock of the Phos-Nextcloud sync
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

#ifndef _PHOS_HLC_H
#define _PHOS_HLC_H

#include <glib.h>

#ifdef __cplusplus
extern "C" {
#endif

/* "<ms:13 digits>-<counter:4 hex>-<device:16 hex>" (protocol §3);
 * plain string comparison orders two HLCs */
typedef struct
{
	gint64 ms;
	guint counter;
	gchar device[17];
} PhosHlc;

void phos_hlc_init(PhosHlc *h, const gchar *device, const gchar *saved);
gboolean phos_hlc_parse(const gchar *s, gint64 *ms, guint *counter);
gchar *phos_hlc_format(const PhosHlc *h);
/* next HLC for a local edit */
gchar *phos_hlc_tick(PhosHlc *h);
/* receive rule: everything seen sorts before later local edits */
void phos_hlc_observe(PhosHlc *h, const gchar *remote);
/* seed from the server's clock (GET /status serverTime) */
void phos_hlc_observe_ms(PhosHlc *h, gint64 server_ms);

#ifdef __cplusplus
}
#endif
#endif
