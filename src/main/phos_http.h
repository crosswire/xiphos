/*
 * Xiphos Bible Study Tool
 * phos_http.h - OCS client of the Phos-Nextcloud sync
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

#ifndef _PHOS_HTTP_H
#define _PHOS_HTTP_H

#include <glib.h>
#include <json-glib/json-glib.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PHOS_HTTP_ERROR (phos_http_error_quark())
GQuark phos_http_error_quark(void);

typedef enum {
	PHOS_HTTP_ERROR_NETWORK, /* no answer: retry later */
	PHOS_HTTP_ERROR_AUTH,    /* 401/403: wrong user or app password */
	PHOS_HTTP_ERROR_NOT_FOUND, /* 404: phos app missing, or no such item */
	PHOS_HTTP_ERROR_HTTP,    /* any other non-2xx status */
	PHOS_HTTP_ERROR_PARSE    /* answer is no OCS JSON */
} PhosHttpError;

typedef struct _PhosHttp PhosHttp;

/* server: "https://cloud.example.org" (scheme optional, path allowed) */
PhosHttp *phos_http_new(const gchar *server, const gchar *user,
			const gchar *password, guint timeout_s);
void phos_http_free(PhosHttp *h);

/* OCS call below /ocs/v2.php/apps/phos/api/v1; path starts with '/'
 * and may carry a query. body may be NULL. Returns a copy of ocs.data. */
JsonNode *phos_http_ocs(PhosHttp *h, const gchar *method, const gchar *path,
			JsonNode *body, GError **error);

/* "https://host[:port][/path]" without a trailing slash */
gchar *phos_http_normalize_server(const gchar *server);

#ifdef __cplusplus
}
#endif
#endif
