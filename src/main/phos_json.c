/*
 * Xiphos Bible Study Tool
 * phos_json.c - JSON helpers for the Phos-Nextcloud sync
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
#include "main/phos_json.h"

static void canon_string(GString *out, const gchar *s)
{
	const guchar *p;

	g_string_append_c(out, '"');
	for (p = (const guchar *)s; *p; p++) {
		switch (*p) {
		case '"':
			g_string_append(out, "\\\"");
			break;
		case '\\':
			g_string_append(out, "\\\\");
			break;
		case '\n':
			g_string_append(out, "\\n");
			break;
		case '\r':
			g_string_append(out, "\\r");
			break;
		case '\t':
			g_string_append(out, "\\t");
			break;
		default:
			if (*p < 0x20)
				g_string_append_printf(out, "\\u%04x", *p);
			else
				g_string_append_c(out, *p);
		}
	}
	g_string_append_c(out, '"');
}

static void canon_node(GString *out, JsonNode *node)
{
	if (!node || JSON_NODE_HOLDS_NULL(node)) {
		g_string_append(out, "null");
		return;
	}
	switch (json_node_get_node_type(node)) {
	case JSON_NODE_OBJECT: {
		JsonObject *o = json_node_get_object(node);
		GList *names = json_object_get_members(o), *l;

		names = g_list_sort(names, (GCompareFunc)strcmp);
		g_string_append_c(out, '{');
		for (l = names; l; l = l->next) {
			if (l != names)
				g_string_append_c(out, ',');
			canon_string(out, l->data);
			g_string_append_c(out, ':');
			canon_node(out, json_object_get_member(o, l->data));
		}
		g_string_append_c(out, '}');
		g_list_free(names);
		break;
	}
	case JSON_NODE_ARRAY: {
		JsonArray *a = json_node_get_array(node);
		guint i, n = json_array_get_length(a);

		g_string_append_c(out, '[');
		for (i = 0; i < n; i++) {
			if (i)
				g_string_append_c(out, ',');
			canon_node(out, json_array_get_element(a, i));
		}
		g_string_append_c(out, ']');
		break;
	}
	case JSON_NODE_VALUE: {
		GType t = json_node_get_value_type(node);

		if (t == G_TYPE_STRING)
			canon_string(out, json_node_get_string(node));
		else if (t == G_TYPE_BOOLEAN)
			g_string_append(out, json_node_get_boolean(node)
						 ? "true"
						 : "false");
		else if (t == G_TYPE_DOUBLE || t == G_TYPE_FLOAT) {
			gdouble d = json_node_get_double(node);
			gchar buf[G_ASCII_DTOSTR_BUF_SIZE];

			if (d == (gdouble)(gint64)d)
				g_string_append_printf(out, "%" G_GINT64_FORMAT,
						       (gint64)d);
			else
				g_string_append(out, g_ascii_dtostr(buf, sizeof buf, d));
		} else
			g_string_append_printf(out, "%" G_GINT64_FORMAT,
					       json_node_get_int(node));
		break;
	}
	default:
		g_string_append(out, "null");
	}
}

gchar *phos_json_canonical(JsonNode *node)
{
	GString *out = g_string_new(NULL);

	canon_node(out, node);
	return g_string_free(out, FALSE);
}

gchar *phos_json_hash(JsonNode *node)
{
	gchar *c = phos_json_canonical(node);
	gchar *h = g_compute_checksum_for_string(G_CHECKSUM_MD5, c, -1);

	g_free(c);
	return h;
}

JsonNode *phos_json_parse(const gchar *text, gssize len, GError **error)
{
	JsonParser *parser = json_parser_new();
	JsonNode *root = NULL;

	if (json_parser_load_from_data(parser, text, len, error) &&
	    json_parser_get_root(parser))
		root = json_node_copy(json_parser_get_root(parser));
	g_object_unref(parser);
	return root;
}

const gchar *phos_obj_str(JsonObject *o, const gchar *name)
{
	JsonNode *n;

	if (!o || !(n = json_object_get_member(o, name)) ||
	    !JSON_NODE_HOLDS_VALUE(n) ||
	    json_node_get_value_type(n) != G_TYPE_STRING)
		return NULL;
	return json_node_get_string(n);
}

gint64 phos_obj_int(JsonObject *o, const gchar *name, gint64 dflt)
{
	JsonNode *n;
	GType t;

	if (!o || !(n = json_object_get_member(o, name)) ||
	    !JSON_NODE_HOLDS_VALUE(n))
		return dflt;
	t = json_node_get_value_type(n);
	if (t == G_TYPE_INT64 || t == G_TYPE_INT)
		return json_node_get_int(n);
	if (t == G_TYPE_DOUBLE)
		return (gint64)json_node_get_double(n);
	if (t == G_TYPE_STRING)
		return g_ascii_strtoll(json_node_get_string(n), NULL, 10);
	return dflt;
}

gboolean phos_obj_bool(JsonObject *o, const gchar *name, gboolean dflt)
{
	JsonNode *n;

	if (!o || !(n = json_object_get_member(o, name)) ||
	    !JSON_NODE_HOLDS_VALUE(n) ||
	    json_node_get_value_type(n) != G_TYPE_BOOLEAN)
		return dflt;
	return json_node_get_boolean(n);
}

JsonObject *phos_obj_obj(JsonObject *o, const gchar *name)
{
	JsonNode *n;

	if (!o || !(n = json_object_get_member(o, name)) ||
	    !JSON_NODE_HOLDS_OBJECT(n))
		return NULL;
	return json_node_get_object(n);
}

JsonArray *phos_obj_array(JsonObject *o, const gchar *name)
{
	JsonNode *n;

	if (!o || !(n = json_object_get_member(o, name)) ||
	    !JSON_NODE_HOLDS_ARRAY(n))
		return NULL;
	return json_node_get_array(n);
}

gchar *phos_derived_uuid_hex(const gchar *ns, const gchar *value)
{
	GChecksum *ck = g_checksum_new(G_CHECKSUM_MD5);
	guint8 d[16];
	gsize len = sizeof d;
	GString *hex = g_string_sized_new(32);
	int i;

	g_checksum_update(ck, (const guchar *)ns, strlen(ns));
	g_checksum_update(ck, (const guchar *)"", 1); /* the NUL */
	g_checksum_update(ck, (const guchar *)value, strlen(value));
	g_checksum_get_digest(ck, d, &len);
	g_checksum_free(ck);
	d[6] = (d[6] & 0x0F) | 0x40;
	d[8] = (d[8] & 0x3F) | 0x80;
	for (i = 0; i < 16; i++)
		g_string_append_printf(hex, "%02x", d[i]);
	return g_string_free(hex, FALSE);
}

gchar *phos_uuid(void)
{
	return g_uuid_string_random();
}

gchar *phos_device_id(void)
{
	GString *hex = g_string_sized_new(16);
	int i;

	for (i = 0; i < 8; i++)
		g_string_append_printf(hex, "%02x",
				       (guint)g_random_int_range(0, 256));
	return g_string_free(hex, FALSE);
}

/* the same rules as PhosNoteText.htmlToText of the other clients, so
 * that a note round-trips to the identical text everywhere */
gchar *phos_html_to_text(const gchar *html)
{
	static const struct {
		const gchar *pattern, *repl;
	} rules[] = {
		{"\r", ""},
		{"(?i)<br\\s*/?>", "\n"},
		{"(?i)</(p|div|h[1-6]|blockquote)>", "\n\n"},
		{"(?i)<li[^>]*>", "- "},
		{"(?i)</li>", "\n"},
		{"(?i)</?(b|strong)>", "**"},
		{"(?i)</?(i|em)>", "*"},
		{"<[^>]*>", ""},
		{"&nbsp;", " "},
		{"&lt;", "<"},
		{"&gt;", ">"},
		{"&quot;", "\""},
		{"&#39;", "'"},
		{"&apos;", "'"},
	};
	gchar *s = g_strdup(html ? html : "");
	gchar *t;
	GRegex *re;
	GString *out;
	const gchar *p;
	guint i;

	for (i = 0; i < G_N_ELEMENTS(rules); i++) {
		re = g_regex_new(rules[i].pattern, 0, 0, NULL);
		t = g_regex_replace_literal(re, s, -1, 0, rules[i].repl, 0,
					    NULL);
		g_regex_unref(re);
		g_free(s);
		s = t;
	}
	/* numeric entities */
	out = g_string_new(NULL);
	for (p = s; *p;) {
		if (p[0] == '&' && p[1] == '#' && g_ascii_isdigit(p[2])) {
			gchar *end;
			guint64 cp = g_ascii_strtoull(p + 2, &end, 10);

			if (*end == ';' && cp > 0 && cp < 0x110000) {
				g_string_append_unichar(out, (gunichar)cp);
				p = end + 1;
				continue;
			}
		}
		g_string_append_c(out, *p++);
	}
	g_free(s);
	s = g_string_free(out, FALSE);

	re = g_regex_new("&amp;", 0, 0, NULL);
	t = g_regex_replace_literal(re, s, -1, 0, "&", 0, NULL);
	g_regex_unref(re);
	g_free(s);
	re = g_regex_new("[ \\t]+\\n", 0, 0, NULL);
	s = g_regex_replace_literal(re, t, -1, 0, "\n", 0, NULL);
	g_regex_unref(re);
	g_free(t);
	re = g_regex_new("\\n{3,}", 0, 0, NULL);
	t = g_regex_replace_literal(re, s, -1, 0, "\n\n", 0, NULL);
	g_regex_unref(re);
	g_free(s);
	return g_strstrip(t);
}

gchar *phos_text_to_html(const gchar *text)
{
	gchar *esc = g_markup_escape_text(text ? text : "", -1);
	gchar **lines = g_strsplit(esc, "\n", -1);
	gchar *html = g_strjoinv("<br/>", lines);

	g_strfreev(lines);
	g_free(esc);
	return html;
}
