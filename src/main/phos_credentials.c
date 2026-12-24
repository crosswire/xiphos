/*
 * Xiphos Bible Study Tool
 * phos_credentials.c - the Nextcloud app password of the Phos sync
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
 * The app password lives in <config>/phos-credentials, readable by the
 * user only. It is an app password (revocable in the Nextcloud security
 * settings), never the login password.
 */

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <string.h>
#include <glib/gstdio.h>

#include "main/phos_credentials.h"
#include "main/settings.h"

static gchar *cred_file(void)
{
	return g_build_filename(settings.gSwordDir, "phos-credentials", NULL);
}

static gchar *group_of(const gchar *server, const gchar *user)
{
	return g_strdup_printf("%s|%s", server ? server : "",
			       user ? user : "");
}

static GKeyFile *load(void)
{
	GKeyFile *kf = g_key_file_new();
	gchar *f = cred_file();

	g_key_file_load_from_file(kf, f, G_KEY_FILE_NONE, NULL);
	g_free(f);
	return kf;
}

static gboolean store(GKeyFile *kf, GError **error)
{
	gchar *f = cred_file();
	gsize len;
	gchar *data = g_key_file_to_data(kf, &len, NULL);
	gboolean ok;

#if GLIB_CHECK_VERSION(2, 66, 0)
	ok = g_file_set_contents_full(f, data, (gssize)len,
				      G_FILE_SET_CONTENTS_CONSISTENT, 0600,
				      error);
#else
	ok = g_file_set_contents(f, data, (gssize)len, error);
#endif
	if (ok)
		g_chmod(f, 0600);
	memset(data, 0, len);
	g_free(data);
	g_free(f);
	return ok;
}

gchar *phos_credentials_load(const gchar *server, const gchar *user)
{
	GKeyFile *kf = load();
	gchar *g = group_of(server, user);
	gchar *pw = g_key_file_get_string(kf, g, "password", NULL);

	g_free(g);
	g_key_file_free(kf);
	if (pw && !*pw) {
		g_free(pw);
		pw = NULL;
	}
	return pw;
}

gboolean phos_credentials_save(const gchar *server, const gchar *user,
			       const gchar *password, GError **error)
{
	GKeyFile *kf = load();
	gchar *g = group_of(server, user);
	gboolean ok;

	g_key_file_set_string(kf, g, "password", password ? password : "");
	ok = store(kf, error);
	g_free(g);
	g_key_file_free(kf);
	return ok;
}

void phos_credentials_forget(const gchar *server, const gchar *user)
{
	GKeyFile *kf = load();
	gchar *g = group_of(server, user);

	if (g_key_file_remove_group(kf, g, NULL))
		store(kf, NULL);
	g_free(g);
	g_key_file_free(kf);
}
