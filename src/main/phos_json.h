/*
 * Xiphos Bible Study Tool
 * phos_json.h - JSON helpers for the Phos-Nextcloud sync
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

#ifndef _PHOS_JSON_H
#define _PHOS_JSON_H

#include <glib.h>
#include <json-glib/json-glib.h>

#ifdef __cplusplus
extern "C" {
#endif

/* compact JSON with object keys sorted recursively (protocol §5) */
gchar *phos_json_canonical(JsonNode *node);
/* md5 (hex) of the canonical form; NULL node hashes as "null" */
gchar *phos_json_hash(JsonNode *node);
JsonNode *phos_json_parse(const gchar *text, gssize len, GError **error);

const gchar *phos_obj_str(JsonObject *o, const gchar *name);
gint64 phos_obj_int(JsonObject *o, const gchar *name, gint64 dflt);
gboolean phos_obj_bool(JsonObject *o, const gchar *name, gboolean dflt);
/* the object member `name`, NULL when absent or not an object */
JsonObject *phos_obj_obj(JsonObject *o, const gchar *name);
JsonArray *phos_obj_array(JsonObject *o, const gchar *name);

/* md5(namespace NUL value) with UUID v4 bits, as 32 lowercase hex
 * digits -- the way every Phos client derives ids (PhosIds) */
gchar *phos_derived_uuid_hex(const gchar *ns, const gchar *value);

/* random ids */
gchar *phos_uuid(void);       /* with dashes, for changeIds */
gchar *phos_device_id(void);  /* 16 hex */

/* note text as the Phos clients show and merge it (Markdown-ish) */
gchar *phos_html_to_text(const gchar *html);
/* minimal HTML for a plain text note */
gchar *phos_text_to_html(const gchar *text);

#ifdef __cplusplus
}
#endif
#endif
