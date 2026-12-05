/*
 * Xiphos Bible Study Tool
 * phos_sync.c - sync with a Nextcloud running the Phos app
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

/*
 * One run (protocol §8):
 *   main thread:  detect   local items vs. shadow -> outbox
 *   worker:       status, device, push outbox, pull /changes, conflicts
 *   main thread:  apply    push results and pulled records -> local items
 */

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <stdlib.h>
#include <string.h>
#include <glib/gi18n.h>
#include <gio/gio.h>

#include "main/phos_sync.h"
#include "main/phos_credentials.h"
#include "main/phos_hlc.h"
#include "main/phos_http.h"
#include "main/phos_json.h"
#include "main/phos_store.h"
#include "main/settings.h"
#include "main/xml.h"

#define PUSH_BATCH 500
#define PULL_LIMIT 500
/* the mass-delete guard (as the mobile and AndBible clients) */
#define MASS_DELETE_MIN 10

static GList *adapters = NULL;
static PhosStore *store = NULL;
static gchar *device_id = NULL;
static PhosHlc hlc;
static gboolean running = FALSE;
static JsonNode *last_conflicts = NULL;

/* ---------------- settings ---------------- */

gchar *phos_sync_get_setting(const gchar *item, const gchar *dflt)
{
	gchar *v = xml_get_value("phos", item);

	if (!v)
		return dflt ? g_strdup(dflt) : NULL;
	return v;
}

void phos_sync_set_setting(const gchar *item, const gchar *value)
{
	if (!xml_settings_section_exists("phos"))
		xml_add_new_section_to_settings_doc("phos");
	xml_set_or_create_value("phos", item, value ? value : "");
}

static gboolean setting_on(const gchar *item, gboolean dflt)
{
	gchar *v = phos_sync_get_setting(item, dflt ? "1" : "0");
	gboolean on = v && atoi(v) != 0;

	g_free(v);
	return on;
}

gboolean phos_sync_configured(void)
{
	gchar *server = phos_sync_get_setting("server", "");
	gchar *user = phos_sync_get_setting("user", "");
	gboolean ok = setting_on("enabled", FALSE) && *server && *user;

	g_free(server);
	g_free(user);
	return ok;
}

/* ---------------- registry and state ---------------- */

static gint by_order(gconstpointer a, gconstpointer b)
{
	return ((const PhosAdapter *)a)->order -
	       ((const PhosAdapter *)b)->order;
}

void phos_sync_register(PhosAdapter *a)
{
	if (!g_list_find(adapters, a))
		adapters = g_list_insert_sorted(adapters, a, by_order);
}

static PhosAdapter *adapter_for(const gchar *type)
{
	GList *l;

	for (l = adapters; l; l = l->next)
		if (g_str_equal(((PhosAdapter *)l->data)->type, type))
			return l->data;
	return NULL;
}

/* opens the state of the configured account; another server or user
 * starts from scratch (the shadow would describe someone else's data) */
static gboolean open_store(GError **error)
{
	gchar *server, *user, *account, *saved, *h;

	if (!store) {
		gchar *path = g_build_filename(settings.gSwordDir,
					       "phos-sync.db", NULL);

		store = phos_store_open(path, error);
		g_free(path);
		if (!store)
			return FALSE;
		device_id = phos_store_get_meta(store, "device");
		if (!device_id || strlen(device_id) != 16) {
			g_free(device_id);
			device_id = phos_device_id();
			phos_store_set_meta(store, "device", device_id);
		}
		h = phos_store_get_meta(store, "hlc");
		phos_hlc_init(&hlc, device_id, h);
		g_free(h);
	}
	server = phos_sync_get_setting("server", "");
	user = phos_sync_get_setting("user", "");
	h = phos_http_normalize_server(server);
	account = g_strdup_printf("%s|%s", h, user);
	saved = phos_store_get_meta(store, "account");
	if (saved && !g_str_equal(saved, account))
		phos_store_clear_all(store);
	if (!saved || !g_str_equal(saved, account))
		phos_store_set_meta(store, "account", account);
	g_free(h);
	g_free(server);
	g_free(user);
	g_free(account);
	g_free(saved);
	return TRUE;
}

PhosStore *phos_sync_store(void)
{
	if (!store)
		open_store(NULL);
	return store;
}

const gchar *phos_sync_device_id(void)
{
	if (!store)
		open_store(NULL);
	return device_id;
}

static void save_hlc(void)
{
	gchar *h = phos_hlc_format(&hlc);

	phos_store_set_meta(store, "hlc", h);
	g_free(h);
}

void phos_sync_result_free(PhosSyncResult *r)
{
	if (!r)
		return;
	g_free(r->error);
	if (r->held_deletes)
		g_hash_table_unref(r->held_deletes);
	g_free(r);
}

JsonNode *phos_sync_last_conflicts(void)
{
	return last_conflicts;
}

/* ---------------- overlay ---------------- */

static gboolean is_owned(const gchar *const *owned, const gchar *name)
{
	for (; owned && *owned; owned++)
		if (g_str_equal(*owned, name))
			return TRUE;
	return FALSE;
}

JsonNode *phos_overlay_owned(JsonNode *server, JsonNode *mine,
			     const gchar *const *owned)
{
	JsonObject *out = json_object_new();
	JsonNode *node;
	GList *names, *l;

	if (server && JSON_NODE_HOLDS_OBJECT(server)) {
		JsonObject *so = json_node_get_object(server);

		names = json_object_get_members(so);
		for (l = names; l; l = l->next)
			if (!is_owned(owned, l->data))
				json_object_set_member(
				    out, l->data,
				    json_node_copy(json_object_get_member(so,
									  l->data)));
		g_list_free(names);
	}
	if (mine && JSON_NODE_HOLDS_OBJECT(mine)) {
		JsonObject *mo = json_node_get_object(mine);

		names = json_object_get_members(mo);
		for (l = names; l; l = l->next)
			json_object_set_member(
			    out, l->data,
			    json_node_copy(json_object_get_member(mo, l->data)));
		g_list_free(names);
	}
	node = json_node_new(JSON_NODE_OBJECT);
	json_node_take_object(node, out);
	return node;
}

static JsonNode *overlay(PhosAdapter *a, JsonNode *server, JsonNode *mine)
{
	if (a->overlay)
		return a->overlay(a, server, mine);
	return phos_overlay_owned(server, mine, a->owned);
}

/* ---------------- detect ---------------- */

static void enqueue(const gchar *type, const gchar *key, gboolean del,
		    gint64 base_rev, JsonNode *payload)
{
	PhosChange c = {0};

	c.change_id = phos_uuid();
	c.type = g_strdup(type);
	c.key = g_strdup(key);
	c.is_delete = del;
	c.base_rev = base_rev;
	c.hlc = phos_hlc_tick(&hlc);
	c.payload = payload ? json_node_ref(payload) : NULL;
	phos_store_outbox_put(store, &c);
	phos_change_clear(&c);
}

static void copy_member(JsonObject *to, JsonObject *from, const gchar *name)
{
	if (from && json_object_has_member(from, name))
		json_object_set_member(to, name,
				       json_node_copy(json_object_get_member(from,
									     name)));
}

/* the rev a new change is based on: also a tombstone's */
static gint64 base_rev_of(const gchar *type, const gchar *key)
{
	PhosShadow sh = {0};
	gint64 rev = 0;

	if (phos_store_get_shadow(store, type, key, &sh)) {
		rev = sh.rev;
		phos_shadow_clear(&sh);
	}
	return rev;
}

static void detect_type(PhosAdapter *a, gboolean allow_mass_delete,
			PhosSyncResult *res)
{
	GHashTable *snap = a->snapshot(a);
	GHashTable *shadows = phos_store_shadow_all(store, a->type);
	GHashTableIter it;
	gpointer k, v;
	GPtrArray *deletes = g_ptr_array_new();
	guint i;

	g_hash_table_iter_init(&it, snap);
	while (g_hash_table_iter_next(&it, &k, &v)) {
		const gchar *key = k;
		PhosShadow *sh = g_hash_table_lookup(shadows, key);
		JsonNode *server = sh ? sh->payload : NULL;
		JsonNode *out = overlay(a, server, v);
		gchar *hash = phos_json_hash(out);
		PhosChange pending = {0};
		gboolean has_pending =
		    phos_store_outbox_get(store, a->type, key, &pending);

		phos_store_set_ignored(store, a->type, key, FALSE);
		if (has_pending && !pending.is_delete && pending.payload) {
			/* queued already: unchanged if equal but for the
			 * timestamps that change set */
			gchar *ph = phos_json_hash(pending.payload);
			JsonObject *po = json_node_get_object(pending.payload);
			JsonObject *oo = json_node_get_object(out);

			copy_member(oo, po, "created");
			copy_member(oo, po, "modified");
			g_free(hash);
			hash = phos_json_hash(out);
			if (g_str_equal(hash, ph)) {
				g_free(ph);
				goto next;
			}
			g_free(ph);
		} else if (!has_pending && sh && g_str_equal(hash, sh->hash))
			goto next;
		if (a->stamp)
			a->stamp(a, json_node_get_object(out),
				 server ? json_node_get_object(server) : NULL);
		enqueue(a->type, key, FALSE,
			sh ? sh->rev : base_rev_of(a->type, key), out);
	next:
		if (has_pending)
			phos_change_clear(&pending);
		g_free(hash);
		json_node_unref(out);
	}

	g_hash_table_iter_init(&it, shadows);
	while (g_hash_table_iter_next(&it, &k, &v))
		if (!g_hash_table_contains(snap, k) &&
		    (!a->owns || a->owns(a, k)) &&
		    !phos_store_is_ignored(store, a->type, k))
			g_ptr_array_add(deletes, k);

	if (!allow_mass_delete && deletes->len > MASS_DELETE_MIN &&
	    deletes->len * 3 > g_hash_table_size(shadows)) {
		/* hold back: the user confirms first */
		if (!res->held_deletes)
			res->held_deletes = g_hash_table_new_full(
			    g_str_hash, g_str_equal, g_free, NULL);
		g_hash_table_insert(res->held_deletes, g_strdup(a->type),
				    GUINT_TO_POINTER(deletes->len));
	} else
		for (i = 0; i < deletes->len; i++) {
			const gchar *key = g_ptr_array_index(deletes, i);
			PhosChange pending = {0};

			if (phos_store_outbox_get(store, a->type, key,
						  &pending)) {
				gboolean del = pending.is_delete;

				phos_change_clear(&pending);
				if (del)
					continue;
			}
			enqueue(a->type, key, TRUE,
				((PhosShadow *)g_hash_table_lookup(shadows, key))
				    ->rev,
				NULL);
		}

	g_ptr_array_free(deletes, TRUE);
	g_hash_table_unref(shadows);
	g_hash_table_unref(snap);
}

static void detect(gboolean allow_mass_delete, PhosSyncResult *res)
{
	GList *l;

	phos_store_begin(store);
	for (l = adapters; l; l = l->next) {
		PhosAdapter *a = l->data;

		if (a->snapshot)
			detect_type(a, allow_mass_delete, res);
	}
	save_hlc();
	phos_store_commit(store);
}

/* ---------------- network (worker thread) ---------------- */

typedef struct
{
	/* in */
	gchar *server, *user, *password, *device, *device_name, *types;
	PhosSyncMode mode;
	guint timeout_s;
	gint64 cursor;
	GList *changes; /* PhosChange*, owned */
	/* out */
	gint64 server_time;
	gchar *personal;
	GPtrArray *results; /* JsonNode* result objects, aligned to changes */
	GPtrArray *records; /* JsonNode* pulled records */
	gint64 new_cursor;
	gboolean reset;
	JsonNode *conflicts;
	GError *error;
	PhosSyncDone done;
	gpointer user_data;
	gboolean allow_mass_delete;
} Job;

static void job_free(Job *j)
{
	g_free(j->server);
	g_free(j->user);
	if (j->password)
		memset(j->password, 0, strlen(j->password));
	g_free(j->password);
	g_free(j->device);
	g_free(j->device_name);
	g_free(j->types);
	g_list_free_full(j->changes, (GDestroyNotify)phos_change_free);
	g_free(j->personal);
	if (j->results)
		g_ptr_array_unref(j->results);
	if (j->records)
		g_ptr_array_unref(j->records);
	if (j->conflicts)
		json_node_unref(j->conflicts);
	g_clear_error(&j->error);
	g_free(j);
}

static JsonNode *change_json(const gchar *device, GList *first, guint n)
{
	JsonBuilder *b = json_builder_new();
	JsonNode *node;
	GList *l;
	guint i;

	json_builder_begin_object(b);
	json_builder_set_member_name(b, "device");
	json_builder_add_string_value(b, device);
	json_builder_set_member_name(b, "changes");
	json_builder_begin_array(b);
	for (l = first, i = 0; l && i < n; l = l->next, i++) {
		PhosChange *c = l->data;

		json_builder_begin_object(b);
		json_builder_set_member_name(b, "changeId");
		json_builder_add_string_value(b, c->change_id);
		json_builder_set_member_name(b, "collection");
		json_builder_add_null_value(b);
		json_builder_set_member_name(b, "type");
		json_builder_add_string_value(b, c->type);
		json_builder_set_member_name(b, "key");
		json_builder_add_string_value(b, c->key);
		json_builder_set_member_name(b, "op");
		json_builder_add_string_value(b, c->is_delete ? "delete"
							      : "upsert");
		json_builder_set_member_name(b, "hlc");
		json_builder_add_string_value(b, c->hlc);
		json_builder_set_member_name(b, "baseRev");
		json_builder_add_int_value(b, c->base_rev);
		json_builder_set_member_name(b, "payload");
		if (c->payload)
			json_builder_add_value(b, json_node_copy(c->payload));
		else
			json_builder_add_null_value(b);
		json_builder_end_object(b);
	}
	json_builder_end_array(b);
	json_builder_end_object(b);
	node = json_builder_get_root(b);
	g_object_unref(b);
	return node;
}

static gboolean net_status(PhosHttp *h, Job *j)
{
	JsonNode *st = phos_http_ocs(h, "GET", "/status", NULL, &j->error);
	JsonObject *o;
	JsonNode *body;
	JsonObject *dev;

	if (!st)
		return FALSE;
	o = JSON_NODE_HOLDS_OBJECT(st) ? json_node_get_object(st) : NULL;
	if (phos_obj_int(o, "apiVersion", 0) != 1) {
		g_set_error(&j->error, PHOS_HTTP_ERROR, PHOS_HTTP_ERROR_PARSE,
			    _("Unsupported Phos API version %" G_GINT64_FORMAT),
			    phos_obj_int(o, "apiVersion", 0));
		json_node_unref(st);
		return FALSE;
	}
	j->server_time = phos_obj_int(o, "serverTime", 0);
	j->personal = g_strdup(phos_obj_str(o, "personalCollection"));
	json_node_unref(st);

	dev = json_object_new();
	json_object_set_string_member(dev, "id", j->device);
	json_object_set_string_member(dev, "name", j->device_name);
#ifdef WIN32
	json_object_set_string_member(dev, "platform", "windows");
#else
	json_object_set_string_member(dev, "platform", "linux");
#endif
	json_object_set_string_member(dev, "appVersion", "Xiphos " VERSION);
	body = json_node_new(JSON_NODE_OBJECT);
	json_node_take_object(body, dev);
	st = phos_http_ocs(h, "POST", "/devices", body, &j->error);
	json_node_unref(body);
	if (!st)
		return FALSE;
	json_node_unref(st);
	return TRUE;
}

static gboolean net_push(PhosHttp *h, Job *j)
{
	GList *l = j->changes;

	while (l) {
		guint n = MIN(PUSH_BATCH, g_list_length(l));
		JsonNode *body = change_json(j->device, l, n);
		JsonNode *ans = phos_http_ocs(h, "POST", "/push", body,
					      &j->error);
		JsonArray *res;
		guint i;

		json_node_unref(body);
		if (!ans)
			return FALSE;
		res = JSON_NODE_HOLDS_OBJECT(ans)
			  ? phos_obj_array(json_node_get_object(ans), "results")
			  : NULL;
		for (i = 0; i < n; i++, l = l->next)
			g_ptr_array_add(j->results,
					res && i < json_array_get_length(res)
					    ? json_node_copy(json_array_get_element(res, i))
					    : NULL);
		json_node_unref(ans);
	}
	return TRUE;
}

static gboolean net_pull(PhosHttp *h, Job *j)
{
	gint64 cursor = j->cursor;
	gboolean more = TRUE;

	while (more) {
		gchar *path = g_strdup_printf(
		    "/changes?cursor=%" G_GINT64_FORMAT "&limit=%d&types=%s"
		    "&device=%s",
		    cursor, PULL_LIMIT, j->types, j->device);
		JsonNode *ans = phos_http_ocs(h, "GET", path, NULL, &j->error);
		JsonObject *o;
		JsonArray *ch;
		guint i;

		g_free(path);
		if (!ans)
			return FALSE;
		o = JSON_NODE_HOLDS_OBJECT(ans) ? json_node_get_object(ans)
						: NULL;
		if (phos_obj_bool(o, "resetRequired", FALSE) && cursor > 0) {
			/* tombstones were purged: read everything again */
			g_ptr_array_set_size(j->records, 0);
			j->reset = TRUE;
			cursor = 0;
			json_node_unref(ans);
			continue;
		}
		ch = phos_obj_array(o, "changes");
		for (i = 0; ch && i < json_array_get_length(ch); i++)
			g_ptr_array_add(j->records,
					json_node_copy(json_array_get_element(ch, i)));
		cursor = phos_obj_int(o, "cursor", cursor);
		more = phos_obj_bool(o, "hasMore", FALSE) &&
		       ch && json_array_get_length(ch) > 0;
		json_node_unref(ans);
	}
	j->new_cursor = cursor;
	return TRUE;
}

static void network(Job *j)
{
	PhosHttp *h = phos_http_new(j->server, j->user, j->password,
				    j->timeout_s);

	if (!net_status(h, j) || !net_push(h, j))
		goto out;
	if (j->mode == PHOS_SYNC_FULL) {
		if (!net_pull(h, j))
			goto out;
		j->conflicts = phos_http_ocs(h, "GET", "/conflicts", NULL,
					     NULL);
	}
out:
	phos_http_free(h);
}

static void worker(GTask *task, gpointer source, gpointer data,
		   GCancellable *cancel)
{
	network(data);
	g_task_return_boolean(task, TRUE);
}

/* ---------------- apply (main thread) ---------------- */

static PhosApply apply_record(PhosAdapter *a, const gchar *key,
			      JsonNode *payload, gboolean deleted)
{
	PhosShadow old = {0};
	gboolean had = phos_store_get_shadow(store, a->type, key, &old);
	PhosApply r;

	r = a->apply(a, key, deleted ? NULL : payload,
		     had && !old.deleted ? old.payload : NULL);
	a->touched = TRUE;
	if (had)
		phos_shadow_clear(&old);
	return r;
}

/* the shadow takes the record; with apply, the local item does too */
static void take_record(JsonObject *rec, gboolean apply)
{
	const gchar *type = phos_obj_str(rec, "type");
	const gchar *key = phos_obj_str(rec, "key");
	gboolean deleted = phos_obj_bool(rec, "deleted", FALSE);
	JsonNode *payload = json_object_get_member(rec, "payload");
	PhosAdapter *a;

	if (!type || !key)
		return;
	if (payload && JSON_NODE_HOLDS_NULL(payload))
		payload = NULL;
	phos_hlc_observe(&hlc, phos_obj_str(rec, "hlc"));
	a = adapter_for(type);
	if (apply && a && a->apply) {
		PhosApply r = apply_record(a, key, payload, deleted);

		phos_store_set_ignored(store, type, key,
				       r == PHOS_APPLY_IGNORED && !deleted);
	}
	phos_store_put_shadow(store, type, key,
			      phos_obj_int(rec, "rev", 0), deleted, payload);
}

static gint record_order(gconstpointer a, gconstpointer b)
{
	JsonObject *ra = json_node_get_object(*(JsonNode **)a);
	JsonObject *rb = json_node_get_object(*(JsonNode **)b);
	const gchar *ta = phos_obj_str(ra, "type");
	const gchar *tb = phos_obj_str(rb, "type");
	PhosAdapter *aa = ta ? adapter_for(ta) : NULL;
	PhosAdapter *ab = tb ? adapter_for(tb) : NULL;
	gint oa = aa ? aa->order : 1000, ob = ab ? ab->order : 1000;

	if (oa != ob)
		return oa - ob;
	/* stable by rev */
	return (gint)CLAMP(phos_obj_int(ra, "rev", 0) - phos_obj_int(rb, "rev", 0),
			   -1, 1);
}

static void apply_results(Job *j, PhosSyncResult *res)
{
	GList *l;
	guint i;

	for (l = j->changes, i = 0; l && i < j->results->len; l = l->next, i++) {
		PhosChange *c = l->data;
		JsonNode *rn = g_ptr_array_index(j->results, i);
		JsonObject *ro = rn && JSON_NODE_HOLDS_OBJECT(rn)
				     ? json_node_get_object(rn)
				     : NULL;
		const gchar *status = phos_obj_str(ro, "status");
		JsonObject *rec = phos_obj_obj(ro, "record");

		if (!status)
			continue; /* no answer for it: stays queued */
		if (g_str_equal(status, "invalid")) {
			g_warning("phos-sync: server refused %s %s: %s",
				  c->type, c->key,
				  phos_obj_str(ro, "error")
				      ? phos_obj_str(ro, "error")
				      : "invalid");
		} else if (rec) {
			take_record(rec, !g_str_equal(status, "accepted"));
			res->pushed++;
			if (g_str_equal(status, "conflict"))
				res->conflicts++;
		}
		phos_store_outbox_remove(store, c->change_id);
	}
}

static void apply_pulled(Job *j, PhosSyncResult *res)
{
	GHashTable *seen = g_hash_table_new_full(g_str_hash, g_str_equal,
						 g_free, NULL);
	guint i;

	g_ptr_array_sort(j->records, record_order);
	for (i = 0; i < j->records->len; i++) {
		JsonObject *rec = json_node_get_object(
		    g_ptr_array_index(j->records, i));
		const gchar *type = phos_obj_str(rec, "type");
		const gchar *key = phos_obj_str(rec, "key");
		const gchar *coll = phos_obj_str(rec, "collection");
		PhosShadow sh = {0};
		gboolean skip = FALSE;

		if (!type || !key)
			continue;
		/* shared collections are not handled by Xiphos (yet) */
		if (coll && j->personal && !g_str_equal(coll, j->personal))
			continue;
		g_hash_table_add(seen, g_strconcat(type, "\001", key, NULL));
		if (phos_store_get_shadow(store, type, key, &sh)) {
			skip = sh.rev >= phos_obj_int(rec, "rev", 0);
			phos_shadow_clear(&sh);
		}
		if (skip)
			continue;
		/* a local change waits for the next push: it goes out with
		 * its old base and the server merges */
		if (phos_store_outbox_has(store, type, key)) {
			phos_hlc_observe(&hlc, phos_obj_str(rec, "hlc"));
			continue;
		}
		take_record(rec, TRUE);
		res->pulled++;
	}

	if (j->reset) {
		/* records gone from the server while their tombstones were
		 * purged: gone here too, unless changed here meanwhile */
		GList *al;

		for (al = adapters; al; al = al->next) {
			PhosAdapter *a = al->data;
			GList *keys = phos_store_shadow_keys(store, a->type), *k;

			for (k = keys; k; k = k->next) {
				gchar *id = g_strconcat(a->type, "\001",
							(gchar *)k->data, NULL);

				if (!g_hash_table_contains(seen, id) &&
				    !phos_store_outbox_has(store, a->type,
							   k->data)) {
					if (a->apply)
						apply_record(a, k->data, NULL,
							     TRUE);
					phos_store_remove_shadow(store, a->type,
								 k->data);
				}
				g_free(id);
			}
			g_list_free_full(keys, g_free);
		}
	}
	g_hash_table_unref(seen);
}

static PhosSyncResult *finish_job(Job *j)
{
	PhosSyncResult *res = g_new0(PhosSyncResult, 1);
	GList *l;

	for (l = adapters; l; l = l->next)
		((PhosAdapter *)l->data)->touched = FALSE;

	phos_store_begin(store);
	if (j->server_time)
		phos_hlc_observe_ms(&hlc, j->server_time);
	if (j->personal)
		phos_store_set_meta(store, "personal", j->personal);
	apply_results(j, res);
	if (!j->error && j->mode == PHOS_SYNC_FULL) {
		apply_pulled(j, res);
		phos_store_set_meta_int(store, "cursor", j->new_cursor);
		phos_store_set_meta_int(store, "lastSync",
					g_get_real_time() / 1000000);
	}
	save_hlc();
	phos_store_commit(store);

	for (l = adapters; l; l = l->next) {
		PhosAdapter *a = l->data;

		if (a->touched && a->finish)
			a->finish(a);
		a->touched = FALSE;
	}

	if (j->conflicts) {
		JsonArray *arr = JSON_NODE_HOLDS_OBJECT(j->conflicts)
				     ? phos_obj_array(json_node_get_object(
							  j->conflicts),
						      "conflicts")
				     : NULL;

		if (last_conflicts)
			json_node_unref(last_conflicts);
		last_conflicts = json_node_ref(j->conflicts);
		res->conflicts = arr ? (gint)json_array_get_length(arr) : 0;
	}
	res->outbox_left = phos_store_outbox_count(store);
	if (j->error) {
		res->ok = FALSE;
		res->error = g_strdup(j->error->message);
		res->auth_failed = g_error_matches(j->error, PHOS_HTTP_ERROR,
						   PHOS_HTTP_ERROR_AUTH);
	} else
		res->ok = TRUE;
	return res;
}

/* the types this device pulls: every registered adapter's */
static gchar *types_param(void)
{
	GString *s = g_string_new(NULL);
	GList *l;

	for (l = adapters; l; l = l->next) {
		if (s->len)
			g_string_append_c(s, ',');
		g_string_append(s, ((PhosAdapter *)l->data)->type);
	}
	return g_string_free(s, FALSE);
}

/* detect, then a job with everything the worker needs */
static Job *prepare(PhosSyncMode mode, gboolean allow_mass_delete,
		    guint timeout_s, PhosSyncResult **early)
{
	GError *err = NULL;
	Job *j;
	PhosSyncResult *held = g_new0(PhosSyncResult, 1);

	*early = NULL;
	if (!phos_sync_configured() || !open_store(&err)) {
		held->error = g_strdup(err ? err->message
					   : _("Nextcloud sync is not set up"));
		g_clear_error(&err);
		*early = held;
		return NULL;
	}

	j = g_new0(Job, 1);
	j->server = phos_sync_get_setting("server", "");
	j->user = phos_sync_get_setting("user", "");
	j->password = phos_credentials_load(j->server, j->user);
	if (!j->password) {
		held->error = g_strdup(_("No app password stored"));
		held->auth_failed = TRUE;
		*early = held;
		job_free(j);
		return NULL;
	}
	detect(allow_mass_delete, held);

	j->device = g_strdup(device_id);
	j->device_name = g_strdup_printf("Xiphos (%s)", g_get_host_name());
	j->types = types_param();
	j->mode = mode;
	j->timeout_s = timeout_s;
	j->cursor = phos_store_get_meta_int(store, "cursor", 0);
	j->changes = phos_store_outbox_list(store);
	j->results = g_ptr_array_new_with_free_func(
	    (GDestroyNotify)json_node_unref);
	j->records = g_ptr_array_new_with_free_func(
	    (GDestroyNotify)json_node_unref);
	/* not an error: carries the deletes the guard held back */
	*early = held;
	return j;
}

static PhosSyncResult *merge_held(PhosSyncResult *res, PhosSyncResult *held)
{
	if (held) {
		res->held_deletes = held->held_deletes;
		held->held_deletes = NULL;
		phos_sync_result_free(held);
	}
	return res;
}

typedef struct
{
	Job *job;
	PhosSyncResult *held;
} RunCtx;

static void on_worker_done(GObject *src, GAsyncResult *ar, gpointer data)
{
	RunCtx *ctx = data;
	PhosSyncResult *res = merge_held(finish_job(ctx->job), ctx->held);

	running = FALSE;
	if (ctx->job->done)
		ctx->job->done(res, ctx->job->user_data);
	phos_sync_result_free(res);
	job_free(ctx->job);
	g_free(ctx);
}

gboolean phos_sync_running(void)
{
	return running;
}

gboolean phos_sync_start(PhosSyncMode mode, gboolean allow_mass_delete,
			 PhosSyncDone done, gpointer user_data)
{
	PhosSyncResult *early;
	Job *j;
	RunCtx *ctx;
	GTask *task;

	if (running)
		return FALSE;
	j = prepare(mode, allow_mass_delete, 30, &early);
	if (!j) {
		if (done)
			done(early, user_data);
		phos_sync_result_free(early);
		return TRUE;
	}
	running = TRUE;
	j->done = done;
	j->user_data = user_data;
	ctx = g_new0(RunCtx, 1);
	ctx->job = j;
	ctx->held = early;
	task = g_task_new(NULL, NULL, on_worker_done, ctx);
	g_task_set_task_data(task, j, NULL);
	g_task_run_in_thread(task, worker);
	g_object_unref(task);
	return TRUE;
}

PhosSyncResult *phos_sync_run_blocking(PhosSyncMode mode, guint timeout_s)
{
	PhosSyncResult *early;
	PhosSyncResult *res;
	Job *j;

	if (running)
		return NULL;
	j = prepare(mode, FALSE, timeout_s, &early);
	if (!j)
		return early;
	network(j);
	res = merge_held(finish_job(j), early);
	job_free(j);
	return res;
}

void phos_sync_shutdown(void)
{
	if (store) {
		save_hlc();
		phos_store_close(store);
		store = NULL;
	}
	if (last_conflicts) {
		json_node_unref(last_conflicts);
		last_conflicts = NULL;
	}
}
