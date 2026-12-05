/*
 * Xiphos Bible Study Tool
 * bookmarks_treeview.c - gui for bookmarks using treeview
 *
 * Copyright (C) 2003-2026 Xiphos Developer Team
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

#include <glib.h>
#include <gtk/gtk.h>
#include <libxml/parser.h>

#include <math.h>
#include <cairo.h>
#include <ctype.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>

#include "gui/xiphos.h"
#include "gui/bookmarks_treeview.h"
#include "gui/bookmarks_menu.h"
#include "gui/bookmark_dialog.h"
#include "gui/utilities.h"
#include "gui/main_window.h"
#include "gui/dialog.h"
#include "gui/bibletext_dialog.h"
#include "gui/commentary_dialog.h"
#include "gui/dictlex_dialog.h"
#include "gui/gbs_dialog.h"
#include "gui/sidebar.h"
#include "gui/widgets.h"

#include "main/settings.h"
#include "main/sidebar.h"
#include "main/sword.h"
#include "main/xml.h"
#include "main/module_dialogs.h"
#include "main/url.hh"

#include "gui/debug_glib_null.h"

GtkTreeStore *model;
GtkTreeModel *tree_model;
gboolean button_one;
gboolean use_dialog;
GtkTreeSelection *current_selection;
GtkTreeView *bookmark_tree;

BookMarksPixbufs *bm_pixbufs;

/******************************************************************************
 * Name
 *   gui_verselist_to_bookmarks
 *
 * Synopsis
 *   #include "gui/bookmarks_treeview.h"
 *
 *   void gui_verselist_to_bookmarks(GList * list)
 *
 * Description
 *   add results of search to tree as a root node with children
 *
 * Return value
 *   void
 */

void gui_verselist_to_bookmarks(GList *verses, gint save_as_single)
{
	gint test;
	gchar *module_name = NULL;
	GtkTreeIter parent;
	GtkTreeIter iter;
	GS_DIALOG *info;
	RESULTS *list_item;

	/*gchar *dlg = g_strdup_printf("<span weight=\"bold\">%s</span>\n%s",
	   _("Save these results as a single bookmark?"),
	   _("(rather than as a series of bookmarks)")); */
	if (save_as_single) {
		GString *name = g_string_new(NULL);
		GString *verse_string = g_string_new("");
		gboolean first_entry = TRUE;

		g_string_printf(name, _("Search result: %s"),
				settings.searchText);
		while (verses) {
			list_item = (RESULTS *)verses->data;
			if (main_is_Bible_key(list_item->module, list_item->key)) {
				if (first_entry) {
					module_name =
					    g_strdup(list_item->module);
					first_entry = FALSE;
				} else {
					verse_string =
					    g_string_append(verse_string,
							    "; ");
				}
				verse_string =
				    g_string_append(verse_string,
						    list_item->key);
			}
			verses = g_list_next(verses);
		}
		gui_bookmark_dialog(name->str, module_name,
				    verse_string->str);
		g_string_free(name, TRUE);
		g_string_free(verse_string, TRUE);
		g_free(module_name);
		return;
	}

	gtk_tree_model_get_iter_first(GTK_TREE_MODEL(model), &iter);
	info = gui_new_dialog();
#if GTK_CHECK_VERSION(3, 10, 0)
	info->stock_icon = "document-open";
#else
	info->stock_icon = GTK_STOCK_OPEN;
#endif

	info->title = _("Bookmark");
	info->label_top = _("Enter Folder Name");
	info->text1 = g_strdup(settings.searchText);
	info->label1 = _("Folder: ");
	info->ok = TRUE;
	info->cancel = TRUE;

	/*** open dialog to get name for root node ***/

	test = gui_gs_dialog(info);
	if (test == GS_OK) {
		gtk_tree_store_append(GTK_TREE_STORE(model), &parent,
				      &iter);
		gtk_tree_store_set(GTK_TREE_STORE(model), &parent,
				   COL_OPEN_PIXBUF,
				   bm_pixbufs->pixbuf_opened,
				   COL_CLOSED_PIXBUF,
				   bm_pixbufs->pixbuf_closed,
				   COL_CAPTION, g_strdup(info->text1),
				   COL_KEY, NULL, COL_MODULE, NULL, -1);
		//              set_results_position((char) 1); // TOP
		GString *str = g_string_new(" ");
		while (verses) {
			BOOKMARK_DATA *data;

			list_item = (RESULTS *)verses->data;
			module_name = list_item->module;
			gchar *tmpbuf = list_item->key;
			g_string_printf(str, "%s, %s", tmpbuf,
					module_name);
			XI_message(("bookmark: %s", str->str));

			data = g_new0(BOOKMARK_DATA, 1);
			data->caption = g_strdup(str->str);
			data->key = g_strdup(tmpbuf);
			data->module = g_strdup(module_name);
			if (!strcmp(data->module, "studypad"))
				data->module_desc = g_strdup("studypad");
			else
				data->module_desc = g_strdup(main_get_module_description(data->module));
			data->description = g_strdup("");
			data->is_leaf = TRUE;
			data->opened = bm_pixbufs->pixbuf_helpdoc;
			data->closed = NULL;
			data->color = NULL;

			gui_add_item_to_tree(&iter, &parent, data);

			verses = g_list_next(verses);
		}
		g_string_free(str, TRUE);
		bookmarks_changed = TRUE;
		gui_save_bookmarks_treeview();
	}
	g_free(info->text1);
	g_free(info);
}

/******************************************************************************
 * Name
 *   get_xml_folder_data
 *
 * Synopsis
 *   #include "gui/bookmarks_treeview.h"
 *
 *   void get_xml_folder_data(xmlNodePtr cur, BOOKMARK_DATA * data)
 *
 * Description
 *    get date from xml bookmark folder and put into
 *    BOOKMARK_DATA structure
 *
 * Return value
 *   void
 */

static void get_xml_folder_data(xmlNodePtr cur, BOOKMARK_DATA *data)
{
	xmlChar *folder;
	gchar *color;

	folder = xmlGetProp(cur, (const xmlChar *)"caption");
	data->caption = g_strdup((char *)folder);
	data->key = NULL;
	data->module = NULL;
	data->module_desc = NULL;
	data->description = NULL;
	data->id = NULL;
	data->is_leaf = FALSE;
	data->opened = bm_pixbufs->pixbuf_opened;
	data->closed = bm_pixbufs->pixbuf_closed;

	/* color is optional — NULL when the folder has no tag color assigned */
	color = xml_get_folder_color(cur);
	data->color = color ? g_strdup(color) : NULL;
	if (color)
		xmlFree((xmlChar *)color);
}

/******************************************************************************
 * Name
 *    get_xml_bookmark_data
 *
 * Synopsis
 *   #include "gui/bookmarks_treeview.h"
 *
 *   void get_xml_bookmark_data(xmlNodePtr cur, BOOKMARK_DATA * data)
 *
 * Description
 *    get date from xml bookmark and put into BOOKMARK_DATA structure
 *
 * Return value
 *   TRUE when the bookmark has the required attributes
 */

static gboolean get_xml_bookmark_data(xmlNodePtr cur, BOOKMARK_DATA *data)
{
	xmlChar *mod1;
	xmlChar *key;
	xmlChar *mod_desc;
	xmlChar *description;
	xmlChar *id;
	gboolean valid = FALSE;

	data->opened = bm_pixbufs->pixbuf_helpdoc;
	data->closed = NULL;
	mod1 = xmlGetProp(cur, (const xmlChar *)"modulename");
	key = xmlGetProp(cur, (const xmlChar *)"key");
	mod_desc = xmlGetProp(cur, (const xmlChar *)"moduledescription");
	description = xmlGetProp(cur, (const xmlChar *)"description");
	id = xmlGetProp(cur, (const xmlChar *)"id");

	if (!mod1 || !key)
		goto out;

	if (description) {
		if (*description) {
			data->caption = g_strdup((char *)description);
		} else {
			data->caption = g_strdup_printf("%s, %s",
						       (char *)key, (char *)mod1);
		}
	} else
		data->caption = g_strdup((char *)key);
	data->key = g_strdup((char *)key);
	data->module = g_strdup((char *)mod1);
	data->description = g_strdup((char *)description);
	data->module_desc = g_strdup((char *)mod_desc);
	data->is_leaf = TRUE;
	data->color = NULL;  /* leaves (bookmarks) never carry a color */
	data->id = (id && *id) ? g_strdup((char *)id) : NULL;
	valid = TRUE;

out:
	if (mod1)
		xmlFree(mod1);
	if (key)
		xmlFree(key);
	if (mod_desc)
		xmlFree(mod_desc);
	if (description)
		xmlFree(description);
	if (id)
		xmlFree(id);
	return valid;
}

/******************************************************************************
 * Name
 *  free_bookmark_data
 *
 * Synopsis
 *   #include "gui/bookmarks_treeview.h"
 *
 *   void free_bookmark_data(BOOKMARK_DATA *data)
 *
 * Description
 *    frees the BOOKMARK_DATA structure
 *
 * Return value
 *   void
 */

static void free_bookmark_data(BOOKMARK_DATA *data)
{
}

/******************************************************************************
 * Name
 *  gui_bookmark_new_id
 *
 * Synopsis
 *   #include "gui/bookmarks_treeview.h"
 *
 *   gchar *gui_bookmark_new_id(void)
 *
 * Description
 *    a new random bookmark id: 32 lowercase hex digits (a UUID without
 *    dashes), the form other Phos clients use for new bookmarks
 *
 * Return value
 *   gchar * (free with g_free)
 */

gchar *gui_bookmark_new_id(void)
{
	gchar *uuid = g_uuid_string_random();
	GString *hex = g_string_sized_new(32);
	const gchar *c;

	for (c = uuid; *c; c++)
		if (*c != '-')
			g_string_append_c(hex, g_ascii_tolower(*c));
	g_free(uuid);
	return g_string_free(hex, FALSE);
}

gboolean gui_bookmark_id_valid(const gchar *id)
{
	const gchar *c;

	if (!id || !*id || strlen(id) > 64)
		return FALSE;
	for (c = id; *c; c++)
		if (!g_ascii_isalnum(*c) && !strchr("_.{}-", *c))
			return FALSE;
	return TRUE;
}

/* ids handed out to rows of the current model; a bookmark added with an
 * id that is already taken (e.g. an exported file imported again) is a
 * copy and gets an id of its own */
static GHashTable *bookmark_ids = NULL;

/******************************************************************************
 * Name
 *  gui_add_item_to_tree
 *
 * Synopsis
 *   #include "gui/bookmarks_treeview.h"
 *
 *   void gui_add_item_to_tree(GtkTreeIter *iter, GtkTreeIter *parent,
 *			       BOOKMARK_DATA *data)
 *
 * Description
 *    append a folder or bookmark to the tree.  A bookmark without a
 *    valid id, or with one already in use, gets a new one.
 *
 * Return value
 *   void
 */

void gui_add_item_to_tree(GtkTreeIter *iter, GtkTreeIter *parent,
			  BOOKMARK_DATA *data)
{
	if (data->is_leaf) {
		if (!bookmark_ids)
			bookmark_ids = g_hash_table_new_full(g_str_hash,
							     g_str_equal,
							     g_free, NULL);
		if (!gui_bookmark_id_valid(data->id) ||
		    g_hash_table_contains(bookmark_ids, data->id)) {
			g_free(data->id);
			data->id = gui_bookmark_new_id();
			/* make sure the new id reaches the file */
			bookmarks_changed = TRUE;
		}
		g_hash_table_add(bookmark_ids, g_strdup(data->id));
	}

	gtk_tree_store_append(GTK_TREE_STORE(model), iter, parent);

	gtk_tree_store_set(GTK_TREE_STORE(model), iter,
			   COL_OPEN_PIXBUF, data->opened,
			   COL_CLOSED_PIXBUF, data->closed,
			   COL_CAPTION, data->caption,
			   COL_KEY, data->key,
			   COL_MODULE, data->module,
			   COL_MODULE_DESC, data->module_desc,
			   COL_DESCRIPTION, data->description,
			   COL_COLOR, data->color,
			   COL_ID, data->is_leaf ? data->id : NULL,
			   -1);
}

/******************************************************************************
 * Name
 *  add_node
 *
 * Synopsis
 *   #include "gui/bookmarks_treeview.h"
 *
 *   void add_node(xmlDocPtr doc, xmlNodePtr cur, GtkCTree * ctree,
						GtkCTreeNode *node)
 *
 * Description
 *    parse the xml bookmarks and add to bookmark ctree
 *
 * Return value
 *   void
 */

static void add_node(xmlNodePtr cur, GtkTreeIter *parent)
{
	GtkTreeIter iter;
	BOOKMARK_DATA *p = NULL;
	xmlNodePtr work = NULL;

	for (work = cur->xmlChildrenNode; work; work = work->next) {
		if (!xmlStrcmp(work->name, (const xmlChar *)"Bookmark")) {
			p = g_new0(BOOKMARK_DATA, 1);
			if (get_xml_bookmark_data(work, p))
				gui_add_item_to_tree(&iter, parent, p);
			else
				g_free(p);
		} else if (!xmlStrcmp(work->name, (const xmlChar *)"Folder")) {
			p = g_new0(BOOKMARK_DATA, 1);
			get_xml_folder_data(work, p);
			gui_add_item_to_tree(&iter, parent, p);
			add_node(work, &iter);
		}
	}
}

/******************************************************************************
 * Name
 *  gui_parse_bookmarks
 *
 * Synopsis
 *   #include "gui/bookmarks_treeview.h"
 *
 *   void gui_parse_bookmarks(GtkCTree * ctree)
 *
 * Description
 *    load a xml bookmark file
 *
 * Return value
 *   void
 */

void gui_parse_bookmarks(GtkTreeView *tree, const xmlChar *file,
			 GtkTreeIter *parent)
{
	xmlNodePtr cur = NULL;
	BOOKMARK_DATA *p = NULL;
	GtkTreeIter iter;
	GtkTreePath *path;

	cur = xml_load_bookmark_file(file);

	while (cur != NULL) {
		if (!xmlStrcmp(cur->name, (const xmlChar *)"Bookmark")) {
			p = g_new0(BOOKMARK_DATA, 1);
			if (get_xml_bookmark_data(cur, p))
				gui_add_item_to_tree(&iter, parent, p);
			else
				g_free(p);
		} else {
			p = g_new0(BOOKMARK_DATA, 1);
			get_xml_folder_data(cur, p);
			if (p->caption) {
				gui_add_item_to_tree(&iter, parent, p);
			}
			add_node(cur, &iter);
		}
		cur = cur->next;
	}

	xml_free_bookmark_doc();
	path = gtk_tree_model_get_path(GTK_TREE_MODEL(model), parent);
	gtk_tree_view_expand_to_path(tree, path);
	gtk_tree_path_free(path);
}

/******************************************************************************
 * Name
 *  load_xml_bookmarks
 *
 * Synopsis
 *   #include "gui/bookmarks_treeview.h"
 *
 *   void load_xml_bookmarks(GtkCTree * ctree)
 *
 * Description
 *
 *
 * Return value
 *   void
 */

static void load_xml_bookmarks(GtkTreeView *tree, GtkTreeIter *iter)
{
	GString *str;
	const xmlChar *file;

	str = g_string_new(NULL);
	g_string_printf(str, "%s/bookmarks.xml", settings.swbmDir);
	file = (const xmlChar *)str->str;
	gui_parse_bookmarks(tree, file, iter);
	g_string_free(str, TRUE);
}

/******************************************************************************
 * Name
 *   row_changed
 *
 * Synopsis
 *   #include "gui/bookmarks_treeview.h"
 *
 *   void row_changed(GtkTreeModel *treemodel, GtkTreePath *arg1,
 *                             GtkTreeIter *arg2, gpointer user_data)
 *
 * Description
 *
 *
 * Return value
 *   void
 */

static void row_changed(GtkTreeModel *treemodel, GtkTreePath *arg1,
			GtkTreeIter *arg2, gpointer user_data)
{
	bookmarks_changed = TRUE;
	gui_save_bookmarks_treeview();
}

/******************************************************************************
 * Name
 *   row_changed
 *
 * Synopsis
 *   #include "gui/bookmarks_treeview.h"
 *
 *   void row_deleted(GtkTreeModel * treemodel, GtkTreePath * arg1,
 *							gpointer user_data)
 *
 * Description
 *
 *
 * Return value
 *   void
 */

static void row_deleted(GtkTreeModel *treemodel, GtkTreePath *arg1,
			gpointer user_data)
{
	bookmarks_changed = TRUE;
	gui_save_bookmarks_treeview();
}

/******************************************************************************
 * Name
 *   create_pixbufs
 *
 * Synopsis
 *   #include "gui/bookmarks_treeview.h"
 *
 *   void create_pixbufs(void)
 *
 * Description
 *
 *
 * Return value
 *   void
 */

static void create_pixbufs(void)
{
	GtkTextDirection dir = gtk_widget_get_direction(GTK_WIDGET(widgets.app));

	bm_pixbufs = g_new0(BookMarksPixbufs, 1);

	if (dir == GTK_TEXT_DIR_LTR) {
		/* leave this for if we make custom reversable icons
		   if (!bm_pixbufs->pixbuf_closed)
		   bm_pixbufs->pixbuf_closed =
		   pixbuf_finder("book_closed.png", 16, NULL);
		 */

		bm_pixbufs->pixbuf_opened =
		    pixbuf_finder("book_open.png", 16, NULL);
	} else {
		/* leave this for if we make custom reversable icons
		   if (!bm_pixbufs->pixbuf_closed)
		   bm_pixbufs->pixbuf_closed =
		   pixbuf_finder("book_closed_rtol.png", 16, NULL);
		 */

		bm_pixbufs->pixbuf_opened =
		    pixbuf_finder("book_open_rtol.png", 16, NULL);
	}

	bm_pixbufs->pixbuf_closed =
	    pixbuf_finder("epiphany-bookmarks.png", 0, NULL);

	bm_pixbufs->pixbuf_helpdoc =
	    pixbuf_finder("epiphany-bookmark-page.png", 0, NULL);

	if (!bm_pixbufs->pixbuf_helpdoc)
#ifdef USE_GTK_3
		bm_pixbufs->pixbuf_helpdoc =
#if GTK_CHECK_VERSION(3, 10, 0)
		    GDK_PIXBUF(gtk_image_new_from_icon_name("gtk-dnd",
							    GTK_ICON_SIZE_BUTTON));
#else
		    gtk_widget_render_icon_pixbuf(widgets.app,
						  GTK_STOCK_DND,
						  GTK_ICON_SIZE_MENU);
#endif

#else
		bm_pixbufs->pixbuf_helpdoc = gtk_widget_render_icon(widgets.app,
								    GTK_STOCK_DND,
								    GTK_ICON_SIZE_MENU, NULL);
#endif
}

/******************************************************************************
 * Name
 *   add_columns
 *
 * Synopsis
 *   #include "gui/bookmarks_treeview.h"
 *
 *   void add_columns(GtkTreeView * tree)
 *
 * Description
 *
 *
 * Return value
 *   void
 */

/* Creates a round color swatch pixbuf using Cairo (14x14 px) */
#ifdef USE_GTK_3
static GdkPixbuf *make_color_dot(const gchar *hex_color)
{
	const gint SIZE = 14;
	cairo_surface_t *surface;
	cairo_t *cr;
	GdkPixbuf *pixbuf;
	GdkRGBA rgba;

	if (!hex_color || !*hex_color)
		return NULL;
	if (!gdk_rgba_parse(&rgba, hex_color))
		return NULL;

	surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, SIZE, SIZE);
	cr = cairo_create(surface);

	/* transparent background */
	cairo_set_source_rgba(cr, 0, 0, 0, 0);
	cairo_paint(cr);

	/* filled circle */
	cairo_set_source_rgba(cr, rgba.red, rgba.green, rgba.blue, 1.0);
	cairo_arc(cr, SIZE/2.0, SIZE/2.0, SIZE/2.0 - 1, 0, 2 * G_PI);
	cairo_fill_preserve(cr);

	/* thin dark border */
	cairo_set_source_rgba(cr, 0, 0, 0, 0.35);
	cairo_set_line_width(cr, 1.0);
	cairo_stroke(cr);

	cairo_destroy(cr);
	pixbuf = gdk_pixbuf_get_from_surface(surface, 0, 0, SIZE, SIZE);
	cairo_surface_destroy(surface);
	return pixbuf;
}

/* Cell data function: generates the color dot pixbuf on the fly */
static void color_dot_cell_func(GtkTreeViewColumn *col,
								GtkCellRenderer   *renderer,
								GtkTreeModel      *tree_model,
								GtkTreeIter       *iter,
								gpointer           data)
{
	gchar *color = NULL;
	GdkPixbuf *dot = NULL;
	gtk_tree_model_get(tree_model, iter, COL_COLOR, &color, -1);
	dot = make_color_dot(color);
	g_object_set(renderer, "pixbuf", dot, NULL);
	if (dot) g_object_unref(dot);
	g_free(color);
}
#endif

#ifndef USE_GTK_3
static void color_dot_cell_func_gtk2(GtkTreeViewColumn *tree_column,
									 GtkCellRenderer *cell,
									 GtkTreeModel *tree_model,
									 GtkTreeIter *iter,
									 gpointer data)
{
		gchar *color_str = NULL;
		gtk_tree_model_get(tree_model, iter, COL_COLOR, &color_str, -1);
		if (color_str && *color_str) {
				GdkColor color;
				if (gdk_color_parse(color_str, &color)) {
						/* Crée un petit carré de couleur de 12x12 pixels */
						GdkPixbuf *pixbuf = gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, 12, 12);
						if (pixbuf) {
								guint32 r = color.red >> 8;
								guint32 g = color.green >> 8;
								guint32 b = color.blue >> 8;
								guint32 pixel = (r << 24) | (g << 16) | (b << 8) | 0xFF;
								gdk_pixbuf_fill(pixbuf, pixel);
								g_object_set(cell, "pixbuf", pixbuf, NULL);
								g_object_unref(pixbuf);
						}
				} else {
						g_object_set(cell, "pixbuf", NULL, NULL);
				}
		} else {
				g_object_set(cell, "pixbuf", NULL, NULL);
		}
		g_free(color_str);
}
#endif

void gui_add_columns(GtkTreeView *tree)
{
	GtkTreeViewColumn *column;
	GtkCellRenderer *renderer;

	column = gtk_tree_view_column_new();

	renderer = GTK_CELL_RENDERER(gtk_cell_renderer_pixbuf_new());
	gtk_tree_view_column_pack_start(column, renderer, FALSE);
	gtk_tree_view_column_set_attributes(column, renderer,
				    "pixbuf", COL_OPEN_PIXBUF,
				    "pixbuf-expander-open", COL_OPEN_PIXBUF,
				    "pixbuf-expander-closed", COL_CLOSED_PIXBUF, NULL);

#ifdef USE_GTK_3
		/* Color dot renderer — round swatch drawn with Cairo */
		renderer = GTK_CELL_RENDERER(gtk_cell_renderer_pixbuf_new());
		gtk_tree_view_column_pack_start(column, renderer, FALSE);
		gtk_tree_view_column_set_cell_data_func(column, renderer,
												color_dot_cell_func,
												NULL, NULL);
#else
		/* GTK2 Windows — colored square drawn via pixbuf */
		renderer = GTK_CELL_RENDERER(gtk_cell_renderer_pixbuf_new());
		gtk_tree_view_column_pack_start(column, renderer, FALSE);
		gtk_tree_view_column_set_cell_data_func(column, renderer,
												color_dot_cell_func_gtk2,
												NULL, NULL);
#endif

	/* Caption renderer */
	renderer = GTK_CELL_RENDERER(gtk_cell_renderer_text_new());
	gtk_tree_view_column_pack_start(column, renderer, TRUE);
	gtk_tree_view_column_set_attributes(column, renderer,
					    "text", COL_CAPTION, NULL);
	gtk_tree_view_append_column(tree, column);
	gtk_tree_view_column_set_sort_column_id(column, COL_CAPTION);

	column = gtk_tree_view_column_new();
	renderer = GTK_CELL_RENDERER(gtk_cell_renderer_text_new());
	gtk_tree_view_column_pack_start(column, renderer, TRUE);
	gtk_tree_view_column_set_attributes(column, renderer,
					    "text", COL_KEY, NULL);
	gtk_tree_view_append_column(tree, column);
	gtk_tree_view_column_set_visible(column, FALSE);

	column = gtk_tree_view_column_new();
	renderer = GTK_CELL_RENDERER(gtk_cell_renderer_text_new());
	gtk_tree_view_column_pack_start(column, renderer, TRUE);
	gtk_tree_view_column_set_attributes(column, renderer,
					    "text", COL_MODULE, NULL);
	gtk_tree_view_append_column(tree, column);
	gtk_tree_view_column_set_visible(column, FALSE);

	column = gtk_tree_view_column_new();
	renderer = GTK_CELL_RENDERER(gtk_cell_renderer_text_new());
	gtk_tree_view_column_pack_start(column, renderer, TRUE);
	gtk_tree_view_column_set_attributes(column, renderer,
					    "text", COL_MODULE_DESC, NULL);
	gtk_tree_view_append_column(tree, column);
	gtk_tree_view_column_set_visible(column, FALSE);

	column = gtk_tree_view_column_new();
	renderer = GTK_CELL_RENDERER(gtk_cell_renderer_text_new());
	gtk_tree_view_column_pack_start(column, renderer, TRUE);
	gtk_tree_view_column_set_attributes(column, renderer,
					    "text", COL_DESCRIPTION, NULL);
	gtk_tree_view_append_column(tree, column);
	gtk_tree_view_column_set_visible(column, FALSE);
}

/******************************************************************************
 * Name
 *   create_model
 *
 * Synopsis
 *   #include "gui/bookmarks_treeview.h"
 *
 *   GtkTreeModel *create_model(void)
 *
 *
 * Description
 *
 *
 * Return value
 *   GtkTreeModel *
 */

static GtkTreeModel *create_model(void)
{
	/* create tree store */
	model = gtk_tree_store_new(N_COLUMNS,
				   GDK_TYPE_PIXBUF,  /* COL_OPEN_PIXBUF  */
				   GDK_TYPE_PIXBUF,  /* COL_CLOSED_PIXBUF */
				   G_TYPE_STRING,    /* COL_CAPTION      */
				   G_TYPE_STRING,    /* COL_KEY          */
				   G_TYPE_STRING,    /* COL_MODULE       */
				   G_TYPE_STRING,    /* COL_MODULE_DESC  */
				   G_TYPE_STRING,    /* COL_DESCRIPTION  */
				   G_TYPE_STRING,    /* COL_COLOR        */
				   G_TYPE_STRING);   /* COL_ID           */
	if (bookmark_ids)
		g_hash_table_remove_all(bookmark_ids);
	return GTK_TREE_MODEL(model);
}

/******************************************************************************
 * Name
 *   button_release_event
 *
 * Synopsis
 *   #include "gui/bookmarks_treeview.h"
 *
 *   gboolean button_release_event(GtkWidget * widget,
			    GdkEventButton * event, gpointer user_data)
 *
 * Description
 *   catch button 3 and select the row the pointer is over
 *   but does not display the bookmark
 *
 * Return value
 *   void
 */

static void lambda_open_url(GtkMenuItem *item, gpointer data)
{
	const gchar *url = (const gchar *)g_object_get_data(G_OBJECT(item), "url");
	if (url)
		main_url_handler(url, TRUE);
}

static gboolean button_release_event(GtkWidget *widget,
				     GdkEventButton *event, gpointer data)
{
	GtkTreeSelection *selection = NULL;
	GtkTreeIter selected;
	gboolean is_selected = FALSE;
	gchar *caption = NULL;
	gchar *key = NULL;
	gchar *module = NULL;
	gchar *mod_desc = NULL;
	gchar *range_start = NULL;
	gchar *description = NULL;
	button_one = FALSE;

	selection = gtk_tree_view_get_selection(bookmark_tree);
	current_selection = selection;
	if (gtk_tree_selection_get_selected(selection, NULL, &selected)) {
		gtk_tree_model_get(GTK_TREE_MODEL(model), &selected,
				   2, &caption,
				   3, &key,
				   4, &module,
				   5, &mod_desc, 6, &description, -1);
		if (!gtk_tree_model_iter_has_child(GTK_TREE_MODEL(model), &selected) && key != NULL) {
			gboolean multi = (strpbrk(key, "-;,") != NULL);
			gtk_widget_set_sensitive(menu.in_tab, !multi);
			gtk_widget_set_sensitive(menu.in_dialog, !multi);
			gtk_widget_set_sensitive(menu.new, FALSE);
			gtk_widget_set_sensitive(menu.insert, FALSE);
			gtk_widget_set_sensitive(menu.remove, FALSE);
		} else {
			/* click on treeview folder to expand or collapse it */
			GtkTreePath *path =
			    gtk_tree_model_get_path(GTK_TREE_MODEL(model),
						    &selected);
			if (gtk_tree_view_row_expanded(bookmark_tree, path))
				gtk_tree_view_collapse_row(bookmark_tree,
							   path);
			else
				gtk_tree_view_expand_row(bookmark_tree,
							 path, FALSE);
			gtk_tree_path_free(path);

			gtk_widget_set_sensitive(menu.in_tab, FALSE);
			gtk_widget_set_sensitive(menu.in_dialog, FALSE);
			gtk_widget_set_sensitive(menu.new, TRUE);
			gtk_widget_set_sensitive(menu.insert, TRUE);
			gtk_widget_set_sensitive(menu.remove, TRUE);
		}

		gtk_widget_set_sensitive(menu.bibletime, TRUE);
		gtk_widget_set_sensitive(menu.edit, TRUE);
		gtk_widget_set_sensitive(menu.delete, TRUE);
		is_selected = TRUE;
	}

	if (!module || !strcmp(module, "")) {
		g_free(module);
		module = g_strdup(settings.MainWindowModule);
	}

	switch (event->button) {
	case 1:
		button_one = TRUE;
		break;
	case 2:
		gui_generic_warning(_("Opening a multi-reference bookmark in\n"
				      "separate tabs is not supported."));
		break;
	case 3:
		g_free(caption);
		g_free(key);
		g_free(module);
#if GTK_CHECK_VERSION(3, 22, 0)
		gtk_menu_popup_at_pointer(GTK_MENU(menu.menu), NULL);
#else
		gtk_menu_popup(GTK_MENU(menu.menu),
			       NULL, NULL, NULL, NULL,
			       event->button, event->time);
#endif

		if (!settings.browsing)
			gtk_widget_hide(menu.in_tab);

		if (gtk_check_menu_item_get_active(GTK_CHECK_MENU_ITEM(menu.reorder))) {
			gtk_widget_set_sensitive(menu.in_tab, FALSE);
			gtk_widget_set_sensitive(menu.in_dialog, FALSE);
			gtk_widget_set_sensitive(menu.new, FALSE);
			gtk_widget_set_sensitive(menu.insert, FALSE);
			gtk_widget_set_sensitive(menu.edit, FALSE);
			gtk_widget_set_sensitive(menu.delete, FALSE);
			gtk_widget_set_sensitive(menu.bibletime, TRUE);
			gtk_widget_set_sensitive(menu.remove, FALSE);
			return TRUE;
		} else {
			gtk_widget_set_sensitive(menu.bibletime, TRUE);
			return FALSE;
		}
		break;
	}
	if (is_selected) {
		if (!gtk_tree_model_iter_has_child(GTK_TREE_MODEL(model), &selected) && key != NULL) {
			const gchar *real_mod = main_abbrev_to_name(module);
			/* multi if contains ";", "-" (range) or comma between verse numbers */
			gboolean multi = (strchr(key, ';') != NULL);
			gboolean is_range = FALSE;
			if (!multi && strchr(key, '-')) {
				/* verse range: navigate to first verse directly */
				const gchar *colon = strchr(key, ':');
				const gchar *dash  = strchr(key, '-');
				if (colon && dash && dash > colon) {
					is_range = TRUE;
					range_start = g_strndup(key, dash - key);
				}
			}
			if (!multi && strchr(key, ',')) {
				/* check if comma separates verses: "Eph 2:8,9" */
				const gchar *colon = strchr(key, ':');
				const gchar *comma = strchr(key, ',');
				if (colon && comma && comma > colon)
					multi = TRUE;
			}

			if (is_range && button_one && range_start) {
				/* navigate directly to first verse of range */
				gchar *url = g_strdup_printf(
					"passagestudy.jsp?action=showBookmark&"
					"type=%s&value=%s&module=%s",
					"currentTab",
					main_url_encode(range_start),
					main_url_encode((real_mod ? real_mod : module)));
				main_url_handler(url, TRUE);
				g_free(url);
				g_free(range_start);
				range_start = NULL;
			} else if (multi && button_one && settings.crossref_popup) {
				GList *refs = main_parse_verse_list(module, key,
								    settings.currentverse);
				GtkWidget *popup = gtk_menu_new();
				for (GList *l = refs; l; l = l->next) {
					const gchar *ref = (const gchar *)l->data;
					GtkWidget *item = gtk_menu_item_new_with_label(ref);
					gchar *url = g_strdup_printf(
						"passagestudy.jsp?action=showBookmark&"
						"type=%s&value=%s&module=%s",
						"currentTab",
						main_url_encode(ref),
						main_url_encode((real_mod ? real_mod : module)));
					g_object_set_data_full(G_OBJECT(item), "url", url, g_free);
					g_signal_connect(item, "activate",
						G_CALLBACK(lambda_open_url), NULL);
					gtk_menu_shell_append(GTK_MENU_SHELL(popup), item);
				}
				g_list_free_full(refs, g_free);
				gtk_widget_show_all(popup);
#if GTK_CHECK_VERSION(3, 22, 0)
				gtk_menu_popup_at_pointer(GTK_MENU(popup), NULL);
#else
				gtk_menu_popup(GTK_MENU(popup), NULL, NULL, NULL, NULL, 1,
					      gtk_get_current_event_time());
#endif
			} else if (multi && button_one && !settings.crossref_popup) {
				gchar *url = g_strdup_printf(
					"passagestudy.jsp?action=showBookmark&"
					"type=%s&value=%s&module=%s",
					"currentTab",
					main_url_encode(key),
					main_url_encode((real_mod ? real_mod : module)));
				main_url_handler(url, TRUE);
				g_free(url);
			} else {
				gchar *url = NULL;
				if (!strcmp(module, "studypad"))
					url = g_strdup_printf(
						"passagestudy.jsp?action=showStudypad&"
						"type=9&value=%s&module=%s",
						main_url_encode(key),
						main_url_encode((real_mod ? real_mod : module)));
				else if (button_one)
					url = g_strdup_printf(
						"passagestudy.jsp?action=showBookmark&"
						"type=%s&value=%s&module=%s",
						"currentTab",
						main_url_encode(key),
						main_url_encode((real_mod ? real_mod : module)));
				if (url) {
					main_url_handler(url, TRUE);
					g_free(url);
				}
			}
		}
		g_free(caption);
		g_free(range_start);
		g_free(key);
		g_free(module);
	}
	return FALSE;
}

/******************************************************************************
 * Name
 *   gui_create_bookmark_tree
 *
 * Synopsis
 *   #include "gui/bookmarks_treeview.h"
 *
 *   GtkWidget *gui_create_bookmark_tree(void)
 *
 * Description
 *
 *
 * Return value
 *   GtkWidget*
 */

/**
 * bookmark_get_tag_color_for_key:
 * @osiskey: a verse key string, e.g. "Gen 1:1"
 *
 * Walks the bookmark GtkTreeStore and returns the color of the
 * first tag-group folder that contains a bookmark matching @osiskey.
 * Returns NULL if none found.  Caller must g_free() the result.
 */
static void debug_dump_recursive(GtkTreeIter *parent, int depth)
{
	GtkTreeIter child;
	if (!gtk_tree_model_iter_children(GTK_TREE_MODEL(model), &child, parent))
		return;
	do {
		gchar *caption = NULL, *color = NULL;
		gtk_tree_model_get(GTK_TREE_MODEL(model), &child,
				   COL_CAPTION, &caption, COL_COLOR, &color, -1);
		debug_dump_recursive(&child, depth + 1);
		g_free(caption); g_free(color);
	} while (gtk_tree_model_iter_next(GTK_TREE_MODEL(model), &child));
}

void bookmark_debug_dump_colors(void)
{
	GtkTreeIter root;
	if (!gtk_tree_model_get_iter_first(GTK_TREE_MODEL(model), &root)) {
	}
	debug_dump_recursive(&root, 0);
}


/* Recursively search @folder (and its sub-folders) for a bookmark whose
 * key resolves to @versekey_text. On match, returns "<immediate parent
 * folder caption>: <bookmark caption>". Helper for
 * bookmark_get_tag_info_for_key(). */
static gchar *bookmark_find_in_folder(GtkTreeIter *folder, const gchar *versekey_text)
{
	gchar *folder_caption = NULL;
	gtk_tree_model_get(GTK_TREE_MODEL(model), folder,
			   COL_CAPTION, &folder_caption, -1);
	GtkTreeIter child;
	gchar *result = NULL;
	if (gtk_tree_model_iter_children(GTK_TREE_MODEL(model), &child, folder)) {
		do {
			gchar *node_key = NULL, *node_caption = NULL;
			gtk_tree_model_get(GTK_TREE_MODEL(model), &child,
					   COL_KEY, &node_key,
					   COL_CAPTION, &node_caption, -1);
			if (node_key) {
				/* leaf: a bookmark. Resolve its (possibly
				 * multi-reference) key via Sword and compare
				 * each resolved verse to versekey_text. */
				GList *verses = main_parse_verse_list(
					settings.MainWindowModule, node_key,
					(char *)settings.currentverse);
				for (GList *l = verses; l && !result; l = l->next) {
					gchar *v = g_strstrip(g_strdup((const char *)l->data));
					gchar *q = g_strstrip(g_strdup(versekey_text));
					if (!g_ascii_strcasecmp(v, q))
						result = g_strdup_printf("%s: %s",
							folder_caption ? folder_caption : "",
							node_caption ? node_caption : node_key);
					g_free(v);
					g_free(q);
				}
				for (GList *l = verses; l; l = l->next)
					g_free(l->data);
				g_list_free(verses);
			} else {
				/* sub-folder: recurse */
				result = bookmark_find_in_folder(&child, versekey_text);
			}
			g_free(node_key);
			g_free(node_caption);
		} while (!result && gtk_tree_model_iter_next(GTK_TREE_MODEL(model), &child));
	}
	g_free(folder_caption);
	return result;
}
gchar *bookmark_get_tag_color_for_key(const gchar *osiskey)
{
	GtkTreeIter folder, child;
	gchar *color = NULL;

	if (!osiskey || !model)
		return NULL;

	/* iterate top-level folders */
	if (!gtk_tree_model_get_iter_first(GTK_TREE_MODEL(model), &folder))
		return NULL;

	do {
		gchar *folder_color = NULL;
		gtk_tree_model_get(GTK_TREE_MODEL(model), &folder,
				   COL_COLOR, &folder_color, -1);
		if (!folder_color || !*folder_color) {
			g_free(folder_color);
			continue;
		}
		/* scan children of this colored folder */
		if (gtk_tree_model_iter_children(GTK_TREE_MODEL(model),
						 &child, &folder)) {
			do {
				gchar *key = NULL;
				gtk_tree_model_get(GTK_TREE_MODEL(model),
						   &child,
						   COL_KEY, &key, -1);
				/* compare case-insensitively;
				 * also try stripping trailing spaces */
				gchar *k = key ? g_strstrip(g_strdup(key)) : NULL;
				gchar *q = osiskey ? g_strstrip(g_strdup(osiskey)) : NULL;
				gboolean match = (k && q && !g_ascii_strcasecmp(k, q));
				g_free(k); g_free(q);
				if (match) {
					color = g_strdup(folder_color);
					g_free(key);
					g_free(folder_color);
					return color;
				}
				g_free(key);
			} while (gtk_tree_model_iter_next(
					GTK_TREE_MODEL(model), &child));
		}
		g_free(folder_color);
	} while (gtk_tree_model_iter_next(GTK_TREE_MODEL(model), &folder));

	return NULL;
}
/**
 * bookmark_get_tag_info_for_key:
 * @versekey_text: a Sword-formatted verse key string, e.g. "Rom 16:23"
 *
 * Finds the first bookmark, anywhere in the tree, whose (possibly
 * multi-reference) key resolves to @versekey_text, and returns
 * "<containing folder>: <bookmark name>" -- just the single
 * immediate parent folder, not the full nested path.
 * Returns NULL if no bookmark matches.  Caller must g_free() the result.
 */
gchar *bookmark_get_tag_info_for_key(const gchar *versekey_text)
{
	if (!versekey_text || !model)
		return NULL;
	GtkTreeIter folder;
	if (!gtk_tree_model_get_iter_first(GTK_TREE_MODEL(model), &folder))
		return NULL;
	gchar *result = NULL;
	do {
		result = bookmark_find_in_folder(&folder, versekey_text);
		if (result)
			return result;
	} while (gtk_tree_model_iter_next(GTK_TREE_MODEL(model), &folder));
	return NULL;
}

GtkWidget *gui_create_bookmark_tree(void)
{
	GtkWidget *tree;
	GtkTreeIter iter;

	gui_create_bookmark_menu();
	create_pixbufs();
	tree_model = create_model();
	tree = gtk_tree_view_new_with_model(tree_model);
	gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(tree), FALSE);

	gui_add_columns(GTK_TREE_VIEW(tree));
	gtk_tree_store_append(GTK_TREE_STORE(tree_model), &iter, NULL);
	gtk_tree_store_set(GTK_TREE_STORE(tree_model), &iter,
			   COL_OPEN_PIXBUF, bm_pixbufs->pixbuf_opened,
			   COL_CLOSED_PIXBUF, bm_pixbufs->pixbuf_closed,
			   COL_CAPTION, _("Bookmarks"),
			   COL_KEY, NULL, COL_MODULE, NULL, -1);

	load_xml_bookmarks(GTK_TREE_VIEW(tree), &iter);

	g_signal_connect_after(G_OBJECT(tree),
			       "button_release_event",
			       G_CALLBACK(button_release_event),
			       GINT_TO_POINTER(0));
	use_dialog = FALSE;
	bookmark_tree = GTK_TREE_VIEW(tree);
	gtk_tree_view_set_reorderable(bookmark_tree, TRUE);

	g_signal_connect(model, "row-changed",
		 G_CALLBACK(row_changed), NULL);
	g_signal_connect(model, "row-deleted",
			 G_CALLBACK(row_deleted), NULL);

	return tree;
}

/*
 * Access for the Phos-Nextcloud sync: the tree as a flat list of
 * bookmarks (by id) with their folder path ("A/B" below the root,
 * NULL at its top level), and edits by id.
 */

void gui_bookmark_item_free(GuiBookmarkItem *it)
{
	if (!it)
		return;
	g_free(it->id);
	g_free(it->folder);
	g_free(it->module);
	g_free(it->key);
	g_free(it->description);
	g_free(it);
}

void gui_bookmark_folder_free(GuiBookmarkFolder *f)
{
	if (!f)
		return;
	g_free(f->path);
	g_free(f->color);
	g_free(f);
}

static gchar *join_path(const gchar *parent, const gchar *name)
{
	return parent ? g_strconcat(parent, "/", name, NULL) : g_strdup(name);
}

static void collect(GtkTreeIter *parent, const gchar *path, GList **items,
		    GList **folders)
{
	GtkTreeIter it;
	GtkTreeModel *m = GTK_TREE_MODEL(model);

	if (!gtk_tree_model_iter_children(m, &it, parent))
		return;
	do {
		gchar *caption = NULL, *key = NULL, *module = NULL, *desc = NULL,
		      *color = NULL, *id = NULL;

		gtk_tree_model_get(m, &it, COL_CAPTION, &caption, COL_KEY, &key,
				   COL_MODULE, &module, COL_DESCRIPTION, &desc,
				   COL_COLOR, &color, COL_ID, &id, -1);
		if (gtk_tree_model_iter_has_child(m, &it)) {
			gchar *sub = join_path(path, caption ? caption : "");

			if (folders) {
				GuiBookmarkFolder *f =
				    g_new0(GuiBookmarkFolder, 1);

				f->path = g_strdup(sub);
				f->color = (color && *color) ? g_strdup(color)
							     : NULL;
				*folders = g_list_prepend(*folders, f);
			}
			collect(&it, sub, items, folders);
			g_free(sub);
		} else if (items && key && *key && id) {
			GuiBookmarkItem *b = g_new0(GuiBookmarkItem, 1);

			b->id = g_strdup(id);
			b->folder = g_strdup(path);
			b->module = g_strdup(module);
			b->key = g_strdup(key);
			b->description = (desc && *desc) ? g_strdup(desc)
							 : NULL;
			*items = g_list_prepend(*items, b);
		}
		g_free(caption);
		g_free(key);
		g_free(module);
		g_free(desc);
		g_free(color);
		g_free(id);
	} while (gtk_tree_model_iter_next(m, &it));
}

static gboolean get_root(GtkTreeIter *root)
{
	return model &&
	       gtk_tree_model_get_iter_first(GTK_TREE_MODEL(model), root);
}

GList *gui_bookmarks_list(void)
{
	GtkTreeIter root;
	GList *items = NULL;

	if (get_root(&root))
		collect(&root, NULL, &items, NULL);
	return g_list_reverse(items);
}

GList *gui_bookmark_folders_list(void)
{
	GtkTreeIter root;
	GList *folders = NULL;

	if (get_root(&root))
		collect(&root, NULL, NULL, &folders);
	return g_list_reverse(folders);
}

static gboolean find_id(GtkTreeIter *parent, const gchar *id,
			GtkTreeIter *found)
{
	GtkTreeIter it;
	GtkTreeModel *m = GTK_TREE_MODEL(model);

	if (!gtk_tree_model_iter_children(m, &it, parent))
		return FALSE;
	do {
		if (gtk_tree_model_iter_has_child(m, &it)) {
			if (find_id(&it, id, found))
				return TRUE;
		} else {
			gchar *rid = NULL;
			gboolean hit;

			gtk_tree_model_get(m, &it, COL_ID, &rid, -1);
			hit = rid && g_str_equal(rid, id);
			g_free(rid);
			if (hit) {
				*found = it;
				return TRUE;
			}
		}
	} while (gtk_tree_model_iter_next(m, &it));
	return FALSE;
}

/* the folder row at path; with create, missing folders are added */
static gboolean find_folder(const gchar *path, gboolean create,
			    GtkTreeIter *out)
{
	GtkTreeModel *m = GTK_TREE_MODEL(model);
	GtkTreeIter cur, it;
	gchar **parts;
	gint i;
	gboolean ok = TRUE;

	if (!get_root(&cur))
		return FALSE;
	if (!path || !*path) {
		*out = cur;
		return TRUE;
	}
	parts = g_strsplit(path, "/", -1);
	for (i = 0; parts[i] && ok; i++) {
		gboolean hit = FALSE;

		if (gtk_tree_model_iter_children(m, &it, &cur))
			do {
				gchar *caption = NULL, *key = NULL;

				gtk_tree_model_get(m, &it, COL_CAPTION, &caption,
						   COL_KEY, &key, -1);
				hit = (!key || !*key) && caption &&
				      g_str_equal(caption, parts[i]);
				g_free(caption);
				g_free(key);
			} while (!hit && gtk_tree_model_iter_next(m, &it));
		if (hit)
			cur = it;
		else if (create) {
			BOOKMARK_DATA data = {0};

			data.caption = parts[i];
			data.is_leaf = FALSE;
			data.opened = bm_pixbufs->pixbuf_opened;
			data.closed = bm_pixbufs->pixbuf_closed;
			gui_add_item_to_tree(&it, &cur, &data);
			cur = it;
		} else
			ok = FALSE;
	}
	g_strfreev(parts);
	if (ok)
		*out = cur;
	return ok;
}

static gchar *folder_of(GtkTreeIter *iter)
{
	GtkTreeModel *m = GTK_TREE_MODEL(model);
	GtkTreeIter child = *iter, parent, grand;
	GSList *names = NULL, *l;
	GString *path;

	/* up to (not including) the root row */
	while (gtk_tree_model_iter_parent(m, &parent, &child) &&
	       gtk_tree_model_iter_parent(m, &grand, &parent)) {
		gchar *caption = NULL;

		gtk_tree_model_get(m, &parent, COL_CAPTION, &caption, -1);
		names = g_slist_prepend(names, caption);
		child = parent;
	}
	if (!names)
		return NULL;
	path = g_string_new(NULL);
	for (l = names; l; l = l->next) {
		if (path->len)
			g_string_append_c(path, '/');
		g_string_append(path, l->data ? l->data : "");
	}
	g_slist_free_full(names, g_free);
	return g_string_free(path, FALSE);
}

gboolean gui_bookmark_get(const gchar *id, GuiBookmarkItem *out)
{
	GtkTreeIter root, it;

	memset(out, 0, sizeof *out);
	if (!get_root(&root) || !find_id(&root, id, &it))
		return FALSE;
	gtk_tree_model_get(GTK_TREE_MODEL(model), &it, COL_KEY, &out->key,
			   COL_MODULE, &out->module, COL_DESCRIPTION,
			   &out->description, -1);
	out->id = g_strdup(id);
	out->folder = folder_of(&it);
	return TRUE;
}

static gboolean same(const gchar *a, const gchar *b)
{
	return g_strcmp0((a && *a) ? a : NULL, (b && *b) ? b : NULL) == 0;
}

/* the label a bookmark shows: its title, else "key, module" (as when
 * bookmarks.xml is read) */
static gchar *caption_of(const GuiBookmarkItem *b)
{
	if (b->description && *b->description)
		return g_strdup(b->description);
	return g_strdup_printf("%s, %s", b->key, b->module ? b->module : "");
}

void gui_bookmark_put(const GuiBookmarkItem *b, const gchar *folder_color)
{
	GtkTreeIter root, it, folder;
	gchar *cur_folder = NULL, *caption;
	gboolean exists;
	BOOKMARK_DATA data = {0};

	if (!get_root(&root))
		return;
	exists = find_id(&root, b->id, &it);
	if (exists) {
		cur_folder = folder_of(&it);
		if (same(cur_folder, b->folder)) {
			caption = caption_of(b);
			gtk_tree_store_set(model, &it,
					   COL_CAPTION, caption,
					   COL_KEY, b->key, COL_MODULE,
					   b->module, COL_MODULE_DESC,
					   main_get_module_description(b->module),
					   COL_DESCRIPTION, b->description, -1);
			g_free(caption);
			g_free(cur_folder);
			bookmarks_changed = TRUE;
			return;
		}
		/* moved to another folder: a fresh row with the same id */
		gtk_tree_store_remove(model, &it);
		if (bookmark_ids)
			g_hash_table_remove(bookmark_ids, b->id);
		g_free(cur_folder);
	}
	if (!find_folder(b->folder, TRUE, &folder))
		return;
	if (folder_color && *folder_color && b->folder)
		gtk_tree_store_set(model, &folder, COL_COLOR, folder_color, -1);

	data.id = g_strdup(b->id);
	data.key = b->key;
	data.module = b->module;
	data.module_desc = (gchar *)main_get_module_description(b->module);
	data.description = b->description;
	data.caption = caption_of(b);
	data.is_leaf = TRUE;
	data.opened = bm_pixbufs->pixbuf_helpdoc;
	gui_add_item_to_tree(&it, &folder, &data);
	g_free(data.caption);
	g_free(data.id);
	bookmarks_changed = TRUE;
}

gboolean gui_bookmark_remove(const gchar *id)
{
	GtkTreeIter root, it;

	if (!get_root(&root) || !find_id(&root, id, &it))
		return FALSE;
	gtk_tree_store_remove(model, &it);
	if (bookmark_ids)
		g_hash_table_remove(bookmark_ids, id);
	bookmarks_changed = TRUE;
	return TRUE;
}

gboolean gui_bookmark_set_id(const gchar *id, const gchar *new_id)
{
	GtkTreeIter root, it;

	if (!gui_bookmark_id_valid(new_id) ||
	    (bookmark_ids && g_hash_table_contains(bookmark_ids, new_id)) ||
	    !get_root(&root) || !find_id(&root, id, &it))
		return FALSE;
	gtk_tree_store_set(model, &it, COL_ID, new_id, -1);
	if (bookmark_ids) {
		g_hash_table_remove(bookmark_ids, id);
		g_hash_table_add(bookmark_ids, g_strdup(new_id));
	}
	bookmarks_changed = TRUE;
	return TRUE;
}

gboolean gui_bookmark_folder_set_color(const gchar *path,
				       const gchar *color)
{
	GtkTreeIter folder;
	gchar *old = NULL;

	if (!path || !find_folder(path, FALSE, &folder))
		return FALSE;
	gtk_tree_model_get(GTK_TREE_MODEL(model), &folder, COL_COLOR, &old,
			   -1);
	if (!same(old, color)) {
		gtk_tree_store_set(model, &folder, COL_COLOR,
				   (color && *color) ? color : NULL, -1);
		bookmarks_changed = TRUE;
	}
	g_free(old);
	return TRUE;
}

static gboolean has_bookmarks(GtkTreeIter *parent)
{
	GtkTreeModel *m = GTK_TREE_MODEL(model);
	GtkTreeIter it;

	if (!gtk_tree_model_iter_children(m, &it, parent))
		return FALSE;
	do {
		gchar *key = NULL;
		gboolean leaf;

		if (gtk_tree_model_iter_has_child(m, &it)) {
			if (has_bookmarks(&it))
				return TRUE;
			continue;
		}
		gtk_tree_model_get(m, &it, COL_KEY, &key, -1);
		leaf = key && *key;
		g_free(key);
		if (leaf)
			return TRUE;
	} while (gtk_tree_model_iter_next(m, &it));
	return FALSE;
}

gboolean gui_bookmark_folder_remove_if_empty(const gchar *path)
{
	GtkTreeIter folder;

	if (!path || !*path || !find_folder(path, FALSE, &folder) ||
	    has_bookmarks(&folder))
		return FALSE;
	gtk_tree_store_remove(model, &folder);
	bookmarks_changed = TRUE;
	return TRUE;
}

/* many edits at once: one save at the end instead of one per row */
void gui_bookmarks_bulk_begin(void)
{
	g_signal_handlers_block_by_func(model, row_changed, NULL);
	g_signal_handlers_block_by_func(model, row_deleted, NULL);
}

void gui_bookmarks_bulk_end(void)
{
	g_signal_handlers_unblock_by_func(model, row_changed, NULL);
	g_signal_handlers_unblock_by_func(model, row_deleted, NULL);
	if (bookmarks_changed)
		gui_save_bookmarks_treeview();
}
