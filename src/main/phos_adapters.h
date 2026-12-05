/*
 * Xiphos Bible Study Tool
 * phos_adapters.h - Xiphos data as Phos sync records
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

#ifndef _PHOS_ADAPTERS_H
#define _PHOS_ADAPTERS_H

#include <glib.h>

#ifdef __cplusplus
extern "C" {
#endif

/* a verse or a range within one chapter, in the module's versification */
typedef struct
{
	gchar book_osis[32];
	gint book_idx; /* 0-based book index of the versification */
	gint chap, v_start, v_end;
} PhosVerseLoc;

gboolean phos_module_installed(const gchar *module);
gboolean phos_module_is_verse_keyed(const gchar *module);
/* a Xiphos key ("John 3:16", "Eph 2:8,9", "Gen.1.1") -> location */
gboolean phos_verse_parse(const gchar *module, const gchar *key,
			  PhosVerseLoc *loc);
/* location -> a key Xiphos shows and parses */
gchar *phos_verse_key(const gchar *module, const PhosVerseLoc *loc);
/* the module's book index of an OSIS book, -1 when unknown */
gint phos_book_index(const gchar *module, const gchar *book_osis);
const gchar *phos_book_osis(const gchar *module, gint book_idx);

/* installed modules, for the comparison with the cloud */
typedef struct
{
	gchar *name, *description, *version;
} PhosModInfo;
GList *phos_local_modules(void); /* PhosModInfo*, sorted by name */
void phos_mod_info_free(PhosModInfo *m);

/* registers every adapter with the engine */
void phos_adapters_register(void);

/* sessions <-> workspaces (phos_workspaces.c) */
void phos_workspaces_register(void);

#ifdef __cplusplus
}
#endif
#endif
