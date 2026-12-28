/*
 * Xiphos Bible Study Tool
 * display.cc -
 *
 * Copyright (C) 2000-2026 Xiphos Developer Team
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
#include <treekeyidx.h>

#include <osisxhtml.h>
#include <thmlxhtml.h>
#include <gbfxhtml.h>
#include <teixhtml.h>

#include <osisvariants.h>
#include <thmlvariants.h>
#include <swmgr.h>
#include <swmodule.h>
#include <versekey.h>

#include <regex.h>
#include <string.h>
#include <ctype.h>
#include <assert.h>

#include "xiphos_html/xiphos_html.h"

#include "main/display.hh"
#include "main/settings.h"
#include "main/global_ops.hh"
#include "main/sword.h"
#include "main/modulecache.hh"
#include "main/xml.h"

#include "gui/utilities.h"
#include "gui/bookmarks_treeview.h"
#include "gui/widgets.h"
#include "gui/dialog.h"

#include "backend/sword_main.hh"

#include "gui/debug_glib_null.h"

#include <glib/gstdio.h>

// for one-time content rendering.
extern ModuleCache::CacheMap ModuleMap;

// for tracking personal annotations.
typedef struct
{
	gchar *module;
	gchar *book;
	int chapter_verse;
	GString *annotation;
} marked_element;

typedef std::map<int, marked_element *> MC;
MC marked_cache;

gchar *marked_cache_modname = NULL, *marked_cache_book = NULL;

int footnote, xref;

// flag for having discovered (in)valid bible keys.
// used for e.g. navigating from a bible w/apocrypha
// to a tab with a non-apocrypha bible.
gboolean valid_scripture_key = TRUE;
const gchar *no_content =
    N_("<br/><br/><center><i>This module has no content at this point.</i></center>");

#define HTML_START \
	"<html><head><meta http-equiv=\"content-type\" content=\"text/html; charset=utf-8\" /> \
<style type=\"text/css\"><!-- \
A { text-decoration:none } \
*[dir=rtl] { text-align: right; } \
body { background-color:%s; color:%s; -webkit-column-count: %d ; margin-top: 0.1cm ; %s } \
td { %s } \
.introMaterial { font-style: italic; } \
a:link{ color:%s } %s %s \
.tagcolor a:link{ color:inherit !important } \
a.strongsword:link { color:inherit; text-decoration:underline dotted color-mix(in srgb, currentColor 60%%, transparent); text-underline-offset:0.2em; -webkit-user-drag:none } \
h3 { font-style: %s } --> \
%s</style> %s </head><body>"
// 11 interpolable values: bg/txt/link colors, columns, justify (2x, body+td),
// block, renderHeader, italic heading, mod.columns, external css.

#define	JUSTIFY_SELECT	(settings.justify_margins ? " text-align: justify ;" : "")
#define	ITALIC_SELECT	(ops->italic_headings ? "italic" : "bold" )

// CSS style blocks to control blocked strongs+morph output
// BOTH is when the user wants to see both types of markup.
// ONE is when he wants one or the other, so we can use a single
// specification which overlays both on top of one another.
#define CSS_BLOCK_BOTH                                                                            \
	" *        { line-height: 3.5em; }"                                                       \
	" .word    { position: relative; top:  0.0em; left: 0; }"                                 \
	" .strongs { position: absolute; top:  0.4em; left: 0; white-space: nowrap; z-index: 2 }" \
	" .morph   { position: absolute; top:  0.9em; left: 0; white-space: nowrap; z-index: 1 }" \
	" *[dir=rtl] .word { padding-left: 0.8em; }"                               \
	" *[dir=rtl] .strongs { top: 0.4em; left: auto; right: 0; }"                             \
	" *[dir=rtl] .morph { left: auto; right: 0; }"
#define CSS_BLOCK_ONE                                                                  \
	" *        { line-height: 2.7em; }"                                            \
	" .word    { position: relative; top:  0.0em; left: 0; }"                      \
	" .strongs { position: absolute; top:  0.4em; left: 0; white-space: nowrap; }" \
	" .morph   { position: absolute; top:  0.4em; left: 0; white-space: nowrap; }" \
	" *[dir=rtl] .word { padding-left: 0.8em; }"                               \
	" *[dir=rtl] .strongs { left: auto; right: 0; }"                               \
	" *[dir=rtl] .morph { left: auto; right: 0; }"

#define DOUBLE_SPACE " * { line-height: 2em ! important; }"

#define MAX_COLUMNS	8
#define CURRENT_COLUMNS	(((mf->columns_value >= 1) && (mf->columns_value <= MAX_COLUMNS)) ? mf->columns_value : settings.display_columns)

using namespace sword;
using namespace std;


//
// user annotation cache filling.
//

#define NUM_REPLACE 6

struct replace
{
	gchar c;
	gchar *s;
} replacement[NUM_REPLACE] = {
      // & must be first to avoid double-encoding
      {'&', (gchar *)"&amp;"},
      {'<', (gchar *)"&lt;"},
      {'>', (gchar *)"&gt;"},
      {'\n', (gchar *)"<br />"},
      {'"', (gchar *)"&quot;"},
      {'\'', (gchar *)"&apos;"},
};

// a macro to substitute the visually ugly presentation below.
// this puts all the decoration possible around a verse number.
#define PRETTYPRINT(v)                                             \
	(settings.verse_num_superscript ? superscript_start : ""), \
	    (settings.verse_num_bracket ? "[" : ""),               \
	    (settings.verse_num_bold ? bold_start : ""),           \
	    (v),                                                   \
	    (settings.verse_num_bold ? bold_end : ""),             \
	    (settings.verse_num_bracket ? "]" : ""),               \
	    (settings.verse_num_superscript ? superscript_end : "")

const char *bold_start = "<b>",
	   *bold_end = "</b>",
	   *superscript_start = "<sup>",
	   *superscript_end = "</sup>";

enum { COLOR_NONE, COLOR_TEXT, COLOR_BOTH } color_choices;
gchar    *color_chosen_fg, *color_chosen_bg;
marked_element *e;

void
markedCacheFill(const gchar *modname, gchar *key)
{
	gchar *s, *t, *err, *mhold;
	char *key_book = g_strdup(main_get_osisref_from_key((const char *)modname,
							    (const char *)key));
	// free the old cache.  first free contents, then the map itself.
	MC::iterator it;
	for (it = marked_cache.begin();
	     it != marked_cache.end();
	     ++it) {
		marked_element *e = (*it).second;
		g_free(e->module);
		g_string_free(e->annotation, TRUE);
		delete e;
	}
	marked_cache.clear();

	// tear apart the key (e.g. "Gen.1.1") just to get the book.
	*(s = strrchr(key_book, '.')) = '\0';
	*(t = strrchr(key_book, '.')) = '\0';

	// remember exactly what chapter this cache is for
	g_free(marked_cache_modname);
	g_free(marked_cache_book);
	marked_cache_modname = g_strdup(modname);
	marked_cache_book = g_strdup(key_book);

	// load up the annotation content
	if (xml_set_section_ptr("osisrefmarkedverses") && xml_get_label()) {
		marked_element *e = new marked_element;
		do {
			e->module = xml_get_label();
			s = xml_get_list();
			e->annotation = g_string_new(s);
			g_free(s);

			gchar *m = e->module;
			mhold = g_strdup(m);

			// tear apart "NASB Gen.1.1"
			if ((s = strrchr(m, '.')) == NULL) // rightmost dot
				goto fail;
			*s = '\0';
			if ((t = strrchr(m, '.')) == NULL) // .chapter.verse
				goto fail;
			*t = '\0';

			e->chapter_verse = (1000 * atoi(t + 1)) + atoi(s + 1);
			if ((s = strchr(m, ' ')) == NULL) // leftmost space
				goto fail;
			*(s++) = '\0';
			e->book = s;
			// now properly delimited: module & book, plus numeric c:v.

			g_free(mhold);

			// for fast reference: is this annotation relevant?
			if ((*m && (strcasecmp(m, modname) != 0)) ||
			    (strcasecmp(e->book, key_book) != 0)) {
				// junk: re-use same element in next loop.
				g_free(e->module);
				g_string_free(e->annotation, TRUE);
			} else {
				// replace embedded badness characters.
				for (int i = 0; i < NUM_REPLACE; ++i) {
					for (s = strchr(e->annotation->str, replacement[i].c);
					     s;
					     s = strchr(s + 1, replacement[i].c)) {
						(void)g_string_erase(e->annotation,
								     s - (e->annotation->str), 1);
						(void)g_string_insert(e->annotation,
								      s - (e->annotation->str),
								      replacement[i].s);
					}
				}
				// valid: insert + get fresh one to work with.
				marked_cache[e->chapter_verse] = e;
				e = new marked_element;
			}
		} while (xml_next_item() && xml_get_label());
		// remove extra element that we necessarily have at loop's end.
		delete e;
	}
	g_free(key_book);
	return;

fail:
	err = g_strdup_printf(_("Improperly encoded personal annotation label:\n'%s'"),
			      mhold);
	gui_generic_warning(err);
	g_free(err);
	g_free(key_book);
	return;
}

//
// user annotation cache checking: is "this verse" annotated?
//
marked_element *
markedCacheCheck(int thisChapterVerse)
{
	MC::iterator it = marked_cache.find(thisChapterVerse);
	if (it != marked_cache.end())
		return (*it).second;
	return NULL;
}

//
// utility function to blank `<img src="foo.jpg" />' content from text.
//
void
ClearImages(gchar *text)
{
	gchar *s;

	for (s = strstr(text, "<img "); s; s = strstr(s, "<img ")) {
		gchar *t;
		if ((t = strchr(s + 4, '>'))) {
			while (s <= t)
				*(s++) = ' ';
		} else {
			XI_message(("ClearImages: no img end: %s\n", s));
			return;
		}
	}
}

//
// utility function to blank font names `<font face="..." />' in text.
//

#define	CLEAR_FONT_NAME		"<font face=\""
#define	CLEAR_FONT_NAME_LENGTH	12

void
ClearFontFaces(gchar *text)
{
	gchar *s;

	// huge assumption: no nested <font> specs: <font face="">
	// is never followed by another <font anything> before </font>.
	for (s = strstr(text, CLEAR_FONT_NAME); s; s = strstr(s, CLEAR_FONT_NAME)) {
		gchar *t;
		s += CLEAR_FONT_NAME_LENGTH;
		if ((t = strchr(s, '"'))) {
			while (s < t)
				*(s++) = '.';
		} else {
			XI_message(("ClearFontFaces: no closing double quote: %s\n", s));
			return;
		}
	}
}

//
// retrieve the content of the module's personal css
//
static const char *stylefile =
    "style.css"; // default name, per module.
static const char *default_stylefile =
    "default-style.css"; // default name, overall.

const gchar *get_css_references(SWModule &module)
{
	static string css; // static -> safe to return it

	// assume nothing will be available.
	css = "";

	// non-specific CSS for all module displays.
	char *css_file = g_build_filename(settings.gSwordDir,
					  default_stylefile, NULL);

	if (g_file_test(css_file, G_FILE_TEST_EXISTS)) {
#ifdef WIN32
		gchar *url = main_local_media_url(css_file);
		if (url) {
			css += (string) "<link rel=\"stylesheet\" type=\"text/css\" href=\""
			       + url + "\" />";
			g_free(url);
		}
#else
		css += (string) "<link rel=\"stylesheet\" type=\"text/css\" href=\""
		       + "file:" + css_file + "\" />";
#endif
	}
	g_free(css_file);

	// construct path to module's CSS.
	char *datapath = main_get_mod_config_entry(module.getName(), "AbsoluteDataPath");
	char *prefcss = main_get_mod_config_entry(module.getName(), "PreferredCSSXHTML");

	// module-specific CSS.
	css_file = g_build_filename(datapath, (prefcss ? prefcss : stylefile), NULL);

	if (g_file_test(css_file, G_FILE_TEST_EXISTS)) {
#ifdef WIN32
		gchar *url = main_local_media_url(css_file);
		if (url) {
			css += (string) "<link rel=\"stylesheet\" type=\"text/css\" href=\""
			       + url + "\" />";
			g_free(url);
		}
#else
		css += (string) "<link rel=\"stylesheet\" type=\"text/css\" href=\""
		       + "file:" + css_file + "\" />";
#endif
	}
	g_free(css_file); // get rid of old one first.

	return css.c_str();
}

//
// utility function for block_render() below.
// having a word + annotation in hand, stuff them into the buffer.
// span class names are from CSS_BLOCK macros.
// we garbage-collect here so block_render doesn't have to.
//

#define ALIGN_WORD "&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;"

void
block_dump(SWBuf &rendered,
	   const char **word,
	   const char **strongs,
	   const char **morph)
{
	int wlen, min_length, slen, mlen;
	char *s, *s0, *t;

	// unannotated words need no help.
	if (*word && (*strongs == NULL) && (*morph == NULL)) {
		rendered += "<span class=\"word\">";
		rendered += *word;
		rendered += "</span>";
		g_free((char *)*word);
		*word = NULL;
		rendered += " ";
		return;
	}

	if (*word == NULL) {
		// we need to cobble up something to take the place of
		// a word, in order that the strongs/morph not overlay.
		*word = g_strdup(ALIGN_WORD);
	}

	rendered += "<span class=\"word\">";
	if (*strongs) {
		s = g_strrstr(*strongs, "</a>");
		*s = '\0';
		t = (char *)strrchr(*strongs, '>') + 1;
		// correct weird NASB lexicon references.
		if ((s0 = (char *)strchr(*strongs, '!'))) {
			do {
				*s0 = *(s0 + 1);
				++s0;
			} while (*s0 != '"');
			*s0 = ' ';
		}
		*s = '<';
		slen = s - t;
		s = (char *)strstr(*strongs, "&lt;");
		*s = *(s + 1) = *(s + 2) = *(s + 3) = ' ';
		s = strstr(s, "&gt;");
		*s = *(s + 1) = *(s + 2) = *(s + 3) = ' ';

		// gross hack needed to handle new class="..." in sword -r2512.
		if ((s = (char *)strstr(*strongs, " class=\"strongs\">"))) {
			memcpy(s, ">                ", 17);
			if ((s = (char *)strstr(s, " class=\"strongs\">")))
				memcpy(s, ">                ", 17);
		}
	} else
		slen = 0;

	if (*morph) {
		s = s0 = (char *)g_strrstr(*morph, "\">") + 2;
		t = strchr(s, '<');
		for (/* */; s < t; ++s)
			if (isupper(*s))
				*s = tolower(*s);
		for (s = strchr(s0, ' '); s && (s < t); s = strchr(s, ' '))
			*s = '-';
		s = g_strrstr(*morph, "</a>");
		*s = '\0';
		t = (char *)strrchr(*morph, '>') + 1;
		*s = '<';
		mlen = s - t;
		s = (char *)strchr(*morph, '(');
		*s = ' ';
		s = strrchr(s, ')');
		*s = ' ';

		// gross hack needed to handle new class="..." in sword -r2512.
		if ((s = (char *)strstr(*morph, " class=\"morph\">"))) {
			memcpy(s, ">              ", 15);
			if ((s = (char *)strstr(s, " class=\"morph\">")))
				memcpy(s, ">              ", 15);
		}
	} else
		mlen = 0;

	min_length = 2 + max(slen, mlen);

	rendered += *word;

	for (wlen = strlen(*word); wlen <= min_length; ++wlen)
		rendered += "&nbsp;";

	g_free((char *)*word);
	*word = NULL;

	rendered += "<span class=\"strongs\"><sup>";
	rendered += (*strongs ? *strongs : "&nbsp;");
	rendered += "</sup></span>";
	if (*strongs)
		g_free((char *)*strongs);
	*strongs = NULL;

/* truncate long Hebrew morph codes: remove pronominal suffix segment */
	if (*morph) {
		char *anchor_start = (char *)g_strrstr(*morph, "\">") + 2;
		char *anchor_end = (char *)strstr(anchor_start, "</a>");
		if (anchor_start && anchor_end) {
			/* count slashes */
			char *first_slash = strchr(anchor_start, '/');
			if (first_slash && first_slash < anchor_end) {
				char *second_slash = strchr(first_slash + 1, '/');
				if (second_slash && second_slash < anchor_end) {
					/* 2 segments: hr/ncmsc/sp2mp → truncate at second slash */
					memmove(second_slash, anchor_end,
						strlen(anchor_end) + 1);
				} else {
					/* 1 segment: check if suffix is pronominal (sp/sd) */
					char *seg = first_slash + 1;
					if ((seg[0] == 's' && (seg[1] == 'p' || seg[1] == 'd'))
					    || (seg[0] == 'S' && (seg[1] == 'p' || seg[1] == 'd'))) {
						memmove(first_slash, anchor_end,
							strlen(anchor_end) + 1);
					}
				}
			}
		}
	}

	rendered += "<span class=\"morph\"><sup>";
	rendered += (*morph ? *morph : "&nbsp;");
	rendered += "</sup></span>";
	if (*morph)
		g_free((char *)*morph);
	*morph = NULL;

	rendered += "</span> <span class=\"word\">&nbsp;</span>";
}

//
// re-process a block of text so as to envelope its strong's and morph
// references in <span> blocks which will be interpreted by the CSS
// directives to put each ref immediately below the word it annotates.
// this keeps the text linearly readable while providing annotation.
//
// secondary interface.
// text destination is provided, ready to go.
// this means we are able to recurse when needed.

#define EMPTY_WORD ""

void
block_render_secondary(const char *text,
		       SWBuf &rendered)
{
	const char *word = NULL,
		   *strongs = NULL,
		   *morph = NULL;
	int bracket;
	const char *s;
	char *t, *u;

	for (s = text; *s; ++s) {
		switch (*s) {
		case ' ':
		case '\t':
			break;

		case '<':
			// <token> causes a lot of grief, because we must
			// keep it bound with its </token> terminator,
			// esp. because anchors contain <small></small>. *sigh*
			// i believe we see only anchors + font switches here.
			if ((((*(s + 1) == 'a') || (*(s + 1) == 'A')) && (*(s + 2) == ' ')) ||
			    (((*(s + 1) == 'b') || (*(s + 1) == 'B') ||
			      (*(s + 1) == 'i') || (*(s + 1) == 'I') ||
			      (*(s + 1) == 'u') || (*(s + 1) == 'U')) &&
			     (*(s + 2) == '>'))) {
				if (word)
					block_dump(rendered, &word, &strongs, &morph);

				static char end[5] = "</X>";
				end[2] = *(s + 1);
			again:
				if ((t = strstr((char *)s, end)) == NULL) {
					XI_warning(("No %s in %s\n", end, s));
					break;
				}

				// yet another nightmare:
				// if the markup results in e.g. doubled <i>
				// (bogus "<hi><hi>word</hi></hi>"),
				// then we will mis-assess termination.
				// so we search for the same markup embedded within.
				// if we find an internal set, we just wipe it out.
				static char embedded[4] = "<X>";
				embedded[1] = *(s + 1);
				if ((u = g_strstr_len(s + 3, t - (s + 3), embedded))) {
					*u = *(u + 1) = *(u + 2) =
					    *t = *(t + 1) = *(t + 2) = *(t + 3) = ' ';
					goto again; // yuck, yes, i know...
				}

				// nasb eph 5:31: whole verse is an italicized
				// quotation of gen 2:24...containing strongs.
				// in event of font switch, output bare switch
				// controls but recurse on content within.
				if ((*(s + 1) == 'a') || (*(s + 1) == 'A')) {
					// <a href> anchor -- uninteresting.
					t += 4;
					word = g_strndup(s, t - s);
					s = t - 1;
				} else {
					// font switch nightmare.
					word = g_strndup(s, 3);
					rendered += word;
					g_free((char *)word);
					word = g_strndup(s + 3, t - (s + 3));
					block_render_secondary(word, rendered);
					g_free((char *)word);
					word = NULL;
					rendered += end;
					s = t + 3;
				}
				break;
			} else if (!strncmp(s + 1, "small>", 6)) {
				// strongs and morph are bounded by "<small>".
				if ((t = strstr((char *)s, "</small>")) == NULL) {
					XI_warning(("No </small> in %s\n", s));
					break;
				}
				t += 8;
				// this is very dicey -- phenomenological/
				// observable about Sword filters' provision.
				// strongs: "<em>&lt;...&gt;</em>"
				// morph:   "<em>(...)</em>"
				// if Sword ever changes this, we're dead.
				const char *u = s + 11;
				while ((*u != '(') && (*u != '&'))
					++u; // it has to be one or the other.
				if (*u == '(') {
					if (morph) {
						block_dump(rendered, &word, &strongs, &morph);
						word = g_strdup(EMPTY_WORD);
					}
					morph = g_strndup(s, t - s);
				} else {
					if (strongs) {
						block_dump(rendered, &word, &strongs, &morph);
						word = g_strdup(EMPTY_WORD);
					}
					strongs = g_strndup(s, t - s);
				}
				s = t - 1;
				break;
			}
		// ...fall through to ordinary text...
		// (includes other "<>"-bounded markup.)

		default:
			if (word)
				block_dump(rendered, &word, &strongs, &morph);

			// here's an unfortunate problem.  consider:
			// L<font size="-1">ORD</font> followed by strongs.
			// the SPC breaks it into 2 "words", very badly.
			// we need to track <> use to get it as *1* word,
			// before we capture the strongs, or just the latter
			// half of it ("size=...") goes inside the <span>.
			bracket = 0;
			word = s;
			do {
				while ((*s == ' ') || (*s == '\t'))
					s++;
				for (/* */;
				     *s && (*s != ' ') && (*s != '\t');
				     ++s) {
					if (*s == '<') {
						if (!strncmp(s + 1, "small>", 6) ||
						    ((*(s + 1) == 'a') &&
						     (*(s + 2) == ' '))) {
							// "break 2;"
							goto outword;
						}
						bracket++;
					} else if (*s == '>')
						bracket--;
					assert(bracket >= 0);
				}
			} while (bracket != 0);
		outword:
			word = g_strndup(word, s - word);
			s--;
		}
	}
	if (word || strongs || morph)
		block_dump(rendered, &word, &strongs, &morph);
}

// entry interface.
// initializes for secondary interface.
const char *
block_render(const char *text)
{
	static SWBuf rendered;

	rendered = "";
	block_render_secondary(text, rendered);
	return rendered.c_str();
}

//
// Strong's shown as underlined words, rather than numbers in blocks.
//
static void
underline_word(std::string &out,
	       size_t &start,
	       size_t end,
	       const std::string &href)
{
	if (start == std::string::npos) {
		// A reference having no word of its own gets a small marker instead.
		out += "<span class=\"strongs\"><sup><a " + href + ">+</a></sup></span>";
		return;
	}
	out.insert(end, "</a>");
	out.insert(start, "<a class=\"strongsword\" " + href + ">");
	start = std::string::npos;
}

static const char *
underline_render(const char *text)
{
	static std::string out;
	// word's extent in out
	size_t start = std::string::npos;
	size_t end = 0;

	bool open = false; // can the word still grow?
	int depth = 0;	   // markup within the word
	const char *s, *t;

	out = "";
	for (s = text; *s; s = t) {
		if (!strncasecmp(s, "<small>", 7) && (t = strcasestr(s, "</small>"))) {
			std::string ref(s, t - s);
			size_t href = ref.find("href=\"");
			size_t quote = (href == std::string::npos)
					   ? href
					   : ref.find('"', href + 6);

			t += 8;
			if ((quote != std::string::npos) &&
			    (ref.find("action=showStrongs") != std::string::npos))
				underline_word(out, start, end,
					       ref.substr(href, quote + 1 - href));
			else
				out.append(s, t - s);
			open = false;
		} else if (!strncasecmp(s, "<a ", 3) &&
			   (t = strcasestr(s, "</a>"))) {
			// anchors can't nest, so a word can't extend past one.
			t += 4;
			out.append(s, t - s);
			open = false;
		} else if ((*s == '<') && (t = strchr(s, '>'))) {
			++t;
			out.append(s, t - s);
			if ((s[1] == '!') || !strncasecmp(s, "<br", 3) ||
			    ((s[1] == '/') && (--depth < 0)))
				open = false;
			else if ((s[1] != '/') && (t[-2] != '/'))
				++depth;
			if (open && (depth == 0))
				end = out.length();
		} else {
			gunichar c = g_utf8_get_char_validated(s, -1);
			bool valid = g_unichar_validate(c);

			t = valid ? g_utf8_next_char(s) : s + 1;
			if ((*s == '&') && (s[strcspn(s, "; <")] == ';')) {
				t = strchr(s, ';') + 1;
				open = false;
			} else if (valid && (g_unichar_isspace(c) || (c == 0x2014)))
				open = false; // U+2014: em dash joins 2 words
			else if (!open && !(valid && g_unichar_ispunct(c))) {
				open = true;
				depth = 0;
				start = out.length();
			}
			out.append(s, t - s);
			if (open && (depth == 0) && !(valid && g_unichar_ispunct(c)))
				end = out.length();
		}
	}
	return out.c_str();
}

//
// in-place removal of inconvenient-to-the-user content, and note/xref marking.
//
GString *
CleanupContent(GString *text,
	       GLOBAL_OPS *ops,
	       const char *name,
	       bool reset = true)
{
	if (ops->strongs_underline)
		g_string_assign(text, underline_render(text->str));

	if (ops->image_content == 0)
		ClearImages((gchar *)text->str);
	else if ((ops->image_content == -1) && // "unknown"
		 (strcasestr(text->str, "<img ") != NULL)) {
		ops->image_content = 1; // now known.
		main_save_module_options(name, "Image Content", 1);
	}
	if (ops->respect_font_faces == 0)
		ClearFontFaces((gchar *)text->str);
	else if ((ops->respect_font_faces == -1) && // "unknown"
		 (strcasestr(text->str, CLEAR_FONT_NAME) != NULL)) {
		ops->respect_font_faces = 1; // now known.
		main_save_module_options(name, "Respect Font Faces", 1);
	}

	gint pos;
	gchar value[50], *reported, *s = text->str;

	// test for any 'n="X"' content.  if so, use it directly.
	if ((reported = backend->get_entry_attribute("Footnote", "1", "n", false))) {
		g_free(reported); // dispose of test junk.
	}
	// otherwise we simply count notes & xrefs through the verse.
	else if (ops->xrefnotenumbers) {
		while ((s = strstr(s, "*n"))) {
			g_snprintf(value, 5, "%d", ++footnote);
			pos = s - (text->str) + 2;
			text = g_string_insert(text, pos, value);
			s = text->str + pos + 1;
		}

		s = text->str;
		while ((s = strstr(s, "*x"))) {
			g_snprintf(value, 5, "%d", ++xref);
			pos = s - (text->str) + 2;
			text = g_string_insert(text, pos, value);
			s = text->str + pos + 1;
		}
	}

	return text;
}

//
// utility function to fill headers from verses.
//
void
CacheHeader(ModuleCache::CacheVerse &cVerse,
	    SWModule &mod,
	    GLOBAL_OPS *ops, BackEnd *be)
{
	int x = 0;
	gchar heading[32];
	const gchar *preverse;
	SWBuf preverse2;
	GString *text = g_string_new("");

	cVerse.SetHeader("");

	sprintf(heading, "%d", x);
	while ((preverse = be->get_entry_attribute("Heading", "Preverse",
						   heading)) != NULL) {
		preverse2 = mod.renderText(preverse);
		g_string_printf(text,
				"%s",
				((((ops->strongs || ops->lemmas) ||
				   ops->morphs) &&
				  !ops->strongs_underline)
				     ? block_render(preverse2.c_str())
				     : preverse2.c_str()));
		text = CleanupContent(text, ops, mod.getName(), false);

		cVerse.AppendHeader(text->str);
		g_free((gchar *)preverse);
		++x;
		sprintf(heading, "%d", x);
	}
	g_string_free(text, TRUE);
}

void
set_morph_order(SWModule &imodule)
{
	for (FilterList::const_iterator it =
		 imodule.getRenderFilters().begin();
	     it != imodule.getRenderFilters().end();
	     ++it) {
		OSISXHTML *f = dynamic_cast<OSISXHTML *>(*it);
		if (f)
			f->setMorphFirst();
	}
}

void
set_render_numbers(SWModule &imodule, GLOBAL_OPS *ops)
{
	// if we have not yet determined options, don't bother.
	if (!ops)
		return;

	for (FilterList::const_iterator it =
		 imodule.getRenderFilters().begin();
	     it != imodule.getRenderFilters().end();
	     ++it) {
		OSISXHTML *f1 = dynamic_cast<OSISXHTML *>(*it);
		if (f1)
			f1->setRenderNoteNumbers((ops->xrefnotenumbers != 0));
		ThMLXHTML *f2 = dynamic_cast<ThMLXHTML *>(*it);
		if (f2)
			f2->setRenderNoteNumbers((ops->xrefnotenumbers != 0));
		GBFXHTML *f3 = dynamic_cast<GBFXHTML *>(*it);
		if (f3)
			f3->setRenderNoteNumbers((ops->xrefnotenumbers != 0));
		TEIXHTML *f4 = dynamic_cast<TEIXHTML *>(*it);
		if (f4)
			f4->setRenderNoteNumbers((ops->xrefnotenumbers != 0));
	}
}

//
// display of commentary by chapter.
//
char
GTKEntryDisp::displayByChapter(SWModule &imodule, int columns)
{
	imodule.setSkipConsecutiveLinks(true);

	VerseKey *key = (VerseKey *)(SWKey *) imodule;
	bool before_curVerse(true);
	int curVerse = key->getVerse();
	int curChapter = key->getChapter();
	int curBook = key->getBook();
	int curTest = key->getTestament();
	gchar *buf;
	const char *ModuleName = imodule.getName();
	GString *rework; // for image size analysis rework.
	footnote = xref = 0;

	// we come into this routine with swbuf init'd with
	// boilerplate html startup, plus ops and mf ready.

	cache_flags = ConstructFlags(ops);
	is_rtol = main_is_mod_rtol(ModuleName);

	strongs_and_morph = ((ops->strongs || ops->lemmas) &&
			     ops->morphs);
	strongs_or_morph = ((ops->strongs || ops->lemmas) ||
			    ops->morphs) &&
			   !ops->strongs_underline;
	if (strongs_and_morph)
		set_morph_order(imodule);
	set_render_numbers(imodule, ops);

	// open the table.
	if (settings.showversenum) {
		swbuf.appendFormatted("<font face=\"%s\"><table border=\"0\""
				      " cellpadding=\"5\" cellspacing=\"0\">",
				      ((mf->old_font) ? mf->old_font : ""));
	}

	for (key->setVerse(1);
	     (key->getBook() == curBook) && (key->getChapter() == curChapter) && !imodule.popError();
	     imodule++) {

		ModuleCache::CacheVerse &cVerse =
			ModuleMap[ModuleName][curTest][curBook][curChapter][key->getVerse()];

		// use the module cache rather than re-accessing Sword.
		// but editable personal commentaries don't use the cache.
		if (!cVerse.CacheIsValid(cache_flags) &&
		    (backend->module_type(imodule.getName()) != PERCOM_TYPE)) {
			rework = g_string_new(strongs_or_morph
						  ? block_render(imodule.renderText().c_str())
						  : imodule.renderText().c_str());
			rework = CleanupContent(rework, ops, imodule.getName());
			cVerse.SetText(rework->str, cache_flags);
		} else {
			if (backend->module_type(imodule.getName()) == PERCOM_TYPE)
				rework = g_string_new(strongs_or_morph
							  ? block_render(imodule.getRawEntry())
							  : imodule.getRawEntry());
			else
				rework = g_string_new(cVerse.GetText());
		}

		if (!cVerse.HeaderIsValid())
			CacheHeader(cVerse, imodule, ops, backend);
		if (cache_flags & ModuleCache::Headings) {
			swbuf.append(settings.imageresize
					 ? AnalyzeForImageSize(cVerse.GetHeader(), CURRENT_COLUMNS,
							       GDK_WINDOW(gtk_widget_get_window(gtkText)))
					 : cVerse.GetHeader() /* left as-is */);
		} else
			cVerse.InvalidateHeader();

		// add an anchor for where in the chapter we are.
		// (commentaries can have big sections on 1 verse [<hr>],
		// and many missing verses [<a name>].)
		if ((curVerse != 1) && // not at top of pane
		    ((curVerse == key->getVerse()) ||
		     (before_curVerse && (key->getVerse() > curVerse)))) {
			buf = NULL;
			swbuf.appendFormatted("<tr><td>%s<hr/></td><td><hr/></td></tr>",
					      // repeated conditional check here
					      ((before_curVerse &&
						(key->getVerse() > curVerse))
					       ? (buf = g_strdup_printf(
							  "<a name=\"%d\"> </a>", curVerse))
					       : ""));
			g_free(buf);
		}

		swbuf.append("<tr>");

		// insert verse numbers
		char *num = main_format_number(key->getVerse());

		swbuf.appendFormatted((settings.showversenum
				       ? "<td valign=\"top\" align=\"right\">"
				       "<a name=\"%d\" href=\"sword:///%s\">"
				       "<font size=\"%+d\" color=\"%s\">%s%s%s%s%s%s%s</font></a></td>"
				       : "<p/><a name=\"%d\"> </a>"),
				      key->getVerse(),
				      (char *)key->getText(),
				      settings.verse_num_font_size + settings.base_font_size,
				      settings.bible_verse_num_color,
				      PRETTYPRINT(num));
		g_free(num);

		if (settings.showversenum) {
			swbuf.appendFormatted("<td><font size=\"%+d\">",
					      mf->old_font_size_value);
		}
		swbuf.append(settings.imageresize
				 ? AnalyzeForImageSize(rework->str, columns,
						       GDK_WINDOW(gtk_widget_get_window(gtkText)))
				 : rework->str /* left as-is */);
		if (settings.showversenum)
			swbuf.append("</font></td>");

		swbuf.append("</tr>");
		before_curVerse = (key->getVerse() < curVerse);
	}

	// if we haven't gotten around to placing the anchor, do so now.
	if (before_curVerse) {
		swbuf.appendFormatted("<tr><td><a name=\"%d\"> </a><hr/></td><td><hr/></td></tr>",
				      curVerse);
	}

	// close the table.
	if (settings.showversenum)
		swbuf.append("</table></font>");
	swbuf.append("</div></font></body></html>");

	buf = g_strdup_printf("%d", curVerse);
	HtmlOutput((char *)swbuf.c_str(), gtkText, mf, buf);
	g_free(buf);

	free_font(mf);
	mf = NULL;
	g_free(ops);
	ops = NULL;
	return 0;
}

//
// general display of entries: commentary, genbook, lexdict
//
static void
_render_display_level(SWModule &imodule, unsigned long offset,
                      int max_level, int cur_level, SWBuf &combined)
{
	TreeKeyIdx *treekey = (TreeKeyIdx *)imodule.getKey();
	treekey->setOffset(offset);
	imodule.getRawEntry(); // snap to entry

	const char *raw = imodule.getRawEntry();
	if (raw && *raw) {
		if (combined.length() > 0)
			combined += "<br/><hr/>";
		combined += imodule.renderText().c_str();
	}

	if (cur_level < max_level && treekey->hasChildren()) {
		treekey->firstChild();
		unsigned long child_offset = treekey->getOffset();
		bool has_next = true;
		while (has_next) {
			_render_display_level(imodule, child_offset,
					      max_level, cur_level + 1,
					      combined);
			// reposition after recursion
			treekey->setOffset(child_offset);
			imodule.getRawEntry();
			has_next = treekey->nextSibling() && !treekey->popError();
			if (has_next)
				child_offset = treekey->getOffset();
		}
		// restore to current node
		treekey->setOffset(offset);
		imodule.getRawEntry();
	}
}

char
GTKEntryDisp::display(SWModule &imodule)
{
	if (!gtk_widget_get_realized(GTK_WIDGET(gtkText)))
		gtk_widget_realize(gtkText);

	const char *abbreviation = main_name_to_abbrev(imodule.getName());
	buf = mod_column_count = NULL;
	mf = get_font(imodule.getName());
	swbuf = "";
	footnote = xref = 0;

	ops = main_new_globals(imodule.getName());

	GString *rework; // for image size analysis rework.

	imodule.getRawEntry(); // snap to entry
	main_set_global_options(ops);

	strongs_and_morph = ((ops->strongs || ops->lemmas) &&
			     ops->morphs);
	strongs_or_morph = ((ops->strongs || ops->lemmas) ||
			    ops->morphs) &&
			   !ops->strongs_underline;
	if (strongs_and_morph)
		set_morph_order(imodule);
	set_render_numbers(imodule, ops);

	if (mf->columns_value != -1) {
		mf->columns_value = CURRENT_COLUMNS;	// restrict [ 1..MAX_COLUMNS ].
		mod_column_count = g_strdup_printf(" body { -webkit-column-count: %d } ", mf->columns_value);
	}

	swbuf.appendFormatted(HTML_START // //bgcolor=\"%s\" text=\"%s\" link=\"%s\">"
			      "<font face=\"%s\" size=\"%+d\">"
			      "[<a href=\"passagestudy.jsp?action=showModInfo&value=%s&module=%s\">"
			      "<font color=\"%s\">*%s*</font></a>]<br/>",
			      settings.bible_bg_color,
			      settings.bible_text_color,
			      settings.display_columns,
			      JUSTIFY_SELECT, JUSTIFY_SELECT,
			      settings.link_color,
			      (strongs_and_morph // both
				   ? CSS_BLOCK_BOTH
				   : (strongs_or_morph // either
					  ? CSS_BLOCK_ONE
					  : (ops->doublespace // neither
						 ? DOUBLE_SPACE
						 : ""))),
			      imodule.getRenderHeader(),
			      ITALIC_SELECT,
			      (mod_column_count ? mod_column_count : ""),
			      get_css_references(imodule),
			      ((mf->old_font) ? mf->old_font : ""),
			      mf->old_font_size_value,
			      imodule.getDescription(),
			      imodule.getName(),
			      settings.bible_verse_num_color,
			      (abbreviation ? abbreviation : imodule.getName()));

	if (mod_column_count)	/* not empty => we created it, so free it. */
		g_free(mod_column_count);

	swbuf.appendFormatted("<div dir=%s>",
			      ((is_rtol && !ops->transliteration)
				   ? "rtl"
				   : "ltr"));

	if (!valid_scripture_key) {
		swbuf.append(no_content);
		swbuf.append("</div></font></body></html>");
		HtmlOutput((char *)swbuf.c_str(), gtkText, mf, NULL);
		free_font(mf);
		mf = NULL;
		g_free(ops);
		ops = NULL;
		return 0;
	}

	//
	// the rest of this routine is irrelevant if we are
	// instead heading off to show a whole chapter
	// (this option can be enabled only in commentaries.)
	//
	if (ops->commentary_by_chapter)
		return displayByChapter(imodule, CURRENT_COLUMNS);

	// we will use the module cache for regular commentaries,
	// which navigate/change a lot, whereas pers.comms, lexdicts,
	// and genbooks still do fresh access every time -- the nature
	// of those modules' use won't buy much with a module cache.

	// there is some unfortunate but unavoidable code duplication
	// for handling potential clearing of images, due to the
	// difference in how modules are being accessed.

	int modtype = backend->module_type(imodule.getName());
	if (modtype == COMMENTARY_TYPE) {
		VerseKey *key = (VerseKey *)(SWKey *) imodule;
		cache_flags = ConstructFlags(ops);
		const char *ModuleName = imodule.getName();

		ModuleCache::CacheVerse &cVerse = ModuleMap
		    [ModuleName]
		    [key->getTestament()]
		    [key->getBook()]
		    [key->getChapter()]
		    [key->getVerse()];

		// use the module cache rather than re-accessing Sword.
		if (!cVerse.CacheIsValid(cache_flags)) {
			rework = g_string_new(strongs_or_morph
						  ? block_render(imodule.renderText().c_str())
						  : imodule.renderText().c_str());
			rework = CleanupContent(rework, ops, imodule.getName());
			cVerse.SetText(rework->str, cache_flags);
		} else
			rework = g_string_new(cVerse.GetText());
	} else {
		if ((modtype == PERCOM_TYPE) ||
		    (modtype == PRAYERLIST_TYPE))
			rework = g_string_new(strongs_or_morph
					      ? block_render(imodule.getRawEntry())
					      : imodule.getRawEntry());
		else {
			// respect DisplayLevel for genbooks (BOOK_TYPE):
			const char *dl_str = imodule.getConfigEntry("DisplayLevel");
			int display_level = dl_str ? atoi(dl_str) : 1;
			if (display_level <= 1) {
				rework = g_string_new(strongs_or_morph
							  ? block_render(imodule.renderText().c_str())
							  : imodule.renderText().c_str());
			} else {
				SWMgr *mgr = backend->get_mgr();
				SWModule *mod = mgr->Modules[imodule.getName()];
				TreeKeyIdx *treekey = dynamic_cast<TreeKeyIdx *>(mod->getKey());
				if (!treekey) {
					rework = g_string_new(imodule.renderText().c_str());
				} else {
					TreeKeyIdx saved = *treekey;
					SWBuf combined = "";
					_render_display_level(*mod, saved.getOffset(),
							      display_level, 1, combined);
					treekey->setOffset(saved.getOffset());
					mod->getRawEntry();
					rework = g_string_new(strongs_or_morph
								  ? block_render(combined.c_str())
								  : combined.c_str());
				}
			}
		}
		rework = CleanupContent(rework, ops, imodule.getName());
	}

	swbuf.append(settings.imageresize
			 ? AnalyzeForImageSize(rework->str, CURRENT_COLUMNS,
					       GDK_WINDOW(gtk_widget_get_window(gtkText)))
			 : rework->str /* left as-is */);

	swbuf.append("</div></font></body></html>");

	HtmlOutput((char *)swbuf.c_str(), gtkText, mf, NULL);

	free_font(mf);
	mf = NULL;
	g_free(ops);
	ops = NULL;
	return 0;
}

GString *
GTKChapDisp::introMaterial(SWModule &imodule, int thisChapter)
{
	GString *intro = g_string_new(NULL);

	//
	// displayable content at 0:0 and n:0.
	//
	char oldAutoNorm = key->isAutoNormalize();
	key->setAutoNormalize(0);

	bool started_intro = false;

	for (int i = 0; i < 2; ++i) {
		// Get chapter 0 iff we're in chapter 1.
		if ((i == 0) && (thisChapter != 1))
			continue;

		key->setChapter(i * thisChapter);
		key->setVerse(0);

		buf = g_strdup_printf("%s", strongs_or_morph
						? block_render(imodule.renderText().c_str())
						: (ops->strongs_underline
						       ? underline_render(imodule.renderText().c_str())
						       : imodule.renderText().c_str()));

		if ((buf != NULL) && (strlen(buf) > 0))
		{
			if (!started_intro)
			{
				g_string_append(intro, "<div class=\"introMaterial\">");
				started_intro = true;
			}

			g_string_append(intro,
					(settings.imageresize
					 ? AnalyzeForImageSize(buf, CURRENT_COLUMNS,
							       GDK_WINDOW(gtk_widget_get_window(gtkText)))
					 : buf));
			g_string_append(intro, "<br />");
			g_free(buf);
		}
	}

	if (started_intro)
		g_string_append(intro, "</div>");		// finish what we started.

	key->setAutoNormalize(oldAutoNorm);

	key->setTestament(curTest);
	key->setBook(curBook);
	key->setChapter(curChapter);
	key->setVerse(curVerse);

	return intro;
}

void
GTKChapDisp::getVerseBefore(SWModule &imodule)
{
	char *num;

	key->setVerse(1);
	imodule--;

	if (imodule.popError()) {
		imodule++;	// restore position because we're at beginning

		swbuf.appendFormatted("<a name=\"TOP\"></a><div style=\"text-align: center\">"
				      "<p><b><font size=\"%+d\">%s</font></b></p></div>",
				      1 + mf->old_font_size_value,
				      imodule.getDescription());
	} else {

		if (strongs_and_morph)
			set_morph_order(imodule);
		set_render_numbers(imodule, ops);

		num = main_format_number(key->getVerse());
		swbuf.appendFormatted((settings.showversenum
				       ? "&nbsp;<a name=\"0\" href=\"sword:///%s\">"
				       "<font size=\"%+d\" color=\"%s\">%s%s%s%s%s%s%s</font>&nbsp;"
				       : "&nbsp;<a name=\"0\"> </a>"),
				      (char *)key->getText(),
				      (settings.versestyle
				       ? settings.verse_num_font_size + settings.base_font_size
				       : settings.base_font_size - 2),
				      settings.bible_verse_num_color,
				      PRETTYPRINT(num));
		g_free(num);

		swbuf.appendFormatted("<font color=\"%s\">%s</font>%s%s<br/><a name=\"TOP\"></a>%s",
				      settings.bible_text_color,
				      (strongs_or_morph
					   ? block_render(imodule.renderText().c_str())
					   : (ops->strongs_underline
						  ? underline_render(imodule.renderText().c_str())
						  : imodule.renderText().c_str())),
				      (settings.showversenum ? "</a>" : ""),
				      // extra break when excess strongs/morph space.
				      (strongs_or_morph ? "<br/>" : ""),
				      (ops->headings ? "<hr/>" : ""));

		imodule++;	// restore position after getting "before" verse
	}

	buf = NULL;
}

void
GTKChapDisp::getVerseAfter(SWModule &imodule)
{
	imodule++;
	if (imodule.popError()) {
		swbuf.appendFormatted("%s<hr/><div style=\"text-align: center\"><p><b>%s</b></p></div>",
				      // extra break when excess strongs/morph space.
				      (strongs_or_morph ? "<br/><br/>" : ""),
				      imodule.getDescription());
	} else {
		char *num = main_format_number(key->getChapter());

		swbuf.appendFormatted((ops->display_chapter_N
				       ? "%s%s<div style=\"text-align: center\"><b>%s %s</b></div>"
				       : "%s%s" ),
				      (strongs_or_morph ? "<br/><br/>" : ""),
				      (ops->headings ? "<hr/>" : ""),
				      _("Chapter"), num);
		g_free(num);

		num = main_format_number(key->getVerse());
		swbuf.appendFormatted((settings.showversenum
				       ? "&nbsp;<a name=\"0\" href=\"sword:///%s\">"
				       "<font size=\"%+d\" color=\"%s\">%s%s%s%s%s%s%s</font>&nbsp;"
				       : "&nbsp;<a name=\"0\"> </a>"),
				      (char *)key->getText(),
				      (settings.versestyle
				       ? settings.verse_num_font_size + settings.base_font_size
				       : settings.base_font_size - 2),
				      settings.bible_verse_num_color,
				      PRETTYPRINT(num));
		g_free(num);

		if (strongs_and_morph)
			set_morph_order(imodule);
		set_render_numbers(imodule, ops);

		swbuf.appendFormatted("<font color=\"%s\">%s</font>%s",
				      settings.bible_text_color,
				      (strongs_or_morph
					   ? block_render(imodule.renderText().c_str())
					   : (ops->strongs_underline
						  ? underline_render(imodule.renderText().c_str())
						  : imodule.renderText().c_str())),
				      (settings.showversenum ? "</a>" : ""));

		imodule--;
	}

	buf = NULL;
}

/* Returns white or black depending on background luminance */
static const char *text_color_for_bg(const gchar *hex_color)
{
	if (!hex_color || hex_color[0] != '#' || strlen(hex_color) < 7)
		return "#000000";
	int r = 0, g = 0, b = 0;
	sscanf(hex_color + 1, "%02x%02x%02x", &r, &g, &b);
	/* relative luminance (ITU-R BT.709) */
	double lum = 0.2126 * r + 0.7152 * g + 0.0722 * b;
	return (lum < 128.0) ? "#FFFFFF" : "#000000";
}

/* Tag-color lookup cache: built once per GTKChapDisp::display() call
 * (i.e. once per book in render_whole_books mode, not once per
 * verse). The previous approach called parse_verse_list() from
 * inside the per-verse render loop, once per bookmark, for every
 * single verse rendered. Since parse_verse_list() repositions the
 * SAME SWModule key object that the render loop is simultaneously
 * using for content, doing that dozens of times per chapter left
 * residual/corrupted key state which could cause bookmarks to appear
 * to match verses they don't reference at all (reported: stray
 * highlights in Genesis 1 despite no bookmarks there). Building the
 * map once, up front, with the key fully restored afterwards, and
 * then doing a plain hash-table lookup per verse during rendering,
 * avoids touching the key at all while the chapter is being drawn. */
static GHashTable *tag_color_map = NULL;

static void free_tag_color_map(void)
{
	if (tag_color_map) {
		g_hash_table_destroy(tag_color_map);
		tag_color_map = NULL;
	}
}

static void build_tag_color_map(VerseKey *vk)
{
	free_tag_color_map();
	tag_color_map = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);

	extern GtkTreeStore *model;
	if (!settings.tag_colorize || !model || !vk)
		return;

	GtkTreeIter root;
	if (!gtk_tree_model_get_iter_first(GTK_TREE_MODEL(model), &root))
		return;

	/* Resolve everything against a saved copy of the key's text, and
	 * restore it when done, so the live render position is never
	 * left disturbed once building the map is finished. */
	gchar *saved_pos = g_strdup((const char *)vk->getText());

	GQueue *stack = g_queue_new();
	GQueue *colors = g_queue_new();
	GtkTreeIter child;
	if (gtk_tree_model_iter_children(GTK_TREE_MODEL(model), &child, &root)) {
		do {
			GtkTreeIter *copy = g_new(GtkTreeIter, 1);
			*copy = child;
			g_queue_push_tail(stack, copy);
			g_queue_push_tail(colors, NULL);
		} while (gtk_tree_model_iter_next(GTK_TREE_MODEL(model), &child));
	}

	while (!g_queue_is_empty(stack)) {
		GtkTreeIter *iter = (GtkTreeIter *)g_queue_pop_head(stack);
		gchar *inherited = (gchar *)g_queue_pop_head(colors);
		gchar *node_color = NULL, *node_key = NULL, *node_module = NULL, *node_label = NULL;
		gtk_tree_model_get(GTK_TREE_MODEL(model), iter,
				   COL_COLOR,       &node_color,
				   COL_KEY,         &node_key,
				   COL_MODULE,      &node_module,
				   COL_DESCRIPTION, &node_label,
				   -1);
		gchar *escaped_label = (node_label
					? g_uri_escape_string(node_label, NULL, TRUE)
					: NULL);

		const gchar *effective = (node_color && *node_color)
			? node_color : inherited;
		if (node_key) {
			/* Let Sword resolve the (possibly multi-reference, possibly
			 * partial) bookmark key into individual, fully-qualified
			 * verses -- same mechanism used for the verse-list popup.
			 * Only do this for bookmarks that actually target Bible
			 * text (an empty module means "applies to all Bible
			 * modules", the long-standing convention here) or a
			 * commentary (also verse-keyed). Bookmarks pointing at a
			 * dictionary or genbook module (e.g. Josephus section
			 * numbers, Strong's numbers) have keys that are NOT verse
			 * references at all; feeding them to Sword's verse-list
			 * parser doesn't fail cleanly -- it silently reinterprets
			 * the bare number/text as some arbitrary chapter:verse,
			 * producing spurious highlighted verses elsewhere in the
			 * Bible (reported: stray highlights in Genesis 1). */
			gboolean is_scripture_key = TRUE;
			if (node_module && *node_module) {
				int mtype = backend->module_type(node_module);
				if ((mtype != TEXT_TYPE) && (mtype != COMMENTARY_TYPE))
					is_scripture_key = FALSE;
			}
			if (effective && is_scripture_key) {
				// footnote elimination, like "Song.2.4#n17".
				// remove thml (#) and osis (!) subverse indicators.
				// must do this before Sword parse gets hold of it.
				gchar *punc;
				while ((punc = strpbrk(node_key, "#!"))) {
					*(punc++) = ' ';
					while ((punc = strpbrk(punc, "n0123456789"))) {
						*(punc++) = ' ';
					}
				}

				GList *verses = backend->parse_verse_list(
					settings.MainWindowModule, node_key,
					(char *)settings.currentverse);
				for (GList *l = verses; l; l = l->next) {
					VerseKey vk2;
					vk2.setLocale(vk->getLocale());
					vk2.setText((const char *)l->data);
					gchar *ref2 = g_strdup_printf("%s.%d.%d",
						vk2.getOSISBookName(),
						vk2.getChapter(),
						vk2.getVerse());

					/* first color wins for display of a given verse
					 * but all other occurrences will be appended. */
					const char *tc_fg = text_color_for_bg(effective);
					gchar *element = (gchar *)g_hash_table_lookup(tag_color_map, ref2);
					gchar *str = g_strconcat((element ? element : ""),
								 effective,
								 "-",		// arbitrary separators.
								 tc_fg,
								 "-",
								 (escaped_label ? escaped_label : ""),
								 "@:@:@",	// magic string, see main_info_viewer().
								 NULL);
					// insertion may supercede previous instance, freeing it.
					// ownership of newly-allocated str is given to the map.
					// (parse_verse_list() itself now expands hyphenated
					// ranges like "15:1-4" into one list element per verse,
					// so no further manual range expansion is needed here
					// -- doing so used to double up entries for every verse
					// after the first one in a range.)
					g_hash_table_insert(tag_color_map, ref2, str);
				}
				for (GList *l = verses; l; l = l->next)
					g_free(l->data);
				g_list_free(verses);
			}
			g_free(node_key);
		} else {
			if (gtk_tree_model_iter_children(GTK_TREE_MODEL(model),
							 &child, iter)) {
				do {
					GtkTreeIter *copy = g_new(GtkTreeIter, 1);
					*copy = child;
					g_queue_push_tail(stack, copy);
					g_queue_push_tail(colors,
						effective ? g_strdup(effective) : NULL);
				} while (gtk_tree_model_iter_next(
						GTK_TREE_MODEL(model), &child));
			}
		}
		g_free(escaped_label);
		g_free(node_label);
		g_free(node_color);
		g_free(node_module);
		g_free(inherited);
		g_free(iter);
	}
	g_queue_free_full(stack, g_free);
	g_queue_free_full(colors, g_free);

	vk->setText(saved_pos);
	g_free(saved_pos);
}

/* Cheap per-verse lookup against the map built by build_tag_color_map().
 * Does NOT touch the module's key/position at all. */
static gchar *get_tag_color_for_versekey(VerseKey *vk)
{
	if (!settings.tag_colorize || !tag_color_map || !vk)
		return NULL;
	gchar *osisref = g_strdup_printf("%s.%d.%d",
		vk->getOSISBookName(),
		vk->getChapter(),
		vk->getVerse());
	gchar *color = (gchar *)g_hash_table_lookup(tag_color_map, osisref);
	g_free(osisref);
	return color ? g_strdup(color) : NULL;
}

// with/without a useless space, because it's what we've seen in the field. *sigh*
const gchar *para_endings[] = { "<p/>", "<p />" };

void
GTKChapDisp::RenderOneChapter(SWModule &imodule,
			      int thisChapter)
{
	char *num;
	GString *rework;				// for image size analysis rework.
	GString *intro;
	const char *ModuleName = imodule.getName();

	/* Issue #921: this anchor must stay self-closed and must NOT wrap
	 * the chapter title / intro material below, since that content
	 * legitimately contains block-level elements (<div>, <h2> from
	 * introMaterial()). An <a> is an inline "formatting element" in
	 * the HTML5 spec; wrapping block content inside it forces the
	 * parser's adoption agency algorithm to silently fragment/
	 * duplicate the <a> in the resulting DOM, which breaks WebKit's
	 * keyboard caret navigation (Down/Page_Down) and can also leak
	 * inline styles (e.g. italics) past their intended scope. */
	swbuf.appendFormatted("<a name=\"%d\"></a>", (thisChapter * 1000));

	if (ops->display_chapter_N) {
		num = main_format_number(thisChapter);
		swbuf.appendFormatted("<div style=\"text-align: center\"><b>%s %s</b></div>",
				      _("Chapter"), num);
		g_free(num);
	}

	if (ops->headings) {
		intro = GTKChapDisp::introMaterial(imodule, thisChapter);
		swbuf.append(intro->str);
		g_string_free(intro, TRUE);
	}

	key->setTestament(curTest);
	key->setBook(curBook);
	key->setChapter(thisChapter);
	for (int k = 1 ; k <= key->getVerseMax() ; ++k) {

		key->setVerse(k);

		ModuleCache::CacheVerse &cVerse =
		    ModuleMap[ModuleName][curTest][curBook][thisChapter][k];

		// put the navigable anchor above any header.
		swbuf.appendFormatted("<a name=\"%d\"></a>",
				      (thisChapter * 1000) + key->getVerse());

		// use the module cache rather than re-accessing Sword.
		if (!cVerse.HeaderIsValid())
			CacheHeader(cVerse, imodule, ops, be);

		if (cache_flags & ModuleCache::Headings) {
			swbuf.append(settings.imageresize
					 ? AnalyzeForImageSize(cVerse.GetHeader(), CURRENT_COLUMNS,
							       GDK_WINDOW(gtk_widget_get_window(gtkText)))
					 : cVerse.GetHeader() /* left as-is */);
		} else
			cVerse.InvalidateHeader();

		if (!cVerse.CacheIsValid(cache_flags)) {
			rework = g_string_new(strongs_or_morph
						  ? block_render(imodule.renderText().c_str())
						  : imodule.renderText().c_str());
			rework = CleanupContent(rework, ops, imodule.getName());
			cVerse.SetText(rework->str, cache_flags);
		} else
			rework = g_string_new(cVerse.GetText());

		if (*rework->str == '\0')
			continue;		// no verse content there.

		// tag-group (bookmark folder) color highlight -- wraps the
		// verse number, user-note reference, and verse text below.
		gchar *tag_color = get_tag_color_for_versekey(key);
		if (tag_color) {
			// we own the tag_color data, so now we can mangle it for local purposes.
			// color is 1st 7 characters (#ABCDEF). 8th becomes its terminator.
			// similar foreground per luminance test, bytes 9-16.
			// from tag_color+16 onward, it's bookmark reference data.
			// this content was encoded when created, so we're safe pasting it in.
			// format has bg+fg+label formatted as "#123456-#9ABCDE-LabelData".
			//                                      0......78......FLabelData

			*(tag_color + 7)  = '\0';		// terminate color strings
			*(tag_color + 15) = '\0';

			swbuf.appendFormatted("&nbsp;<span class=\"tagcolor\" style=\"background-color: %s; "
					      "color: %s; \">",
					      tag_color, tag_color + 8);
		}

		// generate the verse number with color and decoration.
		gchar *num = main_format_number(key->getVerse());
		swbuf.appendFormatted((settings.showversenum
				       ? "&nbsp;<span class=\"word\"><a href=\"sword:///%s\">"
				       "<font size=\"%+d\" color=\"%s\">%s%s%s%s%s%s%s</font></a></span>&nbsp;"
				       : "&nbsp;"),
				      (char *)key->getText(),
				      settings.verse_num_font_size + settings.base_font_size,
				      (tag_color ? (tag_color + 8) : settings.bible_verse_num_color),
				      PRETTYPRINT(num));
		g_free(num);

		if (tag_color) {
			*(tag_color + 7)  = '-';		// restore format
			*(tag_color + 15) = '-';		// for use in link data

			swbuf.appendFormatted("<span class=\"bookmarkref\">"
					      "<a href=\"passagestudy.jsp?action=showBookmarkSource&"
					      "module=%s&passage=%s&value=%s\">"
					      "<small><sup>*b</sup></small></a></span>&nbsp;",
					      settings.MainWindowModule,
					      (char *)key->getShortText(),
					      tag_color);	// includes all data, bg+fg+label
		}

		// insert the user annotation reference
		if ((e = markedCacheCheck((thisChapter * 1000) + k))) {
			gchar *escaped_value = g_uri_escape_string(e->annotation->str, NULL, TRUE);
			swbuf.appendFormatted("<span class=\"annotation\">"
					      "<a href=\"passagestudy.jsp?action=showUserNote&"
					      "module=%s&passage=%s&value=%s\"><small>"
					      "<sup>*u</sup></small></a></span>&nbsp;",
					      settings.MainWindowModule,
					      (char *)key->getShortText(),
					      escaped_value);
			g_free(escaped_value);
		}

		// several verse colorization choices.
		// default is no colorization.
		color_choices   = COLOR_NONE;
		color_chosen_fg = NULL;
		color_chosen_bg = NULL;

		// but then decide on the special cases for this verse.
		// (current-verse highlighting is suppressed when a bookmark
		// tag color is active, so it can't override the contrast
		// color already applied to the tag background; annotation
		// highlighting still takes precedence and coexists with it,
		// per review feedback.)
		if (settings.annotate_highlight && e) {
			color_choices   = COLOR_BOTH;
			color_chosen_fg = settings.highlight_bg;
			color_chosen_bg = settings.highlight_fg;
		} else if ((curChapter == thisChapter) && (curVerse == k) && !tag_color) {
			if (settings.versehighlight) {
				color_choices   = COLOR_BOTH;
				color_chosen_fg = settings.highlight_fg;
				color_chosen_bg = settings.highlight_bg;
			} else {
				// regular colorized current verse.
				color_choices   = COLOR_TEXT;
				color_chosen_fg = settings.currentverse_color;
			}
		}

		// ugly ... ugly ... ugly.
		// text containing <p/> in the middle of a <span> or <font> block
		// induces a premature closure of the <span> or <font> content.
		// this has follow-on effects, likely a webkit bug, where such
		// background colorization is re-introduced in psychotic ways beyond
		// the end of the </span> or </font>.
		// solution is ... be still, my wretching stomach ...
		// within any form of background colorization, hunt down all <p/>
		// so as to replace them with <br/><br/>. just keep telling yourself,
		// we do this for fun, we do this for fun, we do this for fun, we do...

		if ((color_choices == COLOR_BOTH) || tag_color) {
			for (int i = 0; i < 2; ++i) {
				for (gchar *s = strstr(rework->str, para_endings[i]);
				     s; 
				     s = strstr(s + 1, para_endings[i])) {
					// 4- & 5-char strings.
					(void)g_string_erase(rework, s - rework->str, 4+i);
					(void)g_string_insert(rework, s - rework->str, "<br/><br/>");
				}
			}
		}

		if (color_choices == COLOR_BOTH) {
			swbuf.appendFormatted("<span style=\"background-color: %s\">", color_chosen_bg);
		}

		if (color_choices != COLOR_NONE) {
			swbuf.appendFormatted("<font color=\"%s\">", color_chosen_fg);
		}

		swbuf.append(settings.imageresize
				 ? AnalyzeForImageSize(rework->str, CURRENT_COLUMNS,
						       GDK_WINDOW(gtk_widget_get_window(gtkText)))
				 : rework->str /* left as-is */);

		if (color_choices != COLOR_NONE) {
			swbuf.append("</font>");
			ReadAloud(curVerse, rework->str);
		}

		if (color_choices == COLOR_BOTH)
			swbuf.append("</span>");

		// close tag-group color span
		if (tag_color) {
			swbuf.append("</span>");
			g_free(tag_color);
			tag_color = NULL;
		}

		if (settings.versestyle) {
			if ((k != curVerse) ||
			    (!settings.versehighlight &&
			     (!e || !settings.annotate_highlight)))
				swbuf.append("<br/>");
			else if (k == curVerse)
				swbuf.append("<br/>");
		}
	}
}

void
GTKChapDisp::RenderWholeBook(SWModule &imodule)
{
	int thisChapter;

	// pre-Genesis, name the Bible.
	if (curBook == 1) {
		swbuf.appendFormatted("<a name=\"TOP\"></a><div style=\"text-align: center\">"
				      "<p><b><font size=\"%+d\">%s</font></b></p></div>",
				      1 + mf->old_font_size_value,
				      imodule.getDescription());
	}

	// work through chapters until we're no longer in the same book.
	for (thisChapter = 1; thisChapter <= key->getChapterMax(); ++thisChapter) {
		RenderOneChapter(imodule, thisChapter);
		swbuf.appendFormatted("%s%s",
				      // extra break when excess strongs/morph space.
				      (strongs_or_morph ? "<br/><br/>" : ""),
				      (ops->headings ? "<hr/>" : ""));
	}

	// post-Revelation, name the Bible.
	if (curBook == key->getBookMax()) {
		swbuf.appendFormatted("%s<hr/><div style=\"text-align: center\"><p><b>%s</b></p></div>",
				      // extra break when excess strongs/morph space.
				      (strongs_or_morph ? "<br/><br/>" : ""),
				      imodule.getDescription());
	}
}

char
GTKChapDisp::display(SWModule &imodule)
{
	if (!gtk_widget_get_realized(GTK_WIDGET(gtkText)))
		return 0;

	// following line ensures linked verses work correctly
	// it does not solve the problem of marking groups of verses (1-4), etc
	imodule.setSkipConsecutiveLinks(true);

	const char *ModuleName = imodule.getName();

	ops         = main_new_globals(ModuleName);
	cache_flags = ConstructFlags(ops);

	key        = (VerseKey *)(SWKey *) imodule;
	curTest    = key->getTestament();
	curBook    = key->getBook();
	curChapter = key->getChapter();
	curVerse   = key->getVerse();

	is_rtol = main_is_mod_rtol(ModuleName);
	mf = get_font(ModuleName);

	strongs_and_morph = ((ops->strongs || ops->lemmas) &&
			     ops->morphs);
	strongs_or_morph = ((ops->strongs || ops->lemmas) ||
			    ops->morphs) &&
			   !ops->strongs_underline;
	if (strongs_and_morph)
		set_morph_order(imodule);
	set_render_numbers(imodule, ops);

	settings.versestyle = ops->verse_per_line;

	// when strongs/morph are on, the anchor boundary must be smaller.
	// or if main window is too small to keep curverse in-pane,
	// of it the user wants really big fonts.
	gint display_boundary = (((settings.gs_height < 500) ||
				  (mf->old_font_size_value > 2))
				     ? 0
				     : (strongs_or_morph ? 1 : 2));

	// if we are no longer where annotations were current, re-load.
	if (strcasecmp(ModuleName,
		       (marked_cache_modname ? marked_cache_modname : "")) ||
	    strcasecmp(key->getBookAbbrev(), marked_cache_book))
		markedCacheFill(ModuleName, settings.currentverse);

	swbuf = "";
	footnote = xref = 0;

	if (mf->columns_value != -1) {
		mf->columns_value = CURRENT_COLUMNS;	// restrict [ 1..MAX_COLUMNS ].
		mod_column_count = g_strdup_printf(" body { -webkit-column-count: %d } ", mf->columns_value);
	}

	swbuf.appendFormatted(HTML_START // "<body bgcolor=\"%s\" text=\"%s\" link=\"%s\">"
			      "<font face=\"%s\" size=\"%+d\">",
			      settings.bible_bg_color,
			      settings.bible_text_color,
			      settings.display_columns,
			      JUSTIFY_SELECT, JUSTIFY_SELECT,
			      settings.link_color,
			      // strongs & morph specs win over dblspc.
			      (strongs_and_morph // both
				   ? CSS_BLOCK_BOTH
				   : (strongs_or_morph // either
					  ? CSS_BLOCK_ONE
					  : (ops->doublespace // neither
						 ? DOUBLE_SPACE
						 : ""))),
			      imodule.getRenderHeader(),
			      ITALIC_SELECT,
			      (mod_column_count ? mod_column_count : ""),
			      get_css_references(imodule),
			      ((mf->old_font) ? mf->old_font : ""),
			      mf->old_font_size_value);

	if (mod_column_count)	/* not empty => we created it, so free it. */
		g_free(mod_column_count);

	swbuf.appendFormatted("<div dir=%s>",
			      ((is_rtol && !ops->transliteration)
				   ? "rtl"
				   : "ltr"));

	main_set_global_options(ops);

	if (!valid_scripture_key) {
		swbuf.append(no_content);
		swbuf.append("</div></font></body></html>");
		HtmlOutput((char *)swbuf.c_str(), gtkText, mf, NULL);
		free_font(mf);
		mf = NULL;
		g_free(ops);
		ops = NULL;
		return 0;
	}

	/* Build the tag-color lookup table once, up front, covering the
	 * whole book (whole-book mode) or the whole chapter (chapter
	 * mode) about to be rendered -- see build_tag_color_map() for why
	 * this must not be done per-verse inside the render loop. */
	build_tag_color_map(key);

	if (settings.render_whole_books && !strongs_or_morph && !ops->strongs) {
#ifdef CHATTY
		GTimer *t;
		double d;
		t = g_timer_new();
#endif
		RenderWholeBook(imodule);
#ifdef CHATTY
		g_timer_stop(t);
		d = g_timer_elapsed(t, NULL);
		g_timer_destroy(t);
		XI_message(("main render time = %f", d));
#endif
	} else {
		getVerseBefore(imodule);
		RenderOneChapter(imodule, curChapter);
		getVerseAfter(imodule);
	}

	// Reset the Bible location before GTK gets access:
	// Mouse activity destroys this key, so we must be finished with it.
	key->setTestament(curTest);
	key->setBook(curBook);
	key->setChapter(curChapter);
	key->setVerse(curVerse);

	swbuf.append("</div></font></body></html>");

	buf = NULL;
	if (settings.render_whole_books && !strongs_or_morph && !ops->strongs) {
		if ((curVerse != 1) || (curChapter != 1))
			buf = g_strdup_printf("%d",
					      (curChapter * 1000) + 
					      (((curVerse == 1) ||
						(curVerse == 2))
					       ? 0
					       : curVerse - 2));
	} else {
		if (strongs_and_morph && (curVerse != 1))
			buf = g_strdup_printf("%d", (curChapter * 1000) + curVerse);
		else if ((curVerse == 1) || (display_boundary >= curVerse))
			buf = g_strdup("TOP");
		else if (curVerse > display_boundary)
			buf = g_strdup_printf("%d", (curChapter * 1000) + curVerse - display_boundary);
	}
	HtmlOutput((char *)swbuf.c_str(), gtkText, mf, buf);
	if (buf)
		g_free(buf);

	free_font(mf);
	mf = NULL;
	g_free(ops);
	ops = NULL;
	return 0;
}

//
// display of commentary by chapter.
//
char
DialogEntryDisp::displayByChapter(SWModule &imodule, int columns)
{
	imodule.setSkipConsecutiveLinks(true);
	VerseKey *key = (VerseKey *)(SWKey *) imodule;
	int curVerse = key->getVerse();
	int curChapter = key->getChapter();
	int curBook = key->getBook();
	int curTest = key->getTestament();
	gchar *buf;
	const char *ModuleName = imodule.getName();
	GString *rework; // for image size analysis rework.
	footnote = xref = 0;

	// we come into this routine with swbuf init'd with
	// boilerplate html startup, plus ops and mf ready.

	cache_flags = ConstructFlags(ops);
	is_rtol = main_is_mod_rtol(ModuleName);

	strongs_and_morph = ((ops->strongs || ops->lemmas) &&
			     ops->morphs);
	strongs_or_morph = ((ops->strongs || ops->lemmas) ||
			    ops->morphs) &&
			   !ops->strongs_underline;
	if (strongs_and_morph)
		set_morph_order(imodule);
	set_render_numbers(imodule, ops);

	swbuf.appendFormatted("<div dir=%s>",
			      ((is_rtol && !ops->transliteration)
				   ? "rtl"
				   : "ltr"));

	for (key->setVerse(1);
	     (key->getBook() == curBook) && (key->getChapter() == curChapter) && !imodule.popError();
	     imodule++) {

		ModuleCache::CacheVerse &cVerse =
			ModuleMap[ModuleName][curTest][curBook][curChapter][key->getVerse()];

		// use the module cache rather than re-accessing Sword.
		if (!cVerse.CacheIsValid(cache_flags)) {
			rework = g_string_new(strongs_or_morph
						  ? block_render(imodule.renderText().c_str())
						  : imodule.renderText().c_str());
			rework = CleanupContent(rework, ops, imodule.getName());
			cVerse.SetText(rework->str, cache_flags);
		} else
			rework = g_string_new(cVerse.GetText());

		swbuf.appendFormatted("<p /><a name=\"%d\"> </a>",
				      key->getVerse());
		swbuf.append(settings.imageresize
				 ? AnalyzeForImageSize(rework->str, CURRENT_COLUMNS,
						       GDK_WINDOW(gtk_widget_get_window(gtkText)))
				 : rework->str /* left as-is */);
	}

	swbuf.append("</div></font></body></html>");

	buf = g_strdup_printf("%d", curVerse);
	HtmlOutput((char *)swbuf.c_str(), gtkText, mf, buf);
	g_free(buf);

	free_font(mf);
	mf = NULL;
	g_free(ops);
	ops = NULL;
	return 0;
}

char
DialogEntryDisp::display(SWModule &imodule)
{
	swbuf = "";
	char *mod_column_count = NULL;
	mf = get_font(imodule.getName());
	ops = main_new_globals(imodule.getName());
	main_set_global_options(ops);
	GString *rework; // for image size analysis rework.
	footnote = xref = 0;

	imodule.getRawEntry(); // snap to entry

	if (mf->columns_value != -1) {
		mf->columns_value = CURRENT_COLUMNS;	// restrict [ 1..MAX_COLUMNS ].
		mod_column_count = g_strdup_printf(" body { -webkit-column-count: %d } ", mf->columns_value);
	}

	swbuf.appendFormatted(HTML_START
			      "<font face=\"%s\" size=\"%+d\">"
			      "<font color=\"%s\">"
			      "<a href=\"passagestudy.jsp?action=showModInfo&value=%s&module=%s\">"
			      "[*%s*]</a></font><br/>",
			      settings.bible_bg_color,
			      settings.bible_text_color,
			      settings.display_columns,
			      JUSTIFY_SELECT, JUSTIFY_SELECT,
			      settings.link_color,
			      (ops->doublespace ? DOUBLE_SPACE : ""),
			      imodule.getRenderHeader(),
			      (mod_column_count ? mod_column_count : ""),
			      ITALIC_SELECT,
			      get_css_references(imodule),
			      ((mf->old_font) ? mf->old_font : ""),
			      mf->old_font_size_value,
			      settings.bible_verse_num_color,
			      imodule.getDescription(),
			      imodule.getName(),
			      imodule.getName());
	if (mod_column_count)	/* not empty => we created it, so free it. */
		g_free(mod_column_count);

	if (!valid_scripture_key) {
		swbuf.append(no_content);
		swbuf.append("</div></font></body></html>");
		HtmlOutput((char *)swbuf.c_str(), gtkText, mf, NULL);
		free_font(mf);
		mf = NULL;
		g_free(ops);
		ops = NULL;
		return 0;
	}

	//
	// the rest of this routine is irrelevant if we are
	// instead heading off to show a whole chapter
	//
	if (ops->commentary_by_chapter)
		return displayByChapter(imodule, CURRENT_COLUMNS);

	if (be->module_type(imodule.getName()) == COMMENTARY_TYPE) {
		VerseKey *key = (VerseKey *)(SWKey *) imodule;
		cache_flags = ConstructFlags(ops);
		const char *ModuleName = imodule.getName();

		ModuleCache::CacheVerse &cVerse = ModuleMap
		    [ModuleName]
		    [key->getTestament()]
		    [key->getBook()]
		    [key->getChapter()]
		    [key->getVerse()];

		// use the module cache rather than re-accessing Sword.
		if (!cVerse.CacheIsValid(cache_flags)) {
			rework = g_string_new(imodule.renderText().c_str());
			rework = CleanupContent(rework, ops, imodule.getName());
			cVerse.SetText(rework->str, cache_flags);
		} else
			rework = g_string_new(cVerse.GetText());

	} else {
		if ((be->module_type(imodule.getName()) == PERCOM_TYPE) ||
		    (be->module_type(imodule.getName()) == PRAYERLIST_TYPE))
			rework = g_string_new(imodule.getRawEntry());
		else
			rework = g_string_new(imodule.renderText().c_str());
		rework = CleanupContent(rework, ops, imodule.getName());
	}

	swbuf.append(settings.imageresize
			 ? AnalyzeForImageSize(rework->str, CURRENT_COLUMNS,
					       GDK_WINDOW(gtk_widget_get_window(gtkText)))
			 : rework->str /* left as-is */);

	swbuf.append("</font></body></html>");

	HtmlOutput((char *)swbuf.c_str(), gtkText, mf, NULL);

	free_font(mf);
	mf = NULL;
	g_free(ops);
	ops = NULL;
	return 0;
}

char
DialogChapDisp::display(SWModule &imodule)
{
	imodule.setSkipConsecutiveLinks(true);
	key = (VerseKey *)(SWKey *) imodule;
	curVerse = key->getVerse();
	curChapter = key->getChapter();
	curBook = key->getBook();
	curTest = key->getTestament();

	buf = mod_column_count = NULL;
	GString *rework; // for image size analysis rework.
	const char *ModuleName = imodule.getName();
	ops = main_new_globals(ModuleName);
	cache_flags = ConstructFlags(ops);

	is_rtol = main_is_mod_rtol(ModuleName);
	mf = get_font(ModuleName);

	strongs_and_morph = ((ops->strongs || ops->lemmas) &&
			     ops->morphs);
	strongs_or_morph = ((ops->strongs || ops->lemmas) ||
			    ops->morphs) &&
			   !ops->strongs_underline;
	if (strongs_and_morph)
		set_morph_order(imodule);
	set_render_numbers(imodule, ops);

	// when strongs/morph are on, the anchor boundary must be smaller.
	// or if main window is too small to keep curverse in-pane,
	// of it the user wants really big fonts.
	gint display_boundary = (((settings.gs_height < 500) ||
				  (mf->old_font_size_value > 2))
				     ? 0
				     : (strongs_or_morph ? 1 : 2));

	// if we are no longer where annotations were current, re-load.
	if (strcasecmp(ModuleName,
		       (marked_cache_modname ? marked_cache_modname : "")) ||
	    strcasecmp(key->getBookName(), marked_cache_book))
		markedCacheFill(ModuleName, (gchar *)key->getShortText());

	gint versestyle = ops->verse_per_line;

	main_set_global_options(ops);

	swbuf = "";
	footnote = xref = 0;

	if (mf->columns_value != -1) {
		mf->columns_value = CURRENT_COLUMNS;	// restrict [ 1..MAX_COLUMNS ].
		mod_column_count = g_strdup_printf(" body { -webkit-column-count: %d } ", mf->columns_value);
	}

	swbuf.appendFormatted(HTML_START
			      "<font face=\"%s\" size=\"%+d\">",
			      settings.bible_bg_color,
			      settings.bible_text_color,
			      settings.display_columns,
			      JUSTIFY_SELECT, JUSTIFY_SELECT,
			      settings.link_color,
			      (strongs_and_morph
				   ? CSS_BLOCK_BOTH
				   : (strongs_or_morph
					  ? CSS_BLOCK_ONE
					  : (ops->doublespace
						 ? DOUBLE_SPACE
						 : ""))),
			      imodule.getRenderHeader(),
			      (mod_column_count ? mod_column_count : ""),
			      ITALIC_SELECT,
			      get_css_references(imodule),
			      ((mf->old_font) ? mf->old_font : ""),
			      mf->old_font_size_value);

	if (mod_column_count)	/* not empty => we created it, so free it. */
		g_free(mod_column_count);

	swbuf.appendFormatted("<div dir=%s>",
			      ((is_rtol && !ops->transliteration)
				   ? "rtl"
				   : "ltr"));

	if (!valid_scripture_key) {
		swbuf.append(no_content);
		swbuf.append("</div></font></body></html>");
		HtmlOutput((char *)swbuf.c_str(), gtkText, mf, NULL);
		free_font(mf);
		mf = NULL;
		g_free(ops);
		ops = NULL;
		return 0;
	}

	for (int k = 1; k <= key->getVerseMax(); ++k) {

		key->setVerse(k);

		ModuleCache::CacheVerse &cVerse =
		    ModuleMap[ModuleName][curTest][curBook][curChapter][k];

		// use the module cache rather than re-accessing Sword.
		if (!cVerse.CacheIsValid(cache_flags)) {
			rework = g_string_new(strongs_or_morph
						  ? block_render(imodule.renderText().c_str())
						  : imodule.renderText().c_str());
			rework = CleanupContent(rework, ops, imodule.getName());
			cVerse.SetText(rework->str, cache_flags);
		} else
			rework = g_string_new(cVerse.GetText());

		if (!cVerse.HeaderIsValid())
			CacheHeader(cVerse, imodule, ops, be);

		if (cache_flags & ModuleCache::Headings)
			swbuf.append(settings.imageresize
					 ? AnalyzeForImageSize(cVerse.GetHeader(), CURRENT_COLUMNS,
							       GDK_WINDOW(gtk_widget_get_window(gtkText)))
					 : cVerse.GetHeader() /* left as-is */);
		else
			cVerse.InvalidateHeader();

		if (*rework->str == '\0')
			continue;		// no verse content there.

		gchar *num = main_format_number(key->getVerse());
		swbuf.appendFormatted((settings.showversenum
				       ? "&nbsp;<span class=\"word\"><a name=\"%d\" href=\"sword:///%s\">"
				       "<font size=\"%+d\" color=\"%s\">%s%s%s%s%s%s%s</font></a></span>&nbsp;"
				       : "&nbsp;<a name=\"%d\"> </a>"),
				      (curChapter * 1000) + key->getVerse(),
				      (char *)key->getText(),
				      settings.verse_num_font_size + settings.base_font_size,
				      settings.bible_verse_num_color,
				      PRETTYPRINT(num));
		g_free(num);

		// insert the user annotation reference
		if ((e = markedCacheCheck((curChapter * 1000) + k))) {
			gchar *escaped_value = g_uri_escape_string(
				e->annotation->str, NULL, TRUE);
			swbuf.appendFormatted("<span class=\"word\">"
					      "<a href=\"passagestudy.jsp?action=showUserNote&"
					      "module=%s&passage=%s&value=%s\"><small>"
					      "<sup>*u</sup></small></a></span>&nbsp;",
					      settings.MainWindowModule,
					      (char *)key->getShortText(),
					      escaped_value);
			g_free(escaped_value);
		}

		// several verse colorization choices.
		// default is no colorization.
		color_choices   = COLOR_NONE;
		color_chosen_fg = NULL;
		color_chosen_bg = NULL;

		// but then decide on the special cases for this verse.
		if (settings.annotate_highlight && e) {
			color_choices   = COLOR_BOTH;
			color_chosen_fg = settings.highlight_bg;
			color_chosen_bg = settings.highlight_fg;
		} else if (curVerse == k) {
			if (settings.versehighlight) {
				color_choices   = COLOR_BOTH;
				color_chosen_fg = settings.highlight_fg;
				color_chosen_bg = settings.highlight_bg;
			} else {
				// regular colorized current verse.
				color_choices   = COLOR_TEXT;
				color_chosen_fg = settings.currentverse_color;
			}
		}

		// ugly ... ugly ... ugly.
		// text containing <p/> in the middle of a <span> or <font> block
		// induces a premature closure of the <span> or <font> content.
		// this has follow-on effects, likely a webkit bug, where such
		// background colorization is re-introduced in psychotic ways beyond
		// the end of the </span> or </font>.
		// solution is ... be still, my wretching stomach ...
		// within any form of background colorization, hunt down all <p/>
		// so as to replace them with <br/><br/>. just keep telling yourself,
		// we do this for fun, we do this for fun, we do this for fun, we do...

		if (color_choices == COLOR_BOTH) {
			for (int i = 0; i < 2; ++i) {
				for (gchar *s = strstr(rework->str, para_endings[i]);
				     s; 
				     s = strstr(s + 1, para_endings[i])) {
					// 4- & 5-char strings.
					(void)g_string_erase(rework, s - rework->str, 4+i);
					(void)g_string_insert(rework, s - rework->str, "<br/><br/>");
				}
			}
		}

		if (color_choices == COLOR_BOTH) {
			swbuf.appendFormatted("<span style=\"background-color: %s\">", color_chosen_bg);
		}

		if (color_choices != COLOR_NONE) {
			swbuf.appendFormatted("<font color=\"%s\">", color_chosen_fg);
		}

		swbuf.append(settings.imageresize
				 ? AnalyzeForImageSize(rework->str, CURRENT_COLUMNS,
						       GDK_WINDOW(gtk_widget_get_window(gtkText)))
				 : rework->str /* left as-is */);

		if (color_choices != COLOR_NONE) {
			swbuf.append("</font>");
			ReadAloud(curVerse, rework->str);
		}

		if (color_choices == COLOR_BOTH)
			swbuf.append("</span>");

		if (versestyle) {
			if ((key->getVerse() != curVerse) ||
			    (!settings.versehighlight &&
			     (!e || !settings.annotate_highlight)))
				swbuf.append("<br/>");
			else if (key->getVerse() == curVerse)
				swbuf.append("<br/>");
		}
	}

	// Reset the Bible location before GTK gets access:
	// Mouse activity destroys this key, so we must be finished with it.
	key->setBook(curBook);
	key->setChapter(curChapter);
	key->setVerse(curVerse);

	swbuf.append("</div></font></body></html>");

	if (strongs_and_morph && (curVerse != 1))
		buf = g_strdup_printf("%d", curVerse);
	else if ((curVerse == 1) || (display_boundary >= curVerse))
		buf = g_strdup("TOP");
	else if (curVerse > display_boundary)
		buf = g_strdup_printf("%d", curVerse - display_boundary);
	else
		buf = NULL;
	HtmlOutput((char *)swbuf.c_str(), gtkText, mf, buf);
	if (buf)
		g_free(buf);

	free_font(mf);
	mf = NULL;
	g_free(ops);
	ops = NULL;
	return 0;
}

char
GTKPrintEntryDisp::display(SWModule &imodule)
{
	gchar *keytext = NULL;
	gchar *buf, *mod_column_count = NULL;
	SWBuf swbuf = "";
	gint mod_type;
	MOD_FONT *mf = get_font(imodule.getName());

	GLOBAL_OPS *ops = main_new_globals(imodule.getName());

	imodule.getRawEntry(); // snap to entry
	XI_message(("%s", (const char *)imodule.getRawEntry()));
	main_set_global_options(ops);
	mod_type = backend->module_type(imodule.getName());

	if (mod_type == BOOK_TYPE)
		keytext = strdup(backend->treekey_get_local_name(
		    settings.book_offset));
	else if (mod_type == DICTIONARY_TYPE)
		keytext = g_strdup((char *)imodule.getKeyText());
	else
		keytext = strdup((char *)imodule.getKeyText());

	if (mf->columns_value != -1) {
		mf->columns_value = CURRENT_COLUMNS;	// restrict [ 1..MAX_COLUMNS ].
		mod_column_count = g_strdup_printf(" body { -webkit-column-count: %d } ", mf->columns_value);
	}

	swbuf.appendFormatted(HTML_START
			      "<font face=\"%s\" size=\"%+d\">"
			      "<font color=\"%s\">"
			      "<a href=\"passagestudy.jsp?action=showModInfo&value=%s&module=%s\">"
			      "[*%s*]</a></font>[%s]<br/>",
			      settings.bible_bg_color,
			      settings.bible_text_color,
			      settings.display_columns,
			      JUSTIFY_SELECT, JUSTIFY_SELECT,
			      settings.link_color,
			      (ops->doublespace ? DOUBLE_SPACE : ""),
			      imodule.getRenderHeader(),
			      (mod_column_count ? mod_column_count : ""),
			      ITALIC_SELECT,
			      get_css_references(imodule),
			      ((mf->old_font) ? mf->old_font : ""),
			      mf->old_font_size_value,
			      settings.bible_verse_num_color,
			      imodule.getDescription(),
			      imodule.getName(),
			      imodule.getName(),
			      (gchar *)keytext);
	if (mod_column_count)	/* not empty => we created it, so free it. */
		g_free(mod_column_count);

	swbuf.append(imodule.renderText());
	swbuf.append("</font></body></html>");

	HtmlOutput((char *)swbuf.c_str(), gtkText, mf, NULL);
	free_font(mf);
	g_free(ops);
	if (keytext)
		g_free(keytext);

	return 0;
}

char
GTKPrintChapDisp::display(SWModule &imodule)
{
	imodule.setSkipConsecutiveLinks(true);
	VerseKey *key = (VerseKey *)(SWKey *) imodule;
	int curVerse = key->getVerse();
	int curChapter = key->getChapter();
	int curBook = key->getBook();
	gchar *buf, *mod_column_count = NULL;
	gchar heading[32];
	SWBuf swbuf;

	GLOBAL_OPS *ops = main_new_globals(imodule.getName());
	gboolean is_rtol = main_is_mod_rtol(imodule.getName());
	mf = get_font(imodule.getName());

	swbuf = "";

	if (mf->columns_value != -1) {
		mf->columns_value = CURRENT_COLUMNS;	// restrict [ 1..MAX_COLUMNS ].
		mod_column_count = g_strdup_printf(" body { -webkit-column-count: %d } ", mf->columns_value);
	}

	swbuf.appendFormatted(HTML_START
			      "<font face=\"%s\" size=\"%+d\">",
			      settings.bible_bg_color,
			      settings.bible_text_color,
			      settings.display_columns,
			      JUSTIFY_SELECT, JUSTIFY_SELECT,
			      settings.link_color,
			      (ops->doublespace ? DOUBLE_SPACE : ""),
			      imodule.getRenderHeader(),
			      (mod_column_count ? mod_column_count : ""),
			      ITALIC_SELECT,
			      get_css_references(imodule),
			      ((mf->old_font) ? mf->old_font : ""),
			      mf->old_font_size_value);
	if (mod_column_count)	/* not empty => we created it, so free it. */
		g_free(mod_column_count);

	swbuf.appendFormatted("<div dir=%s>",
			      ((is_rtol && !ops->transliteration)
				   ? "rtl"
				   : "ltr"));

	main_set_global_options(ops);

	for (key->setVerse(1);
	     (key->getBook() == curBook) && (key->getChapter() == curChapter) && !imodule.popError();
	     imodule++) {
		int x = 0;
		gchar *preverse;
		sprintf(heading, "%d", x);

		while ((preverse = backend->get_entry_attribute("Heading", "Preverse",
								heading)) != NULL) {
			SWBuf preverse2 = imodule.renderText(preverse);
			swbuf.appendFormatted("%s", preverse2.c_str());
			g_free(preverse);
			++x;
			sprintf(heading, "%d", x);
		}

		gchar *num = main_format_number(key->getVerse());
		swbuf.appendFormatted(settings.showversenum
				      ? "&nbsp;<a name=\"%d\" href=\"sword:///%s\">"
				      "<font size=\"%+d\" color=\"%s\">%s%s%s%s%s%s%s</font></a>&nbsp;"
				      : "&nbsp;<a name=\"%d\"> </a>",
				      key->getVerse(),
				      (char *)key->getText(),
				      settings.verse_num_font_size + settings.base_font_size,
				      settings.bible_verse_num_color,
				      PRETTYPRINT(num));
		g_free(num);

		buf = g_strdup_printf("%s", imodule.renderText().c_str());

		if (settings.versestyle) {
			swbuf.append("<br/>");
		}
	}

	// Reset the Bible location before GTK gets access:
	// Mouse activity destroys this key, so we must be finished with it.
	key->setBook(curBook);
	key->setChapter(curChapter);
	key->setVerse(curVerse);

	swbuf.append("</div></font></body></html>");

	HtmlOutput((char *)swbuf.c_str(), gtkText, mf, NULL);

	free_font(mf);
	g_free(ops);

	return 0;
}
