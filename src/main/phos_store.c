/*
 * Xiphos Bible Study Tool
 * phos_store.c - local state of the Phos-Nextcloud sync (sqlite)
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

#include <stdarg.h>
#include <string.h>
#include <sqlite3.h>
#include "main/phos_store.h"
#include "main/phos_json.h"

struct _PhosStore
{
	sqlite3 *db;
};

static const char *schema =
    "PRAGMA journal_mode=WAL;"
    "CREATE TABLE IF NOT EXISTS meta(k TEXT PRIMARY KEY, v TEXT);"
    "CREATE TABLE IF NOT EXISTS shadow(type TEXT, key TEXT, rev INTEGER,"
    "  hash TEXT, deleted INTEGER, payload TEXT, PRIMARY KEY(type, key));"
    "CREATE TABLE IF NOT EXISTS outbox(seq INTEGER PRIMARY KEY AUTOINCREMENT,"
    "  change_id TEXT UNIQUE, type TEXT, key TEXT, op TEXT, base_rev INTEGER,"
    "  hlc TEXT, payload TEXT, UNIQUE(type, key));"
    "CREATE TABLE IF NOT EXISTS ignored(type TEXT, key TEXT,"
    "  PRIMARY KEY(type, key));"
    "CREATE TABLE IF NOT EXISTS wsmap(file TEXT PRIMARY KEY, wsid TEXT UNIQUE);";

static sqlite3_stmt *prep(PhosStore *s, const char *sql)
{
	sqlite3_stmt *st = NULL;

	if (sqlite3_prepare_v2(s->db, sql, -1, &st, NULL) != SQLITE_OK)
		g_warning("phos-sync: %s: %s", sql, sqlite3_errmsg(s->db));
	return st;
}

static void bind_str(sqlite3_stmt *st, int i, const gchar *v)
{
	if (v)
		sqlite3_bind_text(st, i, v, -1, SQLITE_TRANSIENT);
	else
		sqlite3_bind_null(st, i);
}

static void exec(PhosStore *s, const char *sql)
{
	char *err = NULL;

	if (sqlite3_exec(s->db, sql, NULL, NULL, &err) != SQLITE_OK) {
		g_warning("phos-sync: %s", err);
		sqlite3_free(err);
	}
}

/* run a statement that returns no rows: binds strings in order */
static void run(PhosStore *s, const char *sql, int n, ...)
{
	sqlite3_stmt *st = prep(s, sql);
	va_list ap;
	int i;

	if (!st)
		return;
	va_start(ap, n);
	for (i = 1; i <= n; i++)
		bind_str(st, i, va_arg(ap, const gchar *));
	va_end(ap);
	if (sqlite3_step(st) != SQLITE_DONE)
		g_warning("phos-sync: %s", sqlite3_errmsg(s->db));
	sqlite3_finalize(st);
}

static JsonNode *col_json(sqlite3_stmt *st, int col)
{
	const char *t = (const char *)sqlite3_column_text(st, col);

	return t ? phos_json_parse(t, -1, NULL) : NULL;
}

static gchar *col_str(sqlite3_stmt *st, int col)
{
	const char *t = (const char *)sqlite3_column_text(st, col);

	return t ? g_strdup(t) : NULL;
}

PhosStore *phos_store_open(const gchar *path, GError **error)
{
	PhosStore *s = g_new0(PhosStore, 1);

	if (sqlite3_open(path, &s->db) != SQLITE_OK) {
		g_set_error(error, G_FILE_ERROR, G_FILE_ERROR_FAILED,
			    "%s: %s", path, sqlite3_errmsg(s->db));
		sqlite3_close(s->db);
		g_free(s);
		return NULL;
	}
	sqlite3_busy_timeout(s->db, 2000);
	exec(s, schema);
	return s;
}

void phos_store_close(PhosStore *s)
{
	if (!s)
		return;
	sqlite3_close(s->db);
	g_free(s);
}

void phos_store_begin(PhosStore *s)
{
	exec(s, "BEGIN");
}

void phos_store_commit(PhosStore *s)
{
	exec(s, "COMMIT");
}

/* ---------------- meta ---------------- */

gchar *phos_store_get_meta(PhosStore *s, const gchar *k)
{
	sqlite3_stmt *st = prep(s, "SELECT v FROM meta WHERE k=?");
	gchar *v = NULL;

	bind_str(st, 1, k);
	if (sqlite3_step(st) == SQLITE_ROW)
		v = col_str(st, 0);
	sqlite3_finalize(st);
	return v;
}

void phos_store_set_meta(PhosStore *s, const gchar *k, const gchar *v)
{
	run(s, "INSERT OR REPLACE INTO meta(k, v) VALUES(?, ?)", 2, k, v);
}

gint64 phos_store_get_meta_int(PhosStore *s, const gchar *k, gint64 dflt)
{
	gchar *v = phos_store_get_meta(s, k);
	gint64 r = v ? g_ascii_strtoll(v, NULL, 10) : dflt;

	g_free(v);
	return r;
}

void phos_store_set_meta_int(PhosStore *s, const gchar *k, gint64 v)
{
	gchar *t = g_strdup_printf("%" G_GINT64_FORMAT, v);

	phos_store_set_meta(s, k, t);
	g_free(t);
}

/* ---------------- shadow ---------------- */

void phos_shadow_clear(PhosShadow *sh)
{
	g_free(sh->hash);
	if (sh->payload)
		json_node_unref(sh->payload);
	sh->hash = NULL;
	sh->payload = NULL;
}

gboolean phos_store_get_shadow(PhosStore *s, const gchar *type,
			       const gchar *key, PhosShadow *out)
{
	sqlite3_stmt *st = prep(s, "SELECT rev, hash, deleted, payload FROM "
				   "shadow WHERE type=? AND key=?");
	gboolean found = FALSE;

	bind_str(st, 1, type);
	bind_str(st, 2, key);
	if (sqlite3_step(st) == SQLITE_ROW) {
		out->rev = sqlite3_column_int64(st, 0);
		out->hash = col_str(st, 1);
		out->deleted = sqlite3_column_int(st, 2);
		out->payload = col_json(st, 3);
		found = TRUE;
	}
	sqlite3_finalize(st);
	return found;
}

void phos_store_put_shadow(PhosStore *s, const gchar *type,
			   const gchar *key, gint64 rev, gboolean deleted,
			   JsonNode *payload)
{
	sqlite3_stmt *st = prep(s, "INSERT OR REPLACE INTO shadow(type, key, "
				   "rev, hash, deleted, payload) "
				   "VALUES(?, ?, ?, ?, ?, ?)");
	gchar *hash = phos_json_hash(deleted ? NULL : payload);
	gchar *text = (!deleted && payload) ? phos_json_canonical(payload)
					    : NULL;

	bind_str(st, 1, type);
	bind_str(st, 2, key);
	sqlite3_bind_int64(st, 3, rev);
	bind_str(st, 4, hash);
	sqlite3_bind_int(st, 5, deleted ? 1 : 0);
	bind_str(st, 6, text);
	if (sqlite3_step(st) != SQLITE_DONE)
		g_warning("phos-sync: %s", sqlite3_errmsg(s->db));
	sqlite3_finalize(st);
	g_free(hash);
	g_free(text);
}

void phos_store_remove_shadow(PhosStore *s, const gchar *type,
			      const gchar *key)
{
	run(s, "DELETE FROM shadow WHERE type=? AND key=?", 2, type, key);
}

GList *phos_store_shadow_keys(PhosStore *s, const gchar *type)
{
	sqlite3_stmt *st = prep(s, "SELECT key FROM shadow WHERE type=? AND "
				   "deleted=0");
	GList *keys = NULL;

	bind_str(st, 1, type);
	while (sqlite3_step(st) == SQLITE_ROW)
		keys = g_list_prepend(keys, col_str(st, 0));
	sqlite3_finalize(st);
	return g_list_reverse(keys);
}

gint phos_store_shadow_count(PhosStore *s, const gchar *type)
{
	sqlite3_stmt *st = prep(s, "SELECT count(*) FROM shadow WHERE "
				   "type=? AND deleted=0");
	gint n = 0;

	bind_str(st, 1, type);
	if (sqlite3_step(st) == SQLITE_ROW)
		n = sqlite3_column_int(st, 0);
	sqlite3_finalize(st);
	return n;
}

static void shadow_free(gpointer p)
{
	phos_shadow_clear(p);
	g_free(p);
}

GHashTable *phos_store_shadow_all(PhosStore *s, const gchar *type)
{
	sqlite3_stmt *st = prep(s, "SELECT key, rev, hash, payload FROM shadow "
				   "WHERE type=? AND deleted=0");
	GHashTable *t = g_hash_table_new_full(g_str_hash, g_str_equal,
					      g_free, shadow_free);

	bind_str(st, 1, type);
	while (sqlite3_step(st) == SQLITE_ROW) {
		PhosShadow *sh = g_new0(PhosShadow, 1);

		sh->rev = sqlite3_column_int64(st, 1);
		sh->hash = col_str(st, 2);
		sh->payload = col_json(st, 3);
		g_hash_table_insert(t, col_str(st, 0), sh);
	}
	sqlite3_finalize(st);
	return t;
}

void phos_store_clear_all(PhosStore *s)
{
	exec(s, "DELETE FROM shadow; DELETE FROM outbox; DELETE FROM ignored;"
		"DELETE FROM wsmap; DELETE FROM meta WHERE k IN "
		"('cursor', 'personal');");
}

/* ---------------- outbox ---------------- */

void phos_change_clear(PhosChange *c)
{
	g_free(c->change_id);
	g_free(c->type);
	g_free(c->key);
	g_free(c->hlc);
	if (c->payload)
		json_node_unref(c->payload);
	memset(c, 0, sizeof *c);
}

void phos_change_free(PhosChange *c)
{
	if (!c)
		return;
	phos_change_clear(c);
	g_free(c);
}

void phos_store_outbox_put(PhosStore *s, const PhosChange *c)
{
	sqlite3_stmt *st;
	gchar *text = c->payload ? phos_json_canonical(c->payload) : NULL;

	/* one entry per item: a newer edit replaces the queued one */
	run(s, "DELETE FROM outbox WHERE type=? AND key=?", 2, c->type,
	    c->key);
	st = prep(s, "INSERT INTO outbox(change_id, type, key, op, base_rev, "
		     "hlc, payload) VALUES(?, ?, ?, ?, ?, ?, ?)");
	bind_str(st, 1, c->change_id);
	bind_str(st, 2, c->type);
	bind_str(st, 3, c->key);
	bind_str(st, 4, c->is_delete ? "delete" : "upsert");
	sqlite3_bind_int64(st, 5, c->base_rev);
	bind_str(st, 6, c->hlc);
	bind_str(st, 7, text);
	if (sqlite3_step(st) != SQLITE_DONE)
		g_warning("phos-sync: %s", sqlite3_errmsg(s->db));
	sqlite3_finalize(st);
	g_free(text);
}

static void read_change(sqlite3_stmt *st, PhosChange *c)
{
	const char *op = (const char *)sqlite3_column_text(st, 3);

	c->change_id = col_str(st, 0);
	c->type = col_str(st, 1);
	c->key = col_str(st, 2);
	c->is_delete = op && g_str_equal(op, "delete");
	c->base_rev = sqlite3_column_int64(st, 4);
	c->hlc = col_str(st, 5);
	c->payload = col_json(st, 6);
}

#define CHANGE_COLS "change_id, type, key, op, base_rev, hlc, payload"

GList *phos_store_outbox_list(PhosStore *s)
{
	sqlite3_stmt *st = prep(s, "SELECT " CHANGE_COLS " FROM outbox "
				   "ORDER BY seq");
	GList *l = NULL;

	while (sqlite3_step(st) == SQLITE_ROW) {
		PhosChange *c = g_new0(PhosChange, 1);

		read_change(st, c);
		l = g_list_prepend(l, c);
	}
	sqlite3_finalize(st);
	return g_list_reverse(l);
}

gboolean phos_store_outbox_get(PhosStore *s, const gchar *type,
			       const gchar *key, PhosChange *out)
{
	sqlite3_stmt *st = prep(s, "SELECT " CHANGE_COLS " FROM outbox "
				   "WHERE type=? AND key=?");
	gboolean found = FALSE;

	bind_str(st, 1, type);
	bind_str(st, 2, key);
	if (sqlite3_step(st) == SQLITE_ROW) {
		read_change(st, out);
		found = TRUE;
	}
	sqlite3_finalize(st);
	return found;
}

gboolean phos_store_outbox_has(PhosStore *s, const gchar *type,
			       const gchar *key)
{
	sqlite3_stmt *st = prep(s, "SELECT 1 FROM outbox WHERE type=? AND "
				   "key=?");
	gboolean found;

	bind_str(st, 1, type);
	bind_str(st, 2, key);
	found = sqlite3_step(st) == SQLITE_ROW;
	sqlite3_finalize(st);
	return found;
}

void phos_store_outbox_remove(PhosStore *s, const gchar *change_id)
{
	run(s, "DELETE FROM outbox WHERE change_id=?", 1, change_id);
}

gint phos_store_outbox_count(PhosStore *s)
{
	sqlite3_stmt *st = prep(s, "SELECT count(*) FROM outbox");
	gint n = 0;

	if (sqlite3_step(st) == SQLITE_ROW)
		n = sqlite3_column_int(st, 0);
	sqlite3_finalize(st);
	return n;
}

/* ---------------- ignored ---------------- */

void phos_store_set_ignored(PhosStore *s, const gchar *type,
			    const gchar *key, gboolean ignored)
{
	if (ignored)
		run(s, "INSERT OR IGNORE INTO ignored(type, key) VALUES(?, ?)",
		    2, type, key);
	else
		run(s, "DELETE FROM ignored WHERE type=? AND key=?", 2, type,
		    key);
}

gboolean phos_store_is_ignored(PhosStore *s, const gchar *type,
			       const gchar *key)
{
	sqlite3_stmt *st = prep(s, "SELECT 1 FROM ignored WHERE type=? AND "
				   "key=?");
	gboolean found;

	bind_str(st, 1, type);
	bind_str(st, 2, key);
	found = sqlite3_step(st) == SQLITE_ROW;
	sqlite3_finalize(st);
	return found;
}

/* ---------------- workspaces ---------------- */

static gchar *one_str(PhosStore *s, const char *sql, const gchar *arg)
{
	sqlite3_stmt *st = prep(s, sql);
	gchar *v = NULL;

	bind_str(st, 1, arg);
	if (sqlite3_step(st) == SQLITE_ROW)
		v = col_str(st, 0);
	sqlite3_finalize(st);
	return v;
}

gchar *phos_store_ws_id(PhosStore *s, const gchar *file)
{
	return one_str(s, "SELECT wsid FROM wsmap WHERE file=?", file);
}

gchar *phos_store_ws_file(PhosStore *s, const gchar *wsid)
{
	return one_str(s, "SELECT file FROM wsmap WHERE wsid=?", wsid);
}

void phos_store_ws_set(PhosStore *s, const gchar *file, const gchar *wsid)
{
	run(s, "DELETE FROM wsmap WHERE wsid=? OR file=?", 2, wsid, file);
	run(s, "INSERT INTO wsmap(file, wsid) VALUES(?, ?)", 2, file, wsid);
}

void phos_store_ws_remove(PhosStore *s, const gchar *wsid)
{
	run(s, "DELETE FROM wsmap WHERE wsid=?", 1, wsid);
}
