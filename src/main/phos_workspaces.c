/*
 * Xiphos Bible Study Tool
 * phos_workspaces.c - saved sessions as Phos workspaces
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
 * A session saved with File > Save Session (<config>/tabs/<name>) is a
 * workspace ws:<id> {id, name, panels:[…]}: one panel per tab, as the
 * Phos desktop and AndBible know panels (module, kind, bookIndex,
 * chapIndex 0-based, verseIndex 1-based); everything else of the tab is
 * kept in panel.xi.tab, so a round trip changes nothing. Panels are
 * matched by position; what others keep per panel stays.
 *
 * The automatic last-session files (".last_session_*") stay local. A
 * session file changed by a sync takes effect when it is opened next.
 */

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <string.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <libxml/parser.h>
#include <libxml/tree.h>

#include "main/phos_adapters.h"
#include "main/phos_json.h"
#include "main/phos_store.h"
#include "main/phos_sync.h"
#include "main/settings.h"

static const gchar *const ws_owned[] = {"id", "name", "panels", NULL};
static const gchar *const panel_owned[] = {
    "module", "kind", "bookIndex", "chapIndex", "verseIndex", "xi", NULL};

static gchar *tabs_dir(void)
{
	return g_build_filename(settings.gSwordDir, "tabs", NULL);
}

static gboolean sessions_on(void)
{
	gchar *v = phos_sync_get_setting("sync_sessions", "1");
	gboolean on = v && atoi(v) != 0;

	g_free(v);
	return on;
}

static gchar *new_ws_id(void)
{
	gchar *u = phos_uuid();
	GString *hex = g_string_sized_new(32);
	const gchar *c;

	for (c = u; *c; c++)
		if (*c != '-')
			g_string_append_c(hex, g_ascii_tolower(*c));
	g_free(u);
	return g_string_free(hex, FALSE);
}

/* ---------------- session file -> payload ---------------- */

static JsonObject *tab_to_panel(xmlNodePtr tab)
{
	JsonObject *panel = json_object_new();
	JsonObject *xi = json_object_new();
	JsonObject *attrs = json_object_new();
	xmlAttrPtr a;
	xmlChar *mod = xmlGetProp(tab, (const xmlChar *)"text_mod");
	xmlChar *key = xmlGetProp(tab, (const xmlChar *)"text_commentary_key");
	xmlChar *carried = xmlGetProp(tab, (const xmlChar *)"phos_panel");
	PhosVerseLoc loc;

	/* a panel Xiphos cannot show (a commentary panel of another
	 * client) travels unchanged until the tab is saved over */
	if (carried) {
		JsonNode *n = phos_json_parse((const gchar *)carried, -1, NULL);

		xmlFree(carried);
		if (n && JSON_NODE_HOLDS_OBJECT(n)) {
			json_object_unref(panel);
			json_object_unref(xi);
			json_object_unref(attrs);
			if (mod)
				xmlFree(mod);
			if (key)
				xmlFree(key);
			panel = json_object_ref(json_node_get_object(n));
			json_node_unref(n);
			return panel;
		}
		if (n)
			json_node_unref(n);
	}

	for (a = tab->properties; a; a = a->next) {
		xmlChar *v = xmlNodeListGetString(tab->doc, a->children, 1);

		json_object_set_string_member(attrs, (const gchar *)a->name,
					      v ? (const gchar *)v : "");
		if (v)
			xmlFree(v);
	}
	/* the tab shows a stand-in for a module not installed here: the
	 * workspace keeps naming the original */
	if (json_object_has_member(attrs, "phos_module")) {
		if (mod)
			xmlFree(mod);
		mod = xmlStrdup((const xmlChar *)phos_obj_str(attrs,
							      "phos_module"));
		json_object_set_string_member(attrs, "text_mod",
					      (const gchar *)mod);
		json_object_remove_member(attrs, "phos_module");
	}
	json_object_set_string_member(panel, "module",
				      mod ? (const gchar *)mod : "");
	json_object_set_string_member(panel, "kind", "Bible");
	if (mod && key && phos_verse_parse((const gchar *)mod,
					   (const gchar *)key, &loc)) {
		json_object_set_int_member(panel, "bookIndex",
					   MAX(loc.book_idx, 0));
		json_object_set_int_member(panel, "chapIndex", loc.chap - 1);
		json_object_set_int_member(panel, "verseIndex", loc.v_start);
	} else {
		json_object_set_int_member(panel, "bookIndex", 0);
		json_object_set_int_member(panel, "chapIndex", 0);
		json_object_set_int_member(panel, "verseIndex", 1);
	}
	json_object_set_object_member(xi, "tab", attrs);
	json_object_set_object_member(panel, "xi", xi);
	if (mod)
		xmlFree(mod);
	if (key)
		xmlFree(key);
	return panel;
}

static JsonArray *read_session(const gchar *path)
{
	xmlDocPtr doc = xmlReadFile(path, NULL, XML_PARSE_NOBLANKS);
	xmlNodePtr root, sec, tab;
	JsonArray *panels;

	if (!doc)
		return NULL;
	panels = json_array_new();
	root = xmlDocGetRootElement(doc);
	for (sec = root ? root->children : NULL; sec; sec = sec->next) {
		if (sec->type != XML_ELEMENT_NODE ||
		    xmlStrcmp(sec->name, (const xmlChar *)"tabs"))
			continue;
		for (tab = sec->children; tab; tab = tab->next)
			if (tab->type == XML_ELEMENT_NODE &&
			    !xmlStrcmp(tab->name, (const xmlChar *)"tab"))
				json_array_add_object_element(panels,
							      tab_to_panel(tab));
	}
	xmlFreeDoc(doc);
	return panels;
}

static GHashTable *ws_snapshot(PhosAdapter *a)
{
	GHashTable *t = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
					      (GDestroyNotify)json_node_unref);
	PhosStore *st = phos_sync_store();
	gchar *dir = tabs_dir();
	GDir *d;
	const gchar *name;

	if (!sessions_on()) {
		/* not synced here: the server's copies stay as they are */
		GHashTable *sh = phos_store_shadow_all(st, "workspace");
		GHashTableIter it;
		gpointer k, v;

		g_hash_table_iter_init(&it, sh);
		while (g_hash_table_iter_next(&it, &k, &v))
			g_hash_table_insert(t, g_strdup(k),
					    json_node_copy(((PhosShadow *)v)
							       ->payload));
		g_hash_table_unref(sh);
		g_free(dir);
		return t;
	}

	d = g_dir_open(dir, 0, NULL);
	while (d && (name = g_dir_read_name(d))) {
		gchar *path, *id;
		JsonArray *panels;
		JsonObject *o;
		JsonNode *n;

		if (name[0] == '.')
			continue;
		path = g_build_filename(dir, name, NULL);
		panels = g_file_test(path, G_FILE_TEST_IS_REGULAR)
			     ? read_session(path)
			     : NULL;
		g_free(path);
		if (!panels)
			continue;
		id = phos_store_ws_id(st, name);
		if (!id) {
			id = new_ws_id();
			phos_store_ws_set(st, name, id);
		}
		o = json_object_new();
		json_object_set_string_member(o, "id", id);
		json_object_set_string_member(o, "name", name);
		json_object_set_array_member(o, "panels", panels);
		n = json_node_new(JSON_NODE_OBJECT);
		json_node_take_object(n, o);
		g_hash_table_insert(t, g_strconcat("ws:", id, NULL), n);
		g_free(id);
	}
	if (d)
		g_dir_close(d);
	g_free(dir);
	return t;
}

/* panel by panel: mine over the server's panel at the same position,
 * while it shows the same module */
static gchar *safe_name(const gchar *name);

static JsonNode *ws_overlay(PhosAdapter *a, JsonNode *server, JsonNode *mine)
{
	JsonNode *out = phos_overlay_owned(server, mine, ws_owned);
	JsonObject *oo = json_node_get_object(out);
	const gchar *sname = server ? phos_obj_str(json_node_get_object(server),
						   "name")
				    : NULL;
	const gchar *mname = phos_obj_str(json_node_get_object(mine), "name");
	JsonArray *mp = phos_obj_array(json_node_get_object(mine), "panels");
	JsonArray *sp = server ? phos_obj_array(json_node_get_object(server),
						"panels")
			       : NULL;
	JsonArray *panels = json_array_new();
	guint i;

	for (i = 0; mp && i < json_array_get_length(mp); i++) {
		JsonNode *m = json_array_get_element(mp, i);
		JsonNode *s = (sp && i < json_array_get_length(sp))
				  ? json_array_get_element(sp, i)
				  : NULL;
		JsonObject *mo = json_node_get_object(m);
		JsonObject *so = (s && JSON_NODE_HOLDS_OBJECT(s))
				     ? json_node_get_object(s)
				     : NULL;
		gboolean match =
		    so && !g_strcmp0(phos_obj_str(so, "module"),
				     phos_obj_str(mo, "module")) &&
		    !g_strcmp0(phos_obj_str(so, "kind"),
			       phos_obj_str(mo, "kind"));

		json_array_add_element(panels,
				       phos_overlay_owned(match ? s : NULL, m,
							  panel_owned));
	}
	json_object_set_array_member(oo, "panels", panels);
	if (sname && mname && g_strcmp0(sname, mname) != 0) {
		/* a name this system cannot use as a file name is not a
		 * rename made here */
		gchar *fs = safe_name(sname);

		if (!g_strcmp0(fs, mname))
			json_object_set_string_member(oo, "name", sname);
		g_free(fs);
	}
	return out;
}

/* ---------------- payload -> session file ---------------- */

static void add_tab(xmlNodePtr section, JsonObject *panel)
{
	xmlNodePtr tab = xmlNewChild(section, NULL, (const xmlChar *)"tab",
				     NULL);
	JsonObject *attrs = phos_obj_obj(phos_obj_obj(panel, "xi"), "tab");
	const gchar *module = phos_obj_str(panel, "module");
	const gchar *old_key = phos_obj_str(attrs, "text_commentary_key");
	gint book = (gint)phos_obj_int(panel, "bookIndex", 0);
	PhosVerseLoc loc = {{0}}, l2;
	const gchar *osis;
	gchar *key = NULL;
	GList *names, *l;
	static const gchar *defaults[][2] = {
	    {"commentary_mod", ""}, {"dictlex_mod", ""}, {"book_mod", ""},
	    {"dictlex_key", ""}, {"book_offset", "0"}, {"comm_showing", "yes"},
	    {"showtexts", "yes"}, {"showpreview", "yes"}, {"showcomms", "yes"},
	    {"showdicts", "yes"}, {"showparallel", "no"}};
	guint i;
	const gchar *kind = phos_obj_str(panel, "kind");

	if (kind && g_strcmp0(kind, "Bible") != 0) {
		JsonNode *n = json_node_new(JSON_NODE_OBJECT);
		gchar *text;

		json_node_set_object(n, panel);
		text = phos_json_canonical(n);
		xmlNewProp(tab, (const xmlChar *)"phos_panel",
			   (const xmlChar *)text);
		g_free(text);
		json_node_unref(n);
		attrs = NULL;
		module = NULL;
		book = -1;
	}

	if (!phos_module_is_verse_keyed(module))
		module = phos_obj_str(attrs, "text_mod");
	if (module && *module && !phos_module_is_verse_keyed(module)) {
		/* not installed here: a stand-in, the original noted */
		xmlNewProp(tab, (const xmlChar *)"phos_module",
			   (const xmlChar *)module);
		module = settings.MainWindowModule;
	}
	if (!phos_module_is_verse_keyed(module))
		module = settings.MainWindowModule;

	osis = book >= 0 ? phos_book_osis(module, book) : NULL;
	if (osis) {
		g_strlcpy(loc.book_osis, osis, sizeof loc.book_osis);
		loc.book_idx = book;
		loc.chap = (gint)phos_obj_int(panel, "chapIndex", 0) + 1;
		loc.v_start = loc.v_end =
		    (gint)phos_obj_int(panel, "verseIndex", 1);
		/* keep the key as written while it still says the same */
		if (old_key && phos_verse_parse(module, old_key, &l2) &&
		    g_str_equal(l2.book_osis, loc.book_osis) &&
		    l2.chap == loc.chap && l2.v_start == loc.v_start)
			key = g_strdup(old_key);
		else
			key = phos_verse_key(module, &loc);
	} else if (old_key)
		key = g_strdup(old_key);

	xmlNewProp(tab, (const xmlChar *)"text_mod",
		   (const xmlChar *)(module ? module : ""));
	for (i = 0; i < G_N_ELEMENTS(defaults); i++) {
		const gchar *v = phos_obj_str(attrs, defaults[i][0]);

		xmlNewProp(tab, (const xmlChar *)defaults[i][0],
			   (const xmlChar *)(v ? v : defaults[i][1]));
	}
	xmlNewProp(tab, (const xmlChar *)"text_commentary_key",
		   (const xmlChar *)(key ? key : ""));
	/* anything else a later Xiphos wrote */
	names = attrs ? json_object_get_members(attrs) : NULL;
	for (l = names; l; l = l->next) {
		const gchar *n = l->data;

		if (!xmlHasProp(tab, (const xmlChar *)n))
			xmlNewProp(tab, (const xmlChar *)n,
				   (const xmlChar *)phos_obj_str(attrs, n));
	}
	g_list_free(names);
	g_free(key);
}

static gboolean write_session(const gchar *path, JsonArray *panels)
{
	xmlDocPtr doc = xmlNewDoc((const xmlChar *)"1.0");
	xmlNodePtr root = xmlNewNode(NULL, (const xmlChar *)"Xiphos_Tabs");
	xmlNodePtr section;
	guint i;
	int r;

	xmlNewProp(root, (const xmlChar *)"Version", (const xmlChar *)VERSION);
	xmlDocSetRootElement(doc, root);
	section = xmlNewChild(root, NULL, (const xmlChar *)"tabs", NULL);
	for (i = 0; panels && i < json_array_get_length(panels); i++) {
		JsonNode *p = json_array_get_element(panels, i);

		if (JSON_NODE_HOLDS_OBJECT(p))
			add_tab(section, json_node_get_object(p));
	}
	r = xmlSaveFormatFile(path, doc, 1);
	xmlFreeDoc(doc);
	return r >= 0;
}

/* a workspace name from elsewhere as a plain file name in the tabs
 * directory: no separators or characters Windows refuses, no control
 * characters, no leading dot (local-only files), bounded length */
static gchar *safe_name(const gchar *name)
{
	gchar *base, *c;

	if (!name || !*name || !g_utf8_validate(name, -1, NULL))
		return g_strdup("Phos");
	base = g_utf8_substring(name, 0, MIN(g_utf8_strlen(name, -1), 80));
	g_strdelimit(base, "/\\:*?\"<>|", '_');
	for (c = base; *c; c++)
		if ((guchar)*c < 0x20 || *c == 0x7f)
			*c = '_';
	g_strstrip(base);
	if (!*base || base[0] == '.') {
		gchar *t = g_strconcat("_", base, NULL);

		g_free(base);
		base = t;
	}
	return base;
}

/* a file name for a workspace named elsewhere, not yet in use */
static gchar *file_for(const gchar *name, const gchar *dir)
{
	gchar *base = safe_name(name);
	gchar *path;
	gint n = 1;

	path = g_build_filename(dir, base, NULL);
	while (g_file_test(path, G_FILE_TEST_EXISTS)) {
		gchar *alt = g_strdup_printf("%s (%d)", base, ++n);

		g_free(path);
		path = g_build_filename(dir, alt, NULL);
		g_free(base);
		base = alt;
	}
	g_free(path);
	return base;
}

static PhosApply ws_apply(PhosAdapter *a, const gchar *key, JsonNode *payload,
			  JsonNode *old)
{
	PhosStore *st = phos_sync_store();
	const gchar *id = key + strlen("ws:");
	gchar *dir = tabs_dir();
	gchar *file = phos_store_ws_file(st, id);
	gchar *path;
	JsonObject *p;
	const gchar *name;

	if (!sessions_on()) {
		g_free(dir);
		g_free(file);
		return PHOS_APPLY_IGNORED;
	}
	if (!payload) {
		if (file) {
			path = g_build_filename(dir, file, NULL);
			g_unlink(path);
			g_free(path);
			phos_store_ws_remove(st, id);
		}
		g_free(dir);
		g_free(file);
		return PHOS_APPLY_DONE;
	}

	p = json_node_get_object(payload);
	name = phos_obj_str(p, "name");
	g_mkdir_with_parents(dir, 0700);
	if (file && name) {
		gchar *want = safe_name(name);

		if (g_strcmp0(file, name) != 0 && g_strcmp0(file, want) != 0) {
			/* renamed elsewhere */
			gchar *to = g_build_filename(dir, want, NULL);

			if (!g_file_test(to, G_FILE_TEST_EXISTS)) {
				path = g_build_filename(dir, file, NULL);
				if (g_rename(path, to) == 0) {
					g_free(file);
					file = g_strdup(want);
				}
				g_free(path);
			}
			g_free(to);
		}
		g_free(want);
	}
	if (!file)
		file = file_for(name, dir);
	path = g_build_filename(dir, file, NULL);
	write_session(path, phos_obj_array(p, "panels"));
	phos_store_ws_set(st, file, id);
	g_free(path);
	g_free(file);
	g_free(dir);
	return PHOS_APPLY_DONE;
}

static PhosAdapter ws_adapter = {
    "workspace", ws_snapshot, ws_overlay, NULL, ws_apply, NULL, ws_owned,
    30, FALSE, NULL};

void phos_workspaces_register(void)
{
	phos_sync_register(&ws_adapter);
}
