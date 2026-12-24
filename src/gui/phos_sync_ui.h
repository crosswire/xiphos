/*
 * Xiphos Bible Study Tool
 * phos_sync_ui.h - user interface of the Phos-Nextcloud sync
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

#ifndef _PHOS_SYNC_UI_H
#define _PHOS_SYNC_UI_H

#include <gtk/gtk.h>

#ifdef __cplusplus
extern "C" {
#endif

/* after the main window is up: adapters, sync at startup */
void gui_phos_sync_init(void);
/* menu entries: File > Sync with Nextcloud, Edit > Nextcloud Modules */
void gui_phos_sync_add_menu_items(GtkBuilder *menus);
/* the page for the preferences dialog */
GtkWidget *gui_phos_sync_prefs_page(void);
/* before the program ends: push what changed (bounded) */
void gui_phos_sync_at_exit(void);

#ifdef __cplusplus
}
#endif
#endif
