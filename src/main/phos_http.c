/*
 * Xiphos Bible Study Tool
 * phos_http.c - OCS client of the Phos-Nextcloud sync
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
#include <glib/gi18n.h>
#include <libsoup/soup.h>

#include "main/phos_http.h"
#include "main/phos_json.h"

#define API_BASE "/ocs/v2.php/apps/phos/api/v1"

struct _PhosHttp
{
	gchar *server;
	gchar *auth; /* "Basic …" */
	SoupSession *session;
};

G_DEFINE_QUARK(phos-http-error-quark, phos_http_error)

gchar *phos_http_normalize_server(const gchar *server)
{
	gchar *s = g_strstrip(g_strdup(server ? server : ""));
	gchar *r;

	while (*s && s[strlen(s) - 1] == '/')
		s[strlen(s) - 1] = '\0';
	if (*s && !strstr(s, "://")) {
		r = g_strconcat("https://", s, NULL);
		g_free(s);
		return r;
	}
	return s;
}

/* the app password goes along with every request: plain http only to
 * this machine (a test server), anything else must be https */
static gboolean transport_ok(const gchar *server)
{
	static const gchar *const local[] = {"http://localhost",
					     "http://127.0.0.1",
					     "http://[::1]", NULL};
	gint i;

	if (!g_ascii_strncasecmp(server, "https://", 8))
		return TRUE;
	for (i = 0; local[i]; i++) {
		gsize n = strlen(local[i]);

		if (!g_ascii_strncasecmp(server, local[i], n) &&
		    (server[n] == '\0' || server[n] == ':' ||
		     server[n] == '/'))
			return TRUE;
	}
	return FALSE;
}

PhosHttp *phos_http_new(const gchar *server, const gchar *user,
			const gchar *password, guint timeout_s)
{
	PhosHttp *h = g_new0(PhosHttp, 1);
	gchar *cred = g_strdup_printf("%s:%s", user ? user : "",
				      password ? password : "");
	gchar *b64 = g_base64_encode((const guchar *)cred, strlen(cred));

	h->server = phos_http_normalize_server(server);
	h->auth = g_strconcat("Basic ", b64, NULL);
	memset(cred, 0, strlen(cred));
	g_free(cred);
	g_free(b64);
	h->session = soup_session_new();
	g_object_set(h->session, "timeout", timeout_s,
		     "user-agent", "Xiphos/" VERSION " (phos-sync)", NULL);
	return h;
}

void phos_http_free(PhosHttp *h)
{
	if (!h)
		return;
	g_object_unref(h->session);
	g_free(h->server);
	memset(h->auth, 0, strlen(h->auth));
	g_free(h->auth);
	g_free(h);
}

/* one request; returns the body and the HTTP status */
static GBytes *send(PhosHttp *h, const gchar *method, const gchar *url,
		    const gchar *body, guint *status, GError **error)
{
	SoupMessage *msg = soup_message_new(method, url);
	SoupMessageHeaders *hdr;
	GBytes *resp = NULL;

	if (!msg) {
		g_set_error(error, PHOS_HTTP_ERROR, PHOS_HTTP_ERROR_HTTP,
			    _("Invalid server address: %s"), url);
		return NULL;
	}
	/* the Authorization header must not follow a redirect elsewhere */
	soup_message_set_flags(msg, SOUP_MESSAGE_NO_REDIRECT);
#if SOUP_CHECK_VERSION(3, 0, 0)
	hdr = soup_message_get_request_headers(msg);
#else
	hdr = msg->request_headers;
#endif
	soup_message_headers_append(hdr, "OCS-APIRequest", "true");
	soup_message_headers_append(hdr, "Accept", "application/json");
	soup_message_headers_append(hdr, "Authorization", h->auth);

#if SOUP_CHECK_VERSION(3, 0, 0)
	if (body) {
		GBytes *b = g_bytes_new(body, strlen(body));

		soup_message_set_request_body_from_bytes(msg,
							 "application/json", b);
		g_bytes_unref(b);
	}
	resp = soup_session_send_and_read(h->session, msg, NULL, error);
	*status = soup_message_get_status(msg);
	if (!resp) {
		/* GError set by libsoup: no answer at all */
		if (error && *error) {
			GError *e = *error;

			*error = g_error_new(PHOS_HTTP_ERROR,
					     PHOS_HTTP_ERROR_NETWORK, "%s",
					     e->message);
			g_error_free(e);
		}
	}
#else
	if (body)
		soup_message_set_request(msg, "application/json",
					 SOUP_MEMORY_COPY, body, strlen(body));
	*status = soup_session_send_message(h->session, msg);
	if (SOUP_STATUS_IS_TRANSPORT_ERROR(*status))
		g_set_error(error, PHOS_HTTP_ERROR, PHOS_HTTP_ERROR_NETWORK,
			    "%s", soup_status_get_phrase(*status));
	else
		resp = g_bytes_new(msg->response_body->data,
				   msg->response_body->length);
#endif
	g_object_unref(msg);
	return resp;
}

JsonNode *phos_http_ocs(PhosHttp *h, const gchar *method, const gchar *path,
			JsonNode *body, GError **error)
{
	gchar *url, *text;
	guint status = 0;
	GBytes *resp;
	JsonNode *root = NULL, *data = NULL;
	JsonObject *ocs;
	gconstpointer raw;
	gsize len = 0;

	if (!transport_ok(h->server)) {
		g_set_error(error, PHOS_HTTP_ERROR, PHOS_HTTP_ERROR_HTTP,
			    _("The server address must start with https://"));
		return NULL;
	}
	url = g_strconcat(h->server, API_BASE, path, NULL);
	text = body ? phos_json_canonical(body) : NULL;
	resp = send(h, method, url, text, &status, error);
	g_free(text);
	if (!resp) {
		g_free(url);
		return NULL;
	}
	raw = g_bytes_get_data(resp, &len);
	if (status == 401 || status == 403) {
		g_set_error(error, PHOS_HTTP_ERROR, PHOS_HTTP_ERROR_AUTH,
			    _("Login refused (HTTP %u)"), status);
		goto out;
	}
	if (status == 404) {
		g_set_error(error, PHOS_HTTP_ERROR, PHOS_HTTP_ERROR_NOT_FOUND,
			    _("Not found: %s (is the Phos app enabled?)"), url);
		goto out;
	}
	if (status >= 300 && status < 400) {
		g_set_error(error, PHOS_HTTP_ERROR, PHOS_HTTP_ERROR_HTTP,
			    _("The server redirects (HTTP %u); enter the "
			      "address it redirects to"),
			    status);
		goto out;
	}
	root = len ? phos_json_parse(raw, (gssize)len, NULL) : NULL;
	ocs = root && JSON_NODE_HOLDS_OBJECT(root)
		  ? phos_obj_obj(json_node_get_object(root), "ocs")
		  : NULL;
	if (status < 200 || status >= 300) {
		JsonObject *meta = phos_obj_obj(ocs, "meta");
		const gchar *m = phos_obj_str(meta, "message");

		g_set_error(error, PHOS_HTTP_ERROR, PHOS_HTTP_ERROR_HTTP,
			    "HTTP %u%s%s", status, m ? ": " : "", m ? m : "");
		goto out;
	}
	if (!ocs || !json_object_has_member(ocs, "data")) {
		g_set_error(error, PHOS_HTTP_ERROR, PHOS_HTTP_ERROR_PARSE,
			    _("No OCS answer from %s"), url);
		goto out;
	}
	data = json_node_copy(json_object_get_member(ocs, "data"));
out:
	if (root)
		json_node_unref(root);
	g_bytes_unref(resp);
	g_free(url);
	return data;
}
