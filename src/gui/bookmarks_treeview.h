/*
 * Xiphos Bible Study Tool
 * bookmarks_treeview.h - gui for bookmarks in treeview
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

#ifndef ___BOOKMARKS_TREEVIEW_H_
#define ___BOOKMARKS_TREEVIEW_H_

#ifdef __cplusplus
extern "C" {
#endif
#include <gtk/gtk.h>
#include <libxml/parser.h>

enum {
	COL_OPEN_PIXBUF,
	COL_CLOSED_PIXBUF,
	COL_CAPTION,
	COL_KEY,
	COL_MODULE,
	COL_MODULE_DESC,
	COL_DESCRIPTION,
	COL_COLOR,      /* hex color string for tag groups, e.g. "#378ADD"
			 * NULL or "" means no color assigned (plain bookmark folder) */
	COL_ID,         /* stable id of a bookmark leaf (32 lowercase hex),
			 * used to identify it across devices when syncing;
			 * NULL for folders */
	N_COLUMNS
};

typedef struct
{
	GdkPixbuf *pixbuf_opened;
	GdkPixbuf *pixbuf_closed;
	GdkPixbuf *pixbuf_helpdoc;
} BookMarksPixbufs;

struct _bookmark_data
{
	xmlNodePtr parent;
	gchar *caption;
	gchar *key;
	gchar *module;
	gchar *module_desc;
	gchar *description;
	gchar *color;   /* hex color string for folders/tag groups, NULL for leaves */
	gchar *id;      /* stable bookmark id, NULL for folders; generated if unset */
	gboolean is_leaf;
	GdkPixbuf *opened;
	GdkPixbuf *closed;
};
typedef struct _bookmark_data BOOKMARK_DATA;

extern BookMarksPixbufs *bm_pixbufs;
extern GtkTreeView *bookmark_tree;

void gui_load_removed(const xmlChar *file);
void gui_add_columns(GtkTreeView *tree);
void gui_add_item_to_tree(GtkTreeIter *iter, GtkTreeIter *parent,
			  BOOKMARK_DATA *data);
gchar *gui_bookmark_new_id(void);
/* an id as Phos clients write them: 1-64 of [A-Za-z0-9_.{}-] */
gboolean gui_bookmark_id_valid(const gchar *id);

/* for the Phos-Nextcloud sync */
typedef struct
{
	gchar *id;
	gchar *folder; /* "A/B" below the root, NULL at its top level */
	gchar *module;
	gchar *key;
	gchar *description;
} GuiBookmarkItem;

typedef struct
{
	gchar *path;
	gchar *color;
} GuiBookmarkFolder;

GList *gui_bookmarks_list(void);        /* GuiBookmarkItem* */
GList *gui_bookmark_folders_list(void); /* GuiBookmarkFolder* */
void gui_bookmark_item_free(GuiBookmarkItem *it);
void gui_bookmark_folder_free(GuiBookmarkFolder *f);
gboolean gui_bookmark_get(const gchar *id, GuiBookmarkItem *out);
void gui_bookmark_put(const GuiBookmarkItem *b, const gchar *folder_color);
gboolean gui_bookmark_remove(const gchar *id);
/* give a bookmark back the id it had (lost by an older Xiphos) */
gboolean gui_bookmark_set_id(const gchar *id, const gchar *new_id);
gboolean gui_bookmark_folder_set_color(const gchar *path, const gchar *color);
gboolean gui_bookmark_folder_remove_if_empty(const gchar *path);
void gui_bookmarks_bulk_begin(void);
void gui_bookmarks_bulk_end(void);
void gui_verselist_to_bookmarks(GList *verses,
				gint save_as_single);
GtkWidget *gui_create_bookmark_tree(void);
void bookmark_debug_dump_colors(void);
gchar *bookmark_get_tag_color_for_key(const gchar *osiskey);
gchar *bookmark_get_tag_info_for_key(const gchar *versekey_text);
void gui_parse_bookmarks(GtkTreeView *tree, const xmlChar *file,
			 GtkTreeIter *parent);
GtkWidget *gui_create_dialog_add_bookmark(gchar *label,
					  gchar *module_name,
					  gchar *key);

#ifdef __cplusplus
}
#endif
#endif
