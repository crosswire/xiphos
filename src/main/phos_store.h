/*
 * Xiphos Bible Study Tool
 * phos_store.h - local state of the Phos-Nextcloud sync (sqlite)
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

#ifndef _PHOS_STORE_H
#define _PHOS_STORE_H

#include <glib.h>
#include <json-glib/json-glib.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct _PhosStore PhosStore;

/* the server's version of a record as this device last saw it */
typedef struct
{
	gint64 rev;
	gchar *hash;
	gboolean deleted;
	JsonNode *payload; /* NULL when deleted */
} PhosShadow;

/* a local change waiting to be pushed */
typedef struct
{
	gchar *change_id;
	gchar *type;
	gchar *key;
	gboolean is_delete;
	gint64 base_rev;
	gchar *hlc;
	JsonNode *payload; /* NULL for deletes */
} PhosChange;

PhosStore *phos_store_open(const gchar *path, GError **error);
void phos_store_close(PhosStore *s);
void phos_store_begin(PhosStore *s);
void phos_store_commit(PhosStore *s);

gchar *phos_store_get_meta(PhosStore *s, const gchar *k);
void phos_store_set_meta(PhosStore *s, const gchar *k, const gchar *v);
gint64 phos_store_get_meta_int(PhosStore *s, const gchar *k, gint64 dflt);
void phos_store_set_meta_int(PhosStore *s, const gchar *k, gint64 v);

gboolean phos_store_get_shadow(PhosStore *s, const gchar *type,
			       const gchar *key, PhosShadow *out);
void phos_store_put_shadow(PhosStore *s, const gchar *type,
			   const gchar *key, gint64 rev, gboolean deleted,
			   JsonNode *payload);
void phos_store_remove_shadow(PhosStore *s, const gchar *type,
			      const gchar *key);
void phos_shadow_clear(PhosShadow *sh);
/* keys of live (not deleted) shadow records of a type */
GList *phos_store_shadow_keys(PhosStore *s, const gchar *type);
gint phos_store_shadow_count(PhosStore *s, const gchar *type);
/* every live record of a type: list of PhosShadow* with ->payload,
 * the key in a hash table key -> PhosShadow* (owned by the table) */
GHashTable *phos_store_shadow_all(PhosStore *s, const gchar *type);
void phos_store_clear_all(PhosStore *s); /* forget everything (other server) */

void phos_store_outbox_put(PhosStore *s, const PhosChange *c);
GList *phos_store_outbox_list(PhosStore *s); /* of PhosChange*, oldest first */
gboolean phos_store_outbox_get(PhosStore *s, const gchar *type,
			       const gchar *key, PhosChange *out);
gboolean phos_store_outbox_has(PhosStore *s, const gchar *type,
			       const gchar *key);
void phos_store_outbox_remove(PhosStore *s, const gchar *change_id);
gint phos_store_outbox_count(PhosStore *s);
void phos_change_clear(PhosChange *c);
void phos_change_free(PhosChange *c);

/* records pulled but not representable here (e.g. a note for a module
 * that is not installed): detection must not take them for deleted */
void phos_store_set_ignored(PhosStore *s, const gchar *type,
			    const gchar *key, gboolean ignored);
gboolean phos_store_is_ignored(PhosStore *s, const gchar *type,
			       const gchar *key);

/* session file <-> workspace id */
gchar *phos_store_ws_id(PhosStore *s, const gchar *file);
gchar *phos_store_ws_file(PhosStore *s, const gchar *wsid);
void phos_store_ws_set(PhosStore *s, const gchar *file, const gchar *wsid);
void phos_store_ws_remove(PhosStore *s, const gchar *wsid);

#ifdef __cplusplus
}
#endif
#endif
