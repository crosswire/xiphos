/*
 * Xiphos Bible Study Tool
 * phos_sync.h - sync with a Nextcloud running the Phos app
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

#ifndef _PHOS_SYNC_H
#define _PHOS_SYNC_H

#include <glib.h>
#include <json-glib/json-glib.h>
#include "main/phos_store.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Protocol: ../Phos-Nextcloud/docs/protocol.md (Phos sync protocol v2).
 * The server merges; this device keeps a shadow of every record it saw,
 * finds its own changes by comparing local items against that shadow,
 * pushes them with the rev they were based on, then pulls everything
 * newer than its cursor.
 *
 * Local items are reached through adapters, one per record type. Only
 * the main thread touches adapters and the store; the worker thread
 * only talks HTTP.
 */

typedef enum {
	PHOS_APPLY_DONE,   /* the record is now reflected locally */
	PHOS_APPLY_IGNORED /* cannot be represented here; keep it alone */
} PhosApply;

typedef struct _PhosAdapter PhosAdapter;
struct _PhosAdapter
{
	const gchar *type;
	/* local items: key -> JsonNode* (object with only the fields this
	 * device writes). NULL function: the type is only pulled. */
	GHashTable *(*snapshot)(PhosAdapter *a);
	/* the payload to send: this device's fields over the server copy
	 * (server may be NULL). Default: phos_overlay_owned with owned. */
	JsonNode *(*overlay)(PhosAdapter *a, JsonNode *server, JsonNode *mine);
	/* set timestamps on a payload about to be sent */
	void (*stamp)(PhosAdapter *a, JsonObject *payload, JsonObject *server);
	/* bring a server record here; payload NULL = deleted. old is the
	 * shadow payload before this record (NULL if none). */
	PhosApply (*apply)(PhosAdapter *a, const gchar *key, JsonNode *payload,
			   JsonNode *old);
	/* after a run in which something was applied */
	void (*finish)(PhosAdapter *a);
	const gchar *const *owned; /* for the default overlay */
	gint order;                /* apply order (labels before bookmarks) */
	gboolean touched;
	/* whether a key is this device's to delete when it is no longer in
	 * the snapshot (NULL: every key of the type) */
	gboolean (*owns)(PhosAdapter *a, const gchar *key);
};

/* keep the server's fields, replace those this device owns by mine
 * (an owned field missing in mine is removed) */
JsonNode *phos_overlay_owned(JsonNode *server, JsonNode *mine,
			     const gchar *const *owned);

typedef enum {
	PHOS_SYNC_FULL,     /* detect, push, pull */
	PHOS_SYNC_PUSH_ONLY /* detect and push (at exit) */
} PhosSyncMode;

typedef struct
{
	gboolean ok;
	gchar *error;          /* readable message when !ok */
	gboolean auth_failed;  /* wrong user / app password */
	gint pushed, pulled, conflicts, outbox_left;
	/* deletes held back by the mass-delete guard: type -> count */
	GHashTable *held_deletes;
} PhosSyncResult;

typedef void (*PhosSyncDone)(PhosSyncResult *result, gpointer user_data);

/* settings (in settings.xml, section "phos") */
gboolean phos_sync_configured(void);
gchar *phos_sync_get_setting(const gchar *item, const gchar *dflt);
void phos_sync_set_setting(const gchar *item, const gchar *value);

/* register an adapter (the registry owns nothing; adapters are static) */
void phos_sync_register(PhosAdapter *a);
PhosStore *phos_sync_store(void);
const gchar *phos_sync_device_id(void);

/* start a run in the background; done is called on the main thread.
 * Returns FALSE when a run is already going. allow_mass_delete sends
 * deletes the guard held back before. */
gboolean phos_sync_start(PhosSyncMode mode, gboolean allow_mass_delete,
			 PhosSyncDone done, gpointer user_data);
gboolean phos_sync_running(void);
/* the same, blocking (at exit; network timeout timeout_s) */
PhosSyncResult *phos_sync_run_blocking(PhosSyncMode mode, guint timeout_s);
void phos_sync_result_free(PhosSyncResult *r);

/* open conflicts (GET /conflicts) as last seen */
JsonNode *phos_sync_last_conflicts(void);

/* before the program ends */
void phos_sync_shutdown(void);

#ifdef __cplusplus
}
#endif
#endif
