/*
 * Xiphos Bible Study Tool
 * phos_sync_ui.c - user interface of the Phos-Nextcloud sync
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
#include <stdlib.h>
#include <glib/gi18n.h>
#include <gtk/gtk.h>

#include "gui/dialog.h"
#include "gui/phos_sync_ui.h"
#include "gui/utilities.h"
#include "gui/widgets.h"

#include "main/phos_adapters.h"
#include "main/phos_credentials.h"
#include "main/phos_http.h"
#include "main/phos_json.h"
#include "main/phos_store.h"
#include "main/phos_sync.h"
#include "main/settings.h"
#include "main/xml.h"

/* the preferences page, while it is open */
static GtkWidget *status_label = NULL;
static GtkWidget *password_entry = NULL;

/* ---------------- running a sync ---------------- */

static void run_sync(gboolean interactive, gboolean allow_mass_delete);

/* gui_generic_warning takes markup */
static void warn(const gchar *text)
{
	gchar *esc = g_markup_escape_text(text, -1);

	gui_generic_warning(esc);
	g_free(esc);
}

static gchar *status_text(void)
{
	PhosStore *st;
	gint64 last;
	gint left;
	gchar *when, *text;

	if (!phos_sync_configured())
		return g_strdup(_("Not set up."));
	st = phos_sync_store();
	if (!st)
		return g_strdup("");
	last = phos_store_get_meta_int(st, "lastSync", 0);
	left = phos_store_outbox_count(st);
	if (last) {
		GDateTime *dt = g_date_time_new_from_unix_local(last);

		when = g_date_time_format(dt, "%x %X");
		g_date_time_unref(dt);
	} else
		when = g_strdup(_("never"));
	text = left ? g_strdup_printf(_("Last sync: %s; %d change(s) waiting."),
				      when, left)
		    : g_strdup_printf(_("Last sync: %s."), when);
	g_free(when);
	return text;
}

static void update_status(const gchar *extra)
{
	gchar *s, *t;

	if (!status_label)
		return;
	s = status_text();
	t = extra ? g_strdup_printf("%s\n%s", s, extra) : g_strdup(s);
	gtk_label_set_text(GTK_LABEL(status_label), t);
	g_free(s);
	g_free(t);
}

static void on_mass_delete_response(GtkDialog *d, gint response,
				    gpointer interactive)
{
	gtk_widget_destroy(GTK_WIDGET(d));
	if (response == GTK_RESPONSE_YES)
		run_sync(GPOINTER_TO_INT(interactive), TRUE);
}

/* many items gone here at once: ask before they go everywhere */
static void ask_mass_delete(GHashTable *held, gboolean interactive)
{
	GHashTableIter it;
	gpointer k, v;
	guint n = 0;
	GtkWidget *d;

	g_hash_table_iter_init(&it, held);
	while (g_hash_table_iter_next(&it, &k, &v))
		n += GPOINTER_TO_UINT(v);
	d = gtk_message_dialog_new(
	    GTK_WINDOW(widgets.app), GTK_DIALOG_DESTROY_WITH_PARENT,
	    GTK_MESSAGE_QUESTION, GTK_BUTTONS_YES_NO,
	    _("%u items were removed here since the last sync.\n"
	      "Remove them in the Nextcloud as well (and so on your other "
	      "devices)?"),
	    n);
	gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_NO);
	g_signal_connect(d, "response", G_CALLBACK(on_mass_delete_response),
			 GINT_TO_POINTER(interactive));
	gtk_widget_show(d);
}

static void on_sync_done(PhosSyncResult *r, gpointer data)
{
	gboolean interactive = GPOINTER_TO_INT(data);
	gchar *msg;

	if (!r->ok) {
		msg = g_strdup_printf(_("Nextcloud sync failed: %s"),
				      r->error ? r->error : "?");
		gui_set_statusbar(msg);
		update_status(msg);
		if (interactive || r->auth_failed)
			warn(msg);
		g_free(msg);
		return;
	}
	if (r->conflicts)
		msg = g_strdup_printf(
		    _("Nextcloud sync: %d sent, %d received, %d conflict(s) to "
		      "resolve in the Phos web app."),
		    r->pushed, r->pulled, r->conflicts);
	else
		msg = g_strdup_printf(_("Nextcloud sync: %d sent, %d received."),
				      r->pushed, r->pulled);
	gui_set_statusbar(msg);
	update_status(NULL);
	g_free(msg);

	if (r->held_deletes && g_hash_table_size(r->held_deletes))
		ask_mass_delete(r->held_deletes, interactive);
}

static gboolean run_later(gpointer data)
{
	run_sync(GPOINTER_TO_INT(data), FALSE);
	return G_SOURCE_REMOVE;
}

static void run_sync(gboolean interactive, gboolean allow_mass_delete)
{
	if (phos_sync_running()) {
		if (interactive)
			gui_set_statusbar(_("Nextcloud sync is already running."));
		return;
	}
	if (!phos_sync_configured()) {
		if (interactive)
			warn(
			    _("Nextcloud sync is not set up yet.\nSee "
			      "Edit > Preferences > General > Nextcloud Sync."));
		return;
	}
	gui_set_statusbar(_("Syncing with Nextcloud..."));
	update_status(_("Syncing..."));
	phos_sync_start(PHOS_SYNC_FULL, allow_mass_delete, on_sync_done,
			GINT_TO_POINTER(interactive));
}

static void on_sync_activate(GtkMenuItem *item, gpointer data)
{
	run_sync(TRUE, FALSE);
}

static gboolean setting_on(const gchar *item, gboolean dflt)
{
	gchar *v = phos_sync_get_setting(item, dflt ? "1" : "0");
	gboolean on = v && atoi(v) != 0;

	g_free(v);
	return on;
}

void gui_phos_sync_init(void)
{
	phos_adapters_register();
	phos_workspaces_register();
	if (phos_sync_configured() && setting_on("sync_startup", TRUE))
		/* a moment after start, when the window is drawn */
		g_timeout_add_seconds(2, run_later, GINT_TO_POINTER(FALSE));
}

void gui_phos_sync_at_exit(void)
{
	if (phos_sync_configured() && setting_on("sync_exit", TRUE) &&
	    !phos_sync_running()) {
		PhosSyncResult *r =
		    phos_sync_run_blocking(PHOS_SYNC_PUSH_ONLY, 5);

		if (r && !r->ok)
			g_message("phos-sync at exit: %s",
				  r->error ? r->error : "failed");
		phos_sync_result_free(r);
	}
	if (!phos_sync_running())
		phos_sync_shutdown();
}

/* ---------------- modules: local vs. cloud ---------------- */

enum {
	MCOL_NAME,
	MCOL_DESC,
	MCOL_HERE,
	MCOL_CLOUD,
	MCOL_OTHERS,
	MCOL_N
};

/* "Description=…" of a module record's conf text */
static gchar *conf_value(const gchar *conf, const gchar *key)
{
	gchar **lines;
	gchar *v = NULL;
	gint i;
	gsize kl = strlen(key);

	if (!conf)
		return NULL;
	lines = g_strsplit(conf, "\n", -1);
	for (i = 0; lines[i] && !v; i++)
		if (!strncmp(lines[i], key, kl) && lines[i][kl] == '=')
			v = g_strstrip(g_strdup(lines[i] + kl + 1));
	g_strfreev(lines);
	return v;
}

typedef struct
{
	gchar *description;
	gchar *local_version;
	gchar *cloud_version;
	gboolean here, cloud;
	GString *others;
} ModRow;

static void mod_row_free(ModRow *m)
{
	g_free(m->description);
	g_free(m->local_version);
	g_free(m->cloud_version);
	if (m->others)
		g_string_free(m->others, TRUE);
	g_free(m);
}

static ModRow *row_for(GHashTable *rows, const gchar *name)
{
	ModRow *m = g_hash_table_lookup(rows, name);

	if (!m) {
		m = g_new0(ModRow, 1);
		g_hash_table_insert(rows, g_strdup(name), m);
	}
	return m;
}

static GtkListStore *build_module_store(void)
{
	GtkListStore *ls = gtk_list_store_new(MCOL_N, G_TYPE_STRING,
					      G_TYPE_STRING, G_TYPE_STRING,
					      G_TYPE_STRING, G_TYPE_STRING);
	GHashTable *rows = g_hash_table_new_full(
	    g_str_hash, g_str_equal, g_free, (GDestroyNotify)mod_row_free);
	PhosStore *st = phos_sync_store();
	GList *local = phos_local_modules(), *l, *names;
	GHashTable *t;
	GHashTableIter it;
	gpointer k, v;
	gchar *own = g_strconcat("inv:", phos_sync_device_id(), NULL);

	for (l = local; l; l = l->next) {
		PhosModInfo *mi = l->data;
		ModRow *m = row_for(rows, mi->name);

		m->here = TRUE;
		m->description = g_strdup(mi->description);
		m->local_version = g_strdup(mi->version);
	}
	g_list_free_full(local, (GDestroyNotify)phos_mod_info_free);

	/* the cloud's modules: the module records pulled */
	t = st ? phos_store_shadow_all(st, "module") : NULL;
	if (t) {
		g_hash_table_iter_init(&it, t);
		while (g_hash_table_iter_next(&it, &k, &v)) {
			JsonNode *p = ((PhosShadow *)v)->payload;
			JsonObject *o = p && JSON_NODE_HOLDS_OBJECT(p)
					    ? json_node_get_object(p)
					    : NULL;
			const gchar *key = k;
			const gchar *name = phos_obj_str(o, "name");
			ModRow *m;

			if (!name && g_str_has_prefix(key, "module:"))
				name = key + 7;
			if (!name)
				continue;
			m = row_for(rows, name);
			m->cloud = TRUE;
			m->cloud_version = g_strdup(phos_obj_str(o, "version"));
			if (!m->description)
				m->description =
				    conf_value(phos_obj_str(o, "conf"),
					       "Description");
		}
		g_hash_table_unref(t);
	}

	/* what the other devices have installed */
	t = st ? phos_store_shadow_all(st, "moduleInventory") : NULL;
	if (t) {
		g_hash_table_iter_init(&it, t);
		while (g_hash_table_iter_next(&it, &k, &v)) {
			JsonNode *p = ((PhosShadow *)v)->payload;
			JsonObject *o = p && JSON_NODE_HOLDS_OBJECT(p)
					    ? json_node_get_object(p)
					    : NULL;
			JsonArray *mods = phos_obj_array(o, "modules");
			const gchar *dev = phos_obj_str(o, "device");
			guint i;

			if (g_str_equal((gchar *)k, own) || !mods)
				continue;
			for (i = 0; i < json_array_get_length(mods); i++) {
				JsonNode *e = json_array_get_element(mods, i);
				JsonObject *mo = JSON_NODE_HOLDS_OBJECT(e)
						     ? json_node_get_object(e)
						     : NULL;
				const gchar *name = phos_obj_str(mo, "name");
				ModRow *m;

				if (!name)
					continue;
				m = row_for(rows, name);
				if (!m->description)
					m->description = g_strdup(
					    phos_obj_str(mo, "description"));
				if (!m->others)
					m->others = g_string_new(NULL);
				if (m->others->len)
					g_string_append(m->others, ", ");
				g_string_append(m->others,
						dev ? dev : (gchar *)k);
			}
		}
		g_hash_table_unref(t);
	}

	names = g_list_sort(g_hash_table_get_keys(rows),
			    (GCompareFunc)g_ascii_strcasecmp);
	for (l = names; l; l = l->next) {
		ModRow *m = g_hash_table_lookup(rows, l->data);
		GtkTreeIter iter;
		gchar *cloud;

		if (!m->cloud)
			cloud = g_strdup("");
		else if (m->here && m->cloud_version && m->local_version &&
			 *m->cloud_version &&
			 g_strcmp0(m->cloud_version, m->local_version))
			cloud = g_strdup_printf(_("yes (version %s)"),
						m->cloud_version);
		else
			cloud = g_strdup(_("yes"));
		gtk_list_store_append(ls, &iter);
		gtk_list_store_set(ls, &iter, MCOL_NAME, l->data, MCOL_DESC,
				   m->description ? m->description : "",
				   MCOL_HERE, m->here ? _("yes") : "",
				   MCOL_CLOUD, cloud, MCOL_OTHERS,
				   m->others ? m->others->str : "", -1);
		g_free(cloud);
	}
	g_list_free(names);
	g_hash_table_unref(rows);
	g_free(own);
	return ls;
}

static void add_text_column(GtkTreeView *tv, const gchar *title, gint col,
			    gboolean expand)
{
	GtkCellRenderer *r = gtk_cell_renderer_text_new();
	GtkTreeViewColumn *c =
	    gtk_tree_view_column_new_with_attributes(title, r, "text", col,
						     NULL);

	if (expand) {
		g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_END, NULL);
		gtk_tree_view_column_set_expand(c, TRUE);
	}
	gtk_tree_view_column_set_sort_column_id(c, col);
	gtk_tree_view_column_set_resizable(c, TRUE);
	gtk_tree_view_append_column(tv, c);
}

static void show_modules_dialog(void)
{
	GtkWidget *d = gtk_dialog_new_with_buttons(
	    _("Nextcloud Modules"), GTK_WINDOW(widgets.app),
	    GTK_DIALOG_DESTROY_WITH_PARENT, _("_Close"), GTK_RESPONSE_CLOSE,
	    NULL);
	GtkWidget *box = gtk_dialog_get_content_area(GTK_DIALOG(d));
	GtkWidget *note, *sw, *tv;
	GtkListStore *ls = build_module_store();

	note = gtk_label_new(
	    _("Modules installed here, stored in your Nextcloud (by Phos "
	      "devices), and installed on your other devices. Up to date as "
	      "of the last sync."));
	gtk_label_set_line_wrap(GTK_LABEL(note), TRUE);
	gtk_label_set_xalign(GTK_LABEL(note), 0);
	gtk_box_pack_start(GTK_BOX(box), note, FALSE, FALSE, 6);

	tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(ls));
	g_object_unref(ls);
	add_text_column(GTK_TREE_VIEW(tv), _("Module"), MCOL_NAME, FALSE);
	add_text_column(GTK_TREE_VIEW(tv), _("Description"), MCOL_DESC, TRUE);
	add_text_column(GTK_TREE_VIEW(tv), _("Here"), MCOL_HERE, FALSE);
	add_text_column(GTK_TREE_VIEW(tv), _("In the Nextcloud"), MCOL_CLOUD,
			FALSE);
	add_text_column(GTK_TREE_VIEW(tv), _("On other devices"), MCOL_OTHERS,
			TRUE);
	gtk_tree_view_set_search_column(GTK_TREE_VIEW(tv), MCOL_NAME);

	sw = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw),
				       GTK_POLICY_AUTOMATIC,
				       GTK_POLICY_AUTOMATIC);
	gtk_container_add(GTK_CONTAINER(sw), tv);
	gtk_box_pack_start(GTK_BOX(box), sw, TRUE, TRUE, 0);
	gtk_window_set_default_size(GTK_WINDOW(d), 760, 480);
	g_signal_connect(d, "response", G_CALLBACK(gtk_widget_destroy), NULL);
	gtk_widget_show_all(d);
}

static void on_modules_activate(GtkMenuItem *item, gpointer data)
{
	show_modules_dialog();
}

/* ---------------- menus ---------------- */

static void insert_after(GtkBuilder *b, const gchar *menu_id,
			 const gchar *after_id, GtkWidget *item)
{
	GtkWidget *menu = GTK_WIDGET(gtk_builder_get_object(b, menu_id));
	GObject *after = gtk_builder_get_object(b, after_id);
	GList *children, *l;
	gint pos = -1, i;

	if (!menu) {
		/* the menu was rearranged: nothing to hang the item on */
		g_object_ref_sink(item);
		g_object_unref(item);
		return;
	}
	children = gtk_container_get_children(GTK_CONTAINER(menu));
	for (l = children, i = 0; l; l = l->next, i++)
		if (G_OBJECT(l->data) == after)
			pos = i + 1;
	g_list_free(children);
	gtk_menu_shell_insert(GTK_MENU_SHELL(menu), item, pos);
	gtk_widget_show(item);
}

void gui_phos_sync_add_menu_items(GtkBuilder *menus)
{
	GtkWidget *sync = gtk_menu_item_new_with_mnemonic(
	    _("S_ync with Nextcloud"));
	GtkWidget *mods = gtk_menu_item_new_with_mnemonic(
	    _("Nextcloud _Modules..."));

	g_signal_connect(sync, "activate", G_CALLBACK(on_sync_activate),
			 NULL);
	g_signal_connect(mods, "activate", G_CALLBACK(on_modules_activate),
			 NULL);
	insert_after(menus, "menuitem4_menu", "save_session", sync);
	insert_after(menus, "menuitem5_menu", "module_manager", mods);
}

/* ---------------- preferences page ---------------- */

static void on_check_toggled(GtkToggleButton *b, gpointer item)
{
	phos_sync_set_setting(item, gtk_toggle_button_get_active(b) ? "1"
								    : "0");
	update_status(NULL);
}

static void on_entry_changed(GtkEditable *e, gpointer item)
{
	phos_sync_set_setting(item, gtk_entry_get_text(GTK_ENTRY(e)));
}

static void save_password(void)
{
	gchar *server, *user;
	const gchar *pw;
	GError *err = NULL;

	if (!password_entry)
		return;
	pw = gtk_entry_get_text(GTK_ENTRY(password_entry));
	if (!*pw)
		return;
	server = phos_sync_get_setting("server", "");
	user = phos_sync_get_setting("user", "");
	if (!phos_credentials_save(server, user, pw, &err)) {
		update_status(err->message);
		g_error_free(err);
	}
	g_free(server);
	g_free(user);
}

static gboolean on_password_focus_out(GtkWidget *w, GdkEvent *e, gpointer d)
{
	save_password();
	return FALSE;
}

static void on_sync_now_clicked(GtkButton *b, gpointer d)
{
	save_password();
	xml_save_settings_doc(settings.fnconfigure);
	run_sync(TRUE, FALSE);
}

static void on_page_destroy(GtkWidget *w, gpointer d)
{
	save_password();
	status_label = NULL;
	password_entry = NULL;
}

static GtkWidget *add_check(GtkGrid *g, gint row, const gchar *label,
			    const gchar *item, gboolean dflt)
{
	GtkWidget *c = gtk_check_button_new_with_mnemonic(label);

	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(c),
				     setting_on(item, dflt));
	g_signal_connect(c, "toggled", G_CALLBACK(on_check_toggled),
			 (gpointer)item);
	gtk_grid_attach(g, c, 0, row, 2, 1);
	return c;
}

static GtkWidget *add_entry(GtkGrid *g, gint row, const gchar *label,
			    const gchar *item, const gchar *placeholder)
{
	GtkWidget *l = gtk_label_new_with_mnemonic(label);
	GtkWidget *e = gtk_entry_new();
	gchar *v = item ? phos_sync_get_setting(item, "") : NULL;

	gtk_label_set_xalign(GTK_LABEL(l), 0);
	gtk_label_set_mnemonic_widget(GTK_LABEL(l), e);
	if (v)
		gtk_entry_set_text(GTK_ENTRY(e), v);
	g_free(v);
	gtk_entry_set_placeholder_text(GTK_ENTRY(e), placeholder);
	gtk_widget_set_hexpand(e, TRUE);
	if (item)
		g_signal_connect(e, "changed", G_CALLBACK(on_entry_changed),
				 (gpointer)item);
	gtk_grid_attach(g, l, 0, row, 1, 1);
	gtk_grid_attach(g, e, 1, row, 1, 1);
	return e;
}

GtkWidget *gui_phos_sync_prefs_page(void)
{
	GtkWidget *grid = gtk_grid_new();
	GtkGrid *g = GTK_GRID(grid);
	GtkWidget *intro, *button;
	gchar *server, *user, *pw;
	gint row = 0;

	gtk_container_set_border_width(GTK_CONTAINER(grid), 12);
	gtk_grid_set_row_spacing(g, 6);
	gtk_grid_set_column_spacing(g, 12);

	intro = gtk_label_new(
	    _("Keep bookmarks, marked verses, personal commentary notes and "
	      "saved sessions in step with a Nextcloud running the Phos app, "
	      "and so with Phos and AndBible on your other devices. Use an "
	      "app password (Nextcloud: Settings > Security)."));
	gtk_label_set_line_wrap(GTK_LABEL(intro), TRUE);
	gtk_label_set_max_width_chars(GTK_LABEL(intro), 60);
	gtk_label_set_xalign(GTK_LABEL(intro), 0);
	gtk_grid_attach(g, intro, 0, row++, 2, 1);

	add_check(g, row++, _("_Sync with Nextcloud"), "enabled", FALSE);
	add_entry(g, row++, _("Ser_ver:"), "server",
		  "https://cloud.example.org");
	add_entry(g, row++, _("_User:"), "user", "");
	password_entry = add_entry(g, row++, _("App _password:"), NULL, "");
	gtk_entry_set_visibility(GTK_ENTRY(password_entry), FALSE);
	gtk_entry_set_input_purpose(GTK_ENTRY(password_entry),
				    GTK_INPUT_PURPOSE_PASSWORD);
	server = phos_sync_get_setting("server", "");
	user = phos_sync_get_setting("user", "");
	pw = phos_credentials_load(server, user);
	if (pw) {
		gtk_entry_set_text(GTK_ENTRY(password_entry), pw);
		memset(pw, 0, strlen(pw));
		g_free(pw);
	}
	g_free(server);
	g_free(user);
	g_signal_connect(password_entry, "focus-out-event",
			 G_CALLBACK(on_password_focus_out), NULL);

	add_check(g, row++, _("Sync at s_tartup"), "sync_startup", TRUE);
	add_check(g, row++, _("Send changes when _quitting"), "sync_exit",
		  TRUE);
	add_check(g, row++, _("Include personal _commentary notes"),
		  "sync_percomm", TRUE);
	add_check(g, row++, _("Include saved s_essions (as workspaces)"),
		  "sync_sessions", TRUE);

	button = gtk_button_new_with_mnemonic(_("Sync _now"));
	gtk_widget_set_halign(button, GTK_ALIGN_START);
	g_signal_connect(button, "clicked", G_CALLBACK(on_sync_now_clicked),
			 NULL);
	gtk_grid_attach(g, button, 0, row++, 2, 1);

	status_label = gtk_label_new("");
	gtk_label_set_xalign(GTK_LABEL(status_label), 0);
	gtk_label_set_line_wrap(GTK_LABEL(status_label), TRUE);
	gtk_label_set_selectable(GTK_LABEL(status_label), TRUE);
	gtk_grid_attach(g, status_label, 0, row++, 2, 1);
	update_status(NULL);

	g_signal_connect(grid, "destroy", G_CALLBACK(on_page_destroy), NULL);
	gtk_widget_show_all(grid);
	return grid;
}
