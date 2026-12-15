/*
 * Xiphos Bible Study Tool
 * phos_adapters.cc - Xiphos data as Phos sync records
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
 * Record shapes follow the other Phos clients (Phos desktop
 * unit_phossync.pas, AndBible PhosBookmarkCodec.kt):
 *
 *   label     label:<name>   {name, color}
 *             A Xiphos bookmark folder is a label named by its path
 *             ("Folder/Subfolder"); its tag colour is the label colour.
 *   bookmark  bm:<id>        {id, kind, module, bookOsis, bookIdx, chap,
 *                             vStart, vEnd | entryKey, labelNames, noteMd,
 *                             created, modified, xi:{…}}
 *             Three kinds of Xiphos data travel as bookmarks, told
 *             apart by xi.src:
 *               "bm"      a bookmark of the bookmark tree, in the folder
 *                         named by its first label
 *               "marked"  a marked (annotated) verse, note = noteMd
 *               "percomm" a personal commentary entry, note = noteMd,
 *                         the original HTML in xi.noteHtml
 *             Bookmarks made elsewhere (no xi) become tree bookmarks.
 *   moduleInventory  inv:<device>  {device, modules:[…]}
 *   module    module:<Name>  pulled only (the cloud module catalogue)
 *
 * Fields another client wrote and Xiphos does not know are left as they
 * are on the server (see the overlays).
 */

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <string.h>
#include <glib.h>

#include <swmgr.h>
#include <swmodule.h>
#include <swkey.h>
#include <versekey.h>
#include <listkey.h>
#include <versificationmgr.h>

#include "backend/sword_main.hh"

#include "main/phos_adapters.h"
#include "main/phos_json.h"
#include "main/phos_store.h"
#include "main/phos_sync.h"
#include "main/display.hh"
#include "main/settings.h"
#include "main/sword.h"
#include "main/xml.h"

#include "gui/bookmarks_treeview.h"

using namespace sword;

/* ---------------- SWORD helpers ---------------- */

static SWModule *get_module(const gchar *name)
{
	if (!name || !*name || !backend || !backend->get_mgr())
		return NULL;
	return backend->get_mgr()->getModule(name);
}

gboolean phos_module_installed(const gchar *module)
{
	return get_module(module) != NULL;
}

gboolean phos_module_is_verse_keyed(const gchar *module)
{
	SWModule *mod = get_module(module);

	return mod && dynamic_cast<VerseKey *>(mod->getKey()) != NULL;
}

static const char *v11n_of(const gchar *module)
{
	SWModule *mod = get_module(module);
	VerseKey *vk = mod ? dynamic_cast<VerseKey *>(mod->getKey()) : NULL;

	return vk ? vk->getVersificationSystem() : "KJV";
}

static const VersificationMgr::System *system_of(const gchar *module)
{
	return VersificationMgr::getSystemVersificationMgr()
	    ->getVersificationSystem(v11n_of(module));
}

gint phos_book_index(const gchar *module, const gchar *book_osis)
{
	const VersificationMgr::System *sys = system_of(module);
	/* getBookNumberByOSISName counts from 1, getBook() from 0 */
	int n = (sys && book_osis) ? sys->getBookNumberByOSISName(book_osis)
				   : -1;

	return n > 0 ? n - 1 : -1;
}

const gchar *phos_book_osis(const gchar *module, gint book_idx)
{
	const VersificationMgr::System *sys = system_of(module);
	const VersificationMgr::Book *b =
	    sys ? sys->getBook(book_idx) : NULL;

	return b ? b->getOSISName() : NULL;
}

gboolean phos_verse_parse(const gchar *module, const gchar *key,
			  PhosVerseLoc *loc)
{
	VerseKey vk;
	ListKey list;
	VerseKey lower, upper;
	VerseKey *first, *last;

	if (!key || !*key)
		return FALSE;
	vk.setVersificationSystem(v11n_of(module));
	list = vk.parseVerseList(key, vk, true);
	if (list.getCount() == 0)
		return FALSE;
	first = dynamic_cast<VerseKey *>(list.getElement(0));
	last = dynamic_cast<VerseKey *>(list.getElement(list.getCount() - 1));
	if (!first || !last)
		return FALSE;
	lower = first->isBoundSet() ? first->getLowerBound() : *first;
	upper = last->isBoundSet() ? last->getUpperBound() : *last;
	if (lower.getChapter() < 1 || lower.getVerse() < 1)
		return FALSE;

	memset(loc, 0, sizeof *loc);
	g_strlcpy(loc->book_osis, lower.getOSISBookName(),
		  sizeof loc->book_osis);
	loc->book_idx = phos_book_index(module, loc->book_osis);
	loc->chap = lower.getChapter();
	loc->v_start = lower.getVerse();
	/* one chapter only; a longer range keeps its start */
	loc->v_end = (upper.getBook() == lower.getBook() &&
		      upper.getTestament() == lower.getTestament() &&
		      upper.getChapter() == lower.getChapter() &&
		      upper.getVerse() > lower.getVerse())
			 ? upper.getVerse()
			 : loc->v_start;
	return TRUE;
}

gchar *phos_verse_key(const gchar *module, const PhosVerseLoc *loc)
{
	VerseKey vk;

	vk.setVersificationSystem(v11n_of(module));
	vk.setAutoNormalize(false);
	vk.setBookName(loc->book_osis);
	vk.setChapter(loc->chap);
	vk.setVerse(loc->v_start);
	if (loc->v_end > loc->v_start)
		return g_strdup_printf("%s-%d", vk.getText(), loc->v_end);
	return g_strdup(vk.getText());
}

static gboolean same_loc(const PhosVerseLoc *a, const PhosVerseLoc *b)
{
	return g_str_equal(a->book_osis, b->book_osis) && a->chap == b->chap &&
	       a->v_start == b->v_start && a->v_end == b->v_end;
}

/* ---------------- JSON helpers ---------------- */

static JsonNode *obj_node(JsonObject *o)
{
	JsonNode *n = json_node_new(JSON_NODE_OBJECT);

	json_node_take_object(n, o);
	return n;
}

static void put_loc(JsonObject *o, const gchar *module, const PhosVerseLoc *loc)
{
	json_object_set_string_member(o, "kind",
				      loc->v_end > loc->v_start ? "range"
								: "verse");
	if (module && *module)
		json_object_set_string_member(o, "module", module);
	json_object_set_string_member(o, "bookOsis", loc->book_osis);
	if (loc->book_idx >= 0)
		json_object_set_int_member(o, "bookIdx", loc->book_idx);
	json_object_set_int_member(o, "chap", loc->chap);
	json_object_set_int_member(o, "vStart", loc->v_start);
	json_object_set_int_member(o, "vEnd", loc->v_end);
}

static gboolean get_loc(JsonObject *p, PhosVerseLoc *loc)
{
	const gchar *osis = phos_obj_str(p, "bookOsis");

	if (!osis || !*osis)
		return FALSE;
	memset(loc, 0, sizeof *loc);
	g_strlcpy(loc->book_osis, osis, sizeof loc->book_osis);
	loc->book_idx = (gint)phos_obj_int(p, "bookIdx", -1);
	loc->chap = (gint)phos_obj_int(p, "chap", 1);
	loc->v_start = (gint)phos_obj_int(p, "vStart", 1);
	loc->v_end = MAX(loc->v_start,
			 (gint)phos_obj_int(p, "vEnd", loc->v_start));
	return TRUE;
}

static const gchar *src_of(JsonNode *payload)
{
	JsonObject *xi;

	if (!payload || !JSON_NODE_HOLDS_OBJECT(payload))
		return NULL;
	xi = phos_obj_obj(json_node_get_object(payload), "xi");
	return phos_obj_str(xi, "src");
}

static gboolean setting_on(const gchar *item)
{
	gchar *v = phos_sync_get_setting(item, "1");
	gboolean on = v && atoi(v) != 0;

	g_free(v);
	return on;
}

/* ---------------- bookmark tree: bulk edits ---------------- */

static gboolean bulk = FALSE;

static void bulk_begin(void)
{
	if (!bulk) {
		gui_bookmarks_bulk_begin();
		bulk = TRUE;
	}
}

static void bulk_end(void)
{
	if (bulk) {
		bulk = FALSE;
		gui_bookmarks_bulk_end();
	}
}

/* folder paths of the tree as of the last snapshot */
static GHashTable *folder_paths = NULL;

static void refresh_folder_paths(void)
{
	GList *folders = gui_bookmark_folders_list(), *l;

	if (folder_paths)
		g_hash_table_unref(folder_paths);
	folder_paths = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
					     NULL);
	for (l = folders; l; l = l->next)
		g_hash_table_add(folder_paths,
				 g_strdup(((GuiBookmarkFolder *)l->data)->path));
	g_list_free_full(folders, (GDestroyNotify)gui_bookmark_folder_free);
}

/* ---------------- labels ---------------- */

static const gchar *const label_owned[] = {"name", "color", NULL};
static const gchar *clean_color(const gchar *c);

static GHashTable *label_snapshot(PhosAdapter *a)
{
	GHashTable *t = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
					      (GDestroyNotify)json_node_unref);
	GList *folders = gui_bookmark_folders_list(), *l;

	for (l = folders; l; l = l->next) {
		GuiBookmarkFolder *f = (GuiBookmarkFolder *)l->data;
		JsonObject *o = json_object_new();

		json_object_set_string_member(o, "name", f->path);
		if (f->color)
			json_object_set_string_member(o, "color", f->color);
		g_hash_table_insert(t, g_strconcat("label:", f->path, NULL),
				    obj_node(o));
	}
	g_list_free_full(folders, (GDestroyNotify)gui_bookmark_folder_free);
	return t;
}

/* a label without colour here must not wipe the one others gave it */
static JsonNode *label_overlay(PhosAdapter *a, JsonNode *server,
			       JsonNode *mine)
{
	static const gchar *const name_only[] = {"name", NULL};
	JsonObject *m = json_node_get_object(mine);

	if (!json_object_has_member(m, "color"))
		return phos_overlay_owned(server, mine, name_only);
	return phos_overlay_owned(server, mine, label_owned);
}

static PhosApply label_apply(PhosAdapter *a, const gchar *key,
			     JsonNode *payload, JsonNode *old)
{
	const gchar *name = key + strlen("label:");

	bulk_begin();
	if (!payload) {
		/* removed elsewhere: an empty folder goes, one that still
		 * holds bookmarks stays (and the label comes back) */
		gui_bookmark_folder_remove_if_empty(name);
		return PHOS_APPLY_DONE;
	}
	if (gui_bookmark_folder_set_color(
		name, clean_color(phos_obj_str(json_node_get_object(payload),
					       "color"))))
		return PHOS_APPLY_DONE;
	/* no such folder: it is made when a bookmark needs it */
	return PHOS_APPLY_IGNORED;
}

static void label_finish(PhosAdapter *a)
{
	bulk_end();
}

static PhosAdapter label_adapter = {
    "label", label_snapshot, label_overlay, NULL, label_apply,
    label_finish, label_owned, 10, FALSE};

/* a colour as Phos clients write it ("#4a90d9"), else NULL */
static const gchar *clean_color(const gchar *c)
{
	gsize n = c ? strlen(c) : 0, i;

	if (c && *c == '#' && (n == 4 || n == 5 || n == 7 || n == 9)) {
		for (i = 1; i < n; i++)
			if (!g_ascii_isxdigit(c[i]))
				return NULL;
		return c;
	}
	return NULL;
}

/* the colour a label has on the server, for a folder made here */
static gchar *label_color(const gchar *name)
{
	PhosShadow sh = {0};
	gchar *key = g_strconcat("label:", name, NULL);
	gchar *color = NULL;

	if (phos_store_get_shadow(phos_sync_store(), "label", key, &sh)) {
		if (sh.payload && JSON_NODE_HOLDS_OBJECT(sh.payload))
			color = g_strdup(clean_color(phos_obj_str(
			    json_node_get_object(sh.payload), "color")));
		phos_shadow_clear(&sh);
	}
	g_free(key);
	return color;
}

/* ---------------- bookmarks: the tree ---------------- */

static gchar *tree_signature(const gchar *module, const gchar *key,
			     const gchar *description)
{
	return g_strdup_printf("%s\n%s\n%s", module ? module : "",
			       key ? key : "", description ? description : "");
}

/* An older Xiphos writes bookmarks.xml without ids, so after it ran the
 * bookmarks come back with new ones.  Pushed as they are, that would be
 * a delete plus a new record for each, and notes other clients keep on
 * the old records would be lost.  A bookmark with an id the server does
 * not know therefore takes back the id of a server bookmark that is
 * missing here and says the same (module, key, description). */
static void tree_readopt_ids(GList *items)
{
	GHashTable *sh = phos_store_shadow_all(phos_sync_store(), "bookmark");
	GHashTable *local = g_hash_table_new(g_str_hash, g_str_equal);
	GHashTable *orphans = g_hash_table_new_full(
	    g_str_hash, g_str_equal, g_free,
	    (GDestroyNotify)g_queue_free); /* signature -> ids */
	GHashTableIter it;
	gpointer k, v;
	GList *l;
	gboolean begun = FALSE;

	for (l = items; l; l = l->next)
		g_hash_table_add(local, ((GuiBookmarkItem *)l->data)->id);
	g_hash_table_iter_init(&it, sh);
	while (g_hash_table_iter_next(&it, &k, &v)) {
		const gchar *key = (const gchar *)k;
		JsonNode *p = ((PhosShadow *)v)->payload;
		JsonObject *o, *xi;
		const gchar *src = src_of(p);
		gchar *sig;
		GQueue *q;

		if (!g_str_has_prefix(key, "bm:") ||
		    g_hash_table_contains(local, key + 3) ||
		    !src || !g_str_equal(src, "bm") ||
		    !JSON_NODE_HOLDS_OBJECT(p))
			continue;
		o = json_node_get_object(p);
		xi = phos_obj_obj(o, "xi");
		sig = tree_signature(phos_obj_str(o, "module"),
				     phos_obj_str(xi, "key"),
				     phos_obj_str(xi, "description"));
		q = (GQueue *)g_hash_table_lookup(orphans, sig);
		if (!q) {
			q = g_queue_new();
			g_hash_table_insert(orphans, sig, q);
		} else
			g_free(sig);
		g_queue_push_tail(q, (gpointer)(key + 3));
	}
	for (l = items; l && g_hash_table_size(orphans); l = l->next) {
		GuiBookmarkItem *b = (GuiBookmarkItem *)l->data;
		gchar *sig, *key;
		GQueue *q;
		gboolean known;

		key = g_strconcat("bm:", b->id, NULL);
		known = g_hash_table_contains(sh, key) ||
			phos_store_outbox_has(phos_sync_store(), "bookmark",
					      key);
		g_free(key);
		if (known)
			continue;
		sig = tree_signature(b->module, b->key, b->description);
		q = (GQueue *)g_hash_table_lookup(orphans, sig);
		g_free(sig);
		if (!q || g_queue_is_empty(q))
			continue;
		if (!begun) {
			gui_bookmarks_bulk_begin();
			begun = TRUE;
		}
		const gchar *old = (const gchar *)g_queue_pop_head(q);
		if (gui_bookmark_set_id(b->id, old)) {
			g_free(b->id);
			b->id = g_strdup(old);
		}
	}
	if (begun)
		gui_bookmarks_bulk_end();
	g_hash_table_unref(orphans);
	g_hash_table_unref(local);
	g_hash_table_unref(sh);
}

static void tree_snapshot(GHashTable *t)
{
	GList *items = gui_bookmarks_list(), *l;

	tree_readopt_ids(items);

	for (l = items; l; l = l->next) {
		GuiBookmarkItem *b = (GuiBookmarkItem *)l->data;
		JsonObject *o = json_object_new();
		JsonObject *xi = json_object_new();
		JsonArray *labels = json_array_new();
		PhosVerseLoc loc;

		json_object_set_string_member(o, "id", b->id);
		/* a module not installed here is taken for a Bible */
		if ((phos_module_is_verse_keyed(b->module) ||
		     !phos_module_installed(b->module)) &&
		    phos_verse_parse(b->module, b->key, &loc))
			put_loc(o, b->module, &loc);
		else {
			json_object_set_string_member(o, "kind", "entry");
			if (b->module && *b->module)
				json_object_set_string_member(o, "module",
							      b->module);
			json_object_set_string_member(o, "entryKey", b->key);
		}
		if (b->folder)
			json_array_add_string_element(labels, b->folder);
		json_object_set_array_member(o, "labelNames", labels);
		json_object_set_string_member(xi, "src", "bm");
		json_object_set_string_member(xi, "key", b->key);
		if (b->description && *b->description)
			json_object_set_string_member(xi, "description",
						      b->description);
		json_object_set_object_member(o, "xi", xi);
		g_hash_table_insert(t, g_strconcat("bm:", b->id, NULL),
				    obj_node(o));
	}
	g_list_free_full(items, (GDestroyNotify)gui_bookmark_item_free);
}

/* the web app and the desktop mark a study project's label so */
#define PROJECT_LABEL_PREFIX "\u2302 "

/* a label that can be a folder path: bounded, no empty path parts */
static gboolean usable_folder(const gchar *s)
{
	gsize n = s ? strlen(s) : 0;

	return n > 0 && n <= 200 && g_utf8_validate(s, -1, NULL) &&
	       s[0] != '/' && s[n - 1] != '/' && !strstr(s, "//");
}

/* the folder a record's labels put a bookmark in: an existing folder if
 * one is named, else the first label that is not a study project's (as
 * a new folder), else the first label */
static const gchar *folder_from_labels(JsonObject *p)
{
	JsonArray *labels = phos_obj_array(p, "labelNames");
	guint i, n = labels ? json_array_get_length(labels) : 0;
	const gchar *first = NULL, *plain = NULL;

	for (i = 0; i < n; i++) {
		JsonNode *e = json_array_get_element(labels, i);
		const gchar *s = JSON_NODE_HOLDS_VALUE(e) &&
				 json_node_get_value_type(e) == G_TYPE_STRING
			       ? json_node_get_string(e)
			       : NULL;

		if (!usable_folder(s))
			continue;
		if (folder_paths && g_hash_table_contains(folder_paths, s))
			return s;
		if (!first)
			first = s;
		if (!plain && !g_str_has_prefix(s, PROJECT_LABEL_PREFIX))
			plain = s;
	}
	return plain ? plain : first;
}

/* strings from elsewhere that end up in bookmarks.xml */
static gboolean bounded(const gchar *s, gsize max)
{
	return !s || (strlen(s) <= max && g_utf8_validate(s, -1, NULL));
}

static PhosApply tree_apply(const gchar *id, JsonObject *p)
{
	JsonObject *xi = phos_obj_obj(p, "xi");
	const gchar *kind = phos_obj_str(p, "kind");
	const gchar *module = phos_obj_str(p, "module");
	GuiBookmarkItem cur, b = {0};
	gboolean have;
	gchar *color, *desc = NULL;
	PhosVerseLoc loc, l2;
	gchar *key = NULL;

	if (!gui_bookmark_id_valid(id) || !bounded(module, 64) ||
	    !bounded(phos_obj_str(p, "entryKey"), 512))
		return PHOS_APPLY_IGNORED;
	have = gui_bookmark_get(id, &cur);

	if (kind && g_str_equal(kind, "entry")) {
		if (!module || !phos_obj_str(p, "entryKey"))
			goto ignored;
		key = g_strdup(phos_obj_str(p, "entryKey"));
	} else {
		if (!get_loc(p, &loc))
			goto ignored; /* a note without target */
		/* a module not installed here stays named; only a bookmark
		 * without module gets the main Bible */
		if (!module || !*module)
			module = settings.MainWindowModule;
		if (phos_module_installed(module) &&
		    !phos_module_is_verse_keyed(module))
			goto ignored;
		/* keep a key that still says the same ("Eph 2:8,9") */
		if (phos_obj_str(xi, "key") &&
		    phos_verse_parse(module, phos_obj_str(xi, "key"), &l2) &&
		    same_loc(&l2, &loc))
			key = g_strdup(phos_obj_str(xi, "key"));
		else if (have && phos_verse_parse(module, cur.key, &l2) &&
			 same_loc(&l2, &loc))
			key = g_strdup(cur.key);
		else
			key = phos_verse_key(module, &loc);
	}

	b.id = (gchar *)id;
	b.module = (gchar *)module;
	b.key = key;
	b.folder = (gchar *)folder_from_labels(p);
	b.description = xi ? (gchar *)phos_obj_str(xi, "description")
			   : (have ? cur.description : NULL);
	if (b.description && !bounded(b.description, 4096)) {
		desc = g_utf8_validate(b.description, -1, NULL)
			   ? g_utf8_substring(b.description, 0, 1024)
			   : NULL;
		b.description = desc;
	}
	color = b.folder ? label_color(b.folder) : NULL;
	bulk_begin();
	gui_bookmark_put(&b, color);
	if (b.folder && folder_paths)
		g_hash_table_add(folder_paths, g_strdup(b.folder));
	g_free(color);
	g_free(key);
	g_free(desc);
	if (have) {
		g_free(cur.id);
		g_free(cur.folder);
		g_free(cur.module);
		g_free(cur.key);
		g_free(cur.description);
	}
	return PHOS_APPLY_DONE;

ignored:
	if (have) {
		g_free(cur.id);
		g_free(cur.folder);
		g_free(cur.module);
		g_free(cur.key);
		g_free(cur.description);
	}
	return PHOS_APPLY_IGNORED;
}

/* ---------------- bookmarks: marked verses ---------------- */

#define MARKED_SECTION "osisrefmarkedverses"

/* "KJV Gen.1.1" -> module + location */
static gboolean marked_label_parse(const gchar *label, gchar **module,
				   PhosVerseLoc *loc)
{
	const gchar *sp = strchr(label, ' ');
	gchar **parts;
	gboolean ok;

	if (!sp)
		return FALSE;
	parts = g_strsplit(sp + 1, ".", -1);
	ok = g_strv_length(parts) == 3 && atoi(parts[1]) > 0 &&
	     atoi(parts[2]) > 0;
	if (ok) {
		*module = g_strndup(label, sp - label);
		memset(loc, 0, sizeof *loc);
		g_strlcpy(loc->book_osis, parts[0], sizeof loc->book_osis);
		loc->book_idx = phos_book_index(*module, parts[0]);
		loc->chap = atoi(parts[1]);
		loc->v_start = loc->v_end = atoi(parts[2]);
	}
	g_strfreev(parts);
	return ok;
}

static gchar *marked_label(const gchar *module, const PhosVerseLoc *loc)
{
	return g_strdup_printf("%s %s.%d.%d", module ? module : "",
			       loc->book_osis, loc->chap, loc->v_start);
}

static void marked_snapshot(GHashTable *t)
{
	GList *items = xml_get_section_list_items(MARKED_SECTION), *l;

	for (l = items; l && l->next; l = l->next->next) {
		const gchar *label = (const gchar *)l->data;
		const gchar *note = (const gchar *)l->next->data;
		gchar *module = NULL, *id;
		PhosVerseLoc loc;
		JsonObject *o, *xi;

		if (!marked_label_parse(label, &module, &loc))
			continue;
		id = phos_derived_uuid_hex("xiphos-marked", label);
		o = json_object_new();
		json_object_set_string_member(o, "id", id);
		put_loc(o, module, &loc);
		json_object_set_string_member(o, "noteMd", note);
		xi = json_object_new();
		json_object_set_string_member(xi, "src", "marked");
		json_object_set_object_member(o, "xi", xi);
		g_hash_table_insert(t, g_strconcat("bm:", id, NULL),
				    obj_node(o));
		g_free(id);
		g_free(module);
	}
	g_list_free_full(items, g_free);
}

static gboolean marked_touched = FALSE;

static gchar *marked_label_of(JsonNode *payload)
{
	JsonObject *p = json_node_get_object(payload);
	PhosVerseLoc loc;

	if (!get_loc(p, &loc))
		return NULL;
	return marked_label(phos_obj_str(p, "module"), &loc);
}

static PhosApply marked_apply(JsonNode *payload, JsonNode *old)
{
	gchar *label = payload ? marked_label_of(payload) : NULL;
	gchar *old_label = old ? marked_label_of(old) : NULL;

	if (old_label && g_strcmp0(old_label, label) != 0)
		xml_remove_node(MARKED_SECTION, "markedverse", old_label);
	if (label) {
		const gchar *note =
		    phos_obj_str(json_node_get_object(payload), "noteMd");

		xml_set_list_item(MARKED_SECTION, "markedverse", label,
				  (note && *note) ? note : "user content");
	}
	marked_touched = TRUE;
	g_free(label);
	g_free(old_label);
	return (payload && !label) ? PHOS_APPLY_IGNORED : PHOS_APPLY_DONE;
}

/* ---------------- bookmarks: personal commentaries ---------------- */

static gboolean is_personal(SWModule *mod)
{
	const char *drv = mod->getConfigEntry("ModDrv");

	return drv && !strcmp(drv, "RawFiles");
}

static void percomm_snapshot(GHashTable *t)
{
	ModMap::iterator it;

	if (!backend || !backend->get_mgr())
		return;
	for (it = backend->get_mgr()->Modules.begin();
	     it != backend->get_mgr()->Modules.end(); ++it) {
		SWModule *mod = it->second;
		VerseKey *vk;
		SWBuf saved;

		if (!is_personal(mod) ||
		    !(vk = dynamic_cast<VerseKey *>(mod->getKey())))
			continue;
		saved = mod->getKeyText();
		mod->setSkipConsecutiveLinks(true);
		for ((*mod) = TOP; !mod->popError(); (*mod)++) {
			SWBuf raw = mod->getRawEntryBuf();
			PhosVerseLoc loc;
			JsonObject *o, *xi;
			gchar *ref, *id, *text;

			vk = dynamic_cast<VerseKey *>(mod->getKey());
			if (!raw.length() || !vk || vk->getChapter() < 1 ||
			    vk->getVerse() < 1)
				continue;
			memset(&loc, 0, sizeof loc);
			g_strlcpy(loc.book_osis, vk->getOSISBookName(),
				  sizeof loc.book_osis);
			loc.book_idx = phos_book_index(mod->getName(),
						       loc.book_osis);
			loc.chap = vk->getChapter();
			loc.v_start = loc.v_end = vk->getVerse();
			ref = g_strdup_printf("%s %s.%d.%d", mod->getName(),
					      loc.book_osis, loc.chap,
					      loc.v_start);
			id = phos_derived_uuid_hex("xiphos-percomm", ref);
			text = phos_html_to_text(raw.c_str());
			o = json_object_new();
			json_object_set_string_member(o, "id", id);
			put_loc(o, mod->getName(), &loc);
			json_object_set_string_member(o, "noteMd", text);
			xi = json_object_new();
			json_object_set_string_member(xi, "src", "percomm");
			json_object_set_string_member(xi, "noteHtml",
						      raw.c_str());
			json_object_set_object_member(o, "xi", xi);
			g_hash_table_insert(t, g_strconcat("bm:", id, NULL),
					    obj_node(o));
			g_free(text);
			g_free(id);
			g_free(ref);
		}
		mod->setKey(saved.c_str());
	}
}

static gboolean percomm_touched = FALSE;

static void percomm_write(SWModule *mod, const PhosVerseLoc *loc,
			  const gchar *html)
{
	gchar *key = phos_verse_key(mod->getName(), loc);
	SWBuf saved = mod->getKeyText();

	mod->setKey(key);
	if (html)
		mod->setEntry(html);
	else
		mod->deleteEntry();
	mod->setKey(saved.c_str());
	g_free(key);
	percomm_touched = TRUE;
}

static PhosApply percomm_apply(JsonNode *payload, JsonNode *old)
{
	PhosVerseLoc loc, oloc;
	gboolean have_old = FALSE;
	SWModule *omod = NULL;

	if (old) {
		JsonObject *o = json_node_get_object(old);

		omod = get_module(phos_obj_str(o, "module"));
		have_old = omod && is_personal(omod) && get_loc(o, &oloc);
	}
	if (!payload) {
		if (have_old)
			percomm_write(omod, &oloc, NULL);
		return PHOS_APPLY_DONE;
	}

	JsonObject *p = json_node_get_object(payload);
	SWModule *mod = get_module(phos_obj_str(p, "module"));
	const gchar *md = phos_obj_str(p, "noteMd");
	const gchar *html = phos_obj_str(phos_obj_obj(p, "xi"), "noteHtml");
	gchar *write;

	if (!setting_on("sync_percomm") || !mod || !is_personal(mod) ||
	    !get_loc(p, &loc))
		return PHOS_APPLY_IGNORED;
	/* the HTML while it still says what the text says, else the text */
	if (html) {
		gchar *t = phos_html_to_text(html);

		write = g_str_equal(t, md ? md : "") ? g_strdup(html)
						    : phos_text_to_html(md);
		g_free(t);
	} else
		write = phos_text_to_html(md);
	if (have_old && (omod != mod || !same_loc(&oloc, &loc)))
		percomm_write(omod, &oloc, NULL);
	percomm_write(mod, &loc, write);
	g_free(write);
	return PHOS_APPLY_DONE;
}

/* ---------------- bookmarks: the adapter ---------------- */

static const gchar *const bm_owned_tree[] = {
    "id", "kind", "module", "bookOsis", "bookIdx", "chap", "vStart", "vEnd",
    "entryKey", "labelNames", "xi", NULL};
static const gchar *const bm_owned_note[] = {
    "id", "kind", "module", "bookOsis", "bookIdx", "chap", "vStart", "vEnd",
    "entryKey", "noteMd", "xi", NULL};

static GHashTable *bookmark_snapshot(PhosAdapter *a)
{
	GHashTable *t = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
					      (GDestroyNotify)json_node_unref);

	refresh_folder_paths();
	tree_snapshot(t);
	marked_snapshot(t);
	if (setting_on("sync_percomm"))
		percomm_snapshot(t);
	else {
		/* not synced here: the server's copies stay as they are */
		GHashTable *sh = phos_store_shadow_all(phos_sync_store(),
						       "bookmark");
		GHashTableIter it;
		gpointer k, v;

		g_hash_table_iter_init(&it, sh);
		while (g_hash_table_iter_next(&it, &k, &v)) {
			JsonNode *p = ((PhosShadow *)v)->payload;
			const gchar *src = src_of(p);

			if (src && g_str_equal(src, "percomm"))
				g_hash_table_insert(t, g_strdup((gchar *)k),
						    json_node_copy(p));
		}
		g_hash_table_unref(sh);
	}
	return t;
}

static JsonNode *bookmark_overlay(PhosAdapter *a, JsonNode *server,
				  JsonNode *mine)
{
	const gchar *src = src_of(mine);
	gboolean tree = !src || g_str_equal(src, "bm");
	JsonObject *s = server ? json_node_get_object(server) : NULL;
	JsonNode *m = json_node_copy(mine);
	JsonObject *mo = json_node_get_object(m);
	JsonNode *out;
	JsonObject *oo;

	if (s) {
		const gchar *smod = phos_obj_str(s, "module");

		/* the book index differs between clients: keep theirs */
		if (json_object_has_member(s, "bookIdx"))
			json_object_set_member(
			    mo, "bookIdx",
			    json_node_copy(json_object_get_member(s, "bookIdx")));
		/* a bookmark without module got the main Bible here: it
		 * stays without one on the server */
		if (tree && !smod &&
		    !g_strcmp0(phos_obj_str(mo, "module"),
			       settings.MainWindowModule))
			json_object_remove_member(mo, "module");
	}
	if (tree) {
		/* the folder first, then labels others gave it that are
		 * no folder here */
		JsonArray *mine_l = phos_obj_array(mo, "labelNames");
		JsonArray *srv_l = phos_obj_array(s, "labelNames");
		guint i;

		for (i = 0; srv_l && i < json_array_get_length(srv_l); i++) {
			const gchar *n = json_array_get_string_element(srv_l, i);
			gboolean dup = FALSE;
			guint k;

			if (!n || (folder_paths &&
				   g_hash_table_contains(folder_paths, n)))
				continue;
			for (k = 0; k < json_array_get_length(mine_l); k++)
				dup |= !g_strcmp0(
				    json_array_get_string_element(mine_l, k), n);
			if (!dup)
				json_array_add_string_element(mine_l, n);
		}
	}
	out = phos_overlay_owned(server, m, tree ? bm_owned_tree
						 : bm_owned_note);
	json_node_unref(m);
	oo = json_node_get_object(out);
	if (!json_object_has_member(oo, "labelNames"))
		json_object_set_array_member(oo, "labelNames", json_array_new());
	/* the note changed: the desktop's RTF copy no longer matches */
	if (s && g_strcmp0(phos_obj_str(s, "noteMd"),
			   phos_obj_str(oo, "noteMd")) != 0)
		json_object_remove_member(oo, "noteHtml");
	return out;
}

static void bookmark_stamp(PhosAdapter *a, JsonObject *p, JsonObject *server)
{
	gint64 now = g_get_real_time() / G_USEC_PER_SEC;

	json_object_set_int_member(p, "modified", now);
	if (!server || !json_object_has_member(server, "created"))
		json_object_set_int_member(p, "created", now);
}

static PhosApply bookmark_apply(PhosAdapter *a, const gchar *key,
				JsonNode *payload, JsonNode *old)
{
	const gchar *src = src_of(payload ? payload : old);
	const gchar *id = g_str_has_prefix(key, "bm:") ? key + 3 : key;

	if (src && g_str_equal(src, "marked"))
		return marked_apply(payload, old);
	if (src && g_str_equal(src, "percomm"))
		return percomm_apply(payload, old);
	if (!payload) {
		bulk_begin();
		gui_bookmark_remove(id);
		return PHOS_APPLY_DONE;
	}
	return tree_apply(id, json_node_get_object(payload));
}

static void bookmark_finish(PhosAdapter *a)
{
	bulk_end();
	if (marked_touched) {
		marked_touched = FALSE;
		xml_save_settings_doc(settings.fnconfigure);
		if (settings.MainWindowModule && settings.currentverse)
			markedCacheFill(settings.MainWindowModule,
					settings.currentverse);
		main_display_bible(NULL, settings.currentverse);
	}
	if (percomm_touched) {
		percomm_touched = FALSE;
		if (settings.CommWindowModule && settings.currentverse)
			main_display_commentary(settings.CommWindowModule,
						settings.currentverse);
	}
}

static PhosAdapter bookmark_adapter = {
    "bookmark", bookmark_snapshot, bookmark_overlay, bookmark_stamp,
    bookmark_apply, bookmark_finish, bm_owned_tree, 20, FALSE};

/* ---------------- module inventory ---------------- */

static const gchar *const inv_owned[] = {"device", "modules", NULL};

static GHashTable *inventory_snapshot(PhosAdapter *a)
{
	GHashTable *t = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
					      (GDestroyNotify)json_node_unref);
	JsonObject *o = json_object_new();
	JsonArray *mods = json_array_new();
	ModMap::iterator it;
	gchar *name;

	if (backend && backend->get_mgr())
		for (it = backend->get_mgr()->Modules.begin();
		     it != backend->get_mgr()->Modules.end(); ++it) {
			SWModule *mod = it->second;
			JsonObject *m = json_object_new();
			const char *v;

			json_object_set_string_member(m, "name", mod->getName());
			json_object_set_string_member(
			    m, "description",
			    mod->getDescription() ? mod->getDescription() : "");
			v = mod->getConfigEntry("ModDrv");
			json_object_set_string_member(m, "modDrv", v ? v : "");
			v = mod->getConfigEntry("Lang");
			json_object_set_string_member(m, "lang", v ? v : "");
			v = mod->getConfigEntry("Category");
			json_object_set_string_member(m, "category",
						      v ? v : "");
			json_object_set_boolean_member(
			    m, "readingPlan",
			    mod->getConfigEntry(
				"AndBibleProvidesReadingPlan") != NULL);
			json_array_add_object_element(mods, m);
		}
	name = g_strdup_printf("Xiphos (%s)", g_get_host_name());
	json_object_set_string_member(o, "device", name);
	json_object_set_array_member(o, "modules", mods);
	g_free(name);
	g_hash_table_insert(t,
			    g_strconcat("inv:", phos_sync_device_id(), NULL),
			    obj_node(o));
	return t;
}

/* other devices' lists are only read (the modules dialog) */
static PhosApply readonly_apply(PhosAdapter *a, const gchar *key,
				JsonNode *payload, JsonNode *old)
{
	return PHOS_APPLY_DONE;
}

/* only this device's own list */
static gboolean inventory_owns(PhosAdapter *a, const gchar *key)
{
	return g_str_has_prefix(key, "inv:") &&
	       g_str_equal(key + 4, phos_sync_device_id());
}

static PhosAdapter inventory_adapter = {
    "moduleInventory", inventory_snapshot, NULL, NULL, readonly_apply,
    NULL, inv_owned, 50, FALSE, inventory_owns};

/* the cloud's modules: pulled for the catalogue, never pushed (yet) */
static PhosAdapter module_adapter = {
    "module", NULL, NULL, NULL, readonly_apply, NULL, NULL, 60, FALSE};

void phos_mod_info_free(PhosModInfo *m)
{
	if (!m)
		return;
	g_free(m->name);
	g_free(m->description);
	g_free(m->version);
	g_free(m);
}

static gint by_name(gconstpointer a, gconstpointer b)
{
	return g_ascii_strcasecmp(((const PhosModInfo *)a)->name,
				  ((const PhosModInfo *)b)->name);
}

GList *phos_local_modules(void)
{
	GList *out = NULL;
	ModMap::iterator it;

	if (!backend || !backend->get_mgr())
		return NULL;
	for (it = backend->get_mgr()->Modules.begin();
	     it != backend->get_mgr()->Modules.end(); ++it) {
		SWModule *mod = it->second;
		PhosModInfo *m = g_new0(PhosModInfo, 1);
		const char *v = mod->getConfigEntry("Version");

		m->name = g_strdup(mod->getName());
		m->description = g_strdup(mod->getDescription()
					      ? mod->getDescription()
					      : "");
		m->version = g_strdup(v ? v : "");
		out = g_list_prepend(out, m);
	}
	return g_list_sort(out, by_name);
}

void phos_adapters_register(void)
{
	phos_sync_register(&label_adapter);
	phos_sync_register(&bookmark_adapter);
	phos_sync_register(&inventory_adapter);
	phos_sync_register(&module_adapter);
}
