/*
 * Xiphos Bible Study Tool
 * phos_credentials.h - the Nextcloud app password of the Phos sync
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

#ifndef _PHOS_CREDENTIALS_H
#define _PHOS_CREDENTIALS_H

#include <glib.h>

#ifdef __cplusplus
extern "C" {
#endif

/* the app password for server + user, NULL when none is stored */
gchar *phos_credentials_load(const gchar *server, const gchar *user);
gboolean phos_credentials_save(const gchar *server, const gchar *user,
			       const gchar *password, GError **error);
void phos_credentials_forget(const gchar *server, const gchar *user);

#ifdef __cplusplus
}
#endif
#endif
