#include "pidgin-link-progress.h"

#ifndef NoPidgin

#include "client-utils.h"
#include "config.h"
#include <map>

#define FRONT_END_FUNCTION(name) static decltype(&name) p_##name
#define LOOK_UP(name) (p_##name = reinterpret_cast<decltype(&name)>(findFrontEndSymbol(#name)))

FRONT_END_FUNCTION(g_object_add_weak_pointer);
FRONT_END_FUNCTION(g_object_get_data);
FRONT_END_FUNCTION(g_object_ref);
FRONT_END_FUNCTION(g_object_remove_weak_pointer);
FRONT_END_FUNCTION(g_object_unref);
FRONT_END_FUNCTION(gtk_imhtml_delete);
FRONT_END_FUNCTION(gtk_imhtml_insert_html_at_iter);
FRONT_END_FUNCTION(gtk_imhtml_link_get_text_tag);
FRONT_END_FUNCTION(gtk_imhtml_link_get_url);
FRONT_END_FUNCTION(gtk_text_buffer_create_mark);
FRONT_END_FUNCTION(gtk_text_buffer_delete_mark);
FRONT_END_FUNCTION(gtk_text_buffer_get_end_iter);
FRONT_END_FUNCTION(gtk_text_buffer_get_iter_at_mark);
FRONT_END_FUNCTION(gtk_text_buffer_get_iter_at_offset);
FRONT_END_FUNCTION(gtk_text_iter_backward_to_tag_toggle);
FRONT_END_FUNCTION(gtk_text_iter_compare);
FRONT_END_FUNCTION(gtk_text_iter_forward_to_tag_toggle);
FRONT_END_FUNCTION(gtk_text_iter_get_offset);
FRONT_END_FUNCTION(gtk_text_iter_get_tags);
FRONT_END_FUNCTION(gtk_text_iter_get_toggled_tags);
FRONT_END_FUNCTION(gtk_text_view_get_iter_at_location);
FRONT_END_FUNCTION(gtk_text_view_scroll_to_mark);
FRONT_END_FUNCTION(gtk_text_view_window_to_buffer_coords);
FRONT_END_FUNCTION(gtk_widget_get_pointer);

enum {
    TURN_MS            = 120,
    TURNS_BEFORE_SHOWN = 2,
    TURNS_OF_LAST_WORD = 3000 / TURN_MS
};

namespace {

struct Said {
    gpointer     imhtml = nullptr; // a weak pointer: none once the tab or the window is closed
    GtkTextTag  *tag    = nullptr; // the clicked link's own, among others to the same, if known
    std::string  url;
    std::string  text;             // empty until there is something to say
    // Around the text while it is there. Nothing others insert at either end comes between them, to
    // be taken off with it.
    GtkTextMark *start  = nullptr;
    GtkTextMark *end    = nullptr;
    bool         finished  = false;
    int          turnsLeft = TURNS_OF_LAST_WORD;
    unsigned     step      = 0;
};

using SaidMap = std::map<unsigned, Said>;

} // namespace

static bool     g_found = false;
static SaidMap  g_said;
static guint    g_timer = 0;

static GtkTextTag *findLinkTag(GSList *tags, const std::string &url)
{
    for (; tags; tags = tags->next) {
        const void *tagUrl = p_g_object_get_data(static_cast<GObject *>(tags->data), "link_url");
        if (tagUrl && (url == static_cast<const char *>(tagUrl)))
            return static_cast<GtkTextTag *>(tags->data);
    }
    return nullptr;
}

// Pidgin gives the link's tag to its menu only, not when the link is clicked: the pointer is on it then
static GtkTextTag *findTagUnderPointer(GtkIMHtml *imhtml, const std::string &url)
{
    GtkTextView *view = reinterpret_cast<GtkTextView *>(imhtml);
    GtkTextIter  where;
    gint         x, y;
    p_gtk_widget_get_pointer(reinterpret_cast<GtkWidget *>(imhtml), &x, &y);
    p_gtk_text_view_window_to_buffer_coords(view, GTK_TEXT_WINDOW_WIDGET, x, y, &x, &y);
    p_gtk_text_view_get_iter_at_location(view, &where, x, y);
    GSList     *tags = p_gtk_text_iter_get_tags(&where);
    GtkTextTag *tag  = findLinkTag(tags, url);
    g_slist_free(tags);
    return tag;
}

// Where the link clicked ends, or, its message written anew since, the last one to the same
static bool findLinkEnd(const Said &said, GtkTextBuffer *buffer, GtkTextIter &where)
{
    GtkTextIter  iter, sameUrl;
    GtkTextTag  *sameUrlTag = nullptr;
    p_gtk_text_buffer_get_end_iter(buffer, &iter);
    while (p_gtk_text_iter_backward_to_tag_toggle(&iter, nullptr)) {
        GSList *tags = p_gtk_text_iter_get_toggled_tags(&iter, TRUE);
        bool    own  = said.tag && g_slist_find(tags, said.tag);
        if (!own && !sameUrlTag) {
            sameUrlTag = findLinkTag(tags, said.url);
            sameUrl    = iter;
        }
        g_slist_free(tags);
        if (own) {
            where = iter;
            return p_gtk_text_iter_forward_to_tag_toggle(&where, said.tag);
        }
    }
    if (!sameUrlTag)
        return false;
    where = sameUrl;
    return p_gtk_text_iter_forward_to_tag_toggle(&where, sameUrlTag);
}

// Whether it is in the text still, rather than gone with what was around it, its marks left together
static bool isDrawn(const Said &said)
{
    if (!said.imhtml || !said.start)
        return false;
    GtkTextBuffer *buffer = static_cast<GtkIMHtml *>(said.imhtml)->text_buffer;
    GtkTextIter    start, end;
    p_gtk_text_buffer_get_iter_at_mark(buffer, &start, said.start);
    p_gtk_text_buffer_get_iter_at_mark(buffer, &end, said.end);
    return p_gtk_text_iter_compare(&start, &end) < 0;
}

// False if it was not there: not said yet, or gone with its message, written anew meanwhile
static bool takeOff(Said &said, GtkTextIter &where)
{
    if (!said.imhtml || !said.start)
        return false;
    GtkIMHtml     *imhtml = static_cast<GtkIMHtml *>(said.imhtml);
    GtkTextBuffer *buffer = imhtml->text_buffer;
    GtkTextIter    end;
    bool           there  = isDrawn(said);
    p_gtk_text_buffer_get_iter_at_mark(buffer, &where, said.start);
    p_gtk_text_buffer_get_iter_at_mark(buffer, &end, said.end);
    if (there) {
        p_gtk_imhtml_delete(imhtml, &where, &end);
        p_gtk_text_buffer_get_iter_at_mark(buffer, &where, said.end);
    }
    p_gtk_text_buffer_delete_mark(buffer, said.start);
    p_gtk_text_buffer_delete_mark(buffer, said.end);
    said.start = said.end = nullptr;
    return there;
}

static bool isAtBottom(GtkIMHtml *imhtml)
{
    GtkAdjustment *adjustment = reinterpret_cast<GtkTextView *>(imhtml)->vadjustment;
    return adjustment && (adjustment->value + adjustment->page_size >= adjustment->upper);
}

// Anew, as it is now; not where the link is not to be found, as in a tab being filled anew
static void draw(Said &said)
{
    if (!said.imhtml)
        return;
    GtkIMHtml     *imhtml = static_cast<GtkIMHtml *>(said.imhtml);
    GtkTextBuffer *buffer = imhtml->text_buffer;
    GtkTextIter    where;
    bool           follow = isAtBottom(imhtml);
    if (!takeOff(said, where) && !findLinkEnd(said, buffer, where))
        return;
    // The character turning is kept on the line of the last word
    gchar      *escaped = g_markup_escape_text(said.text.c_str(), -1);
    std::string html    = std::string("<font color=\"#777777\"> ") + escaped +
                          (said.finished ? "" : std::string("\xc2\xa0") + getSpinnerFrame(said.step)) + "</font>";
    g_free(escaped);
    gint start = p_gtk_text_iter_get_offset(&where);
    p_gtk_imhtml_insert_html_at_iter(imhtml, html.c_str(), GTK_IMHTML_NO_SCROLL, &where);
    said.end = p_gtk_text_buffer_create_mark(buffer, nullptr, &where, TRUE);
    p_gtk_text_buffer_get_iter_at_offset(buffer, &where, start);
    said.start = p_gtk_text_buffer_create_mark(buffer, nullptr, &where, FALSE);
    // It may have taken another line
    if (follow)
        p_gtk_text_view_scroll_to_mark(reinterpret_cast<GtkTextView *>(imhtml), said.end, 0.0, FALSE, 0.0, 0.0);
}

static SaidMap::iterator forget(SaidMap::iterator it)
{
    Said       &said = it->second;
    GtkTextIter where;
    takeOff(said, where);
    if (said.imhtml)
        p_g_object_remove_weak_pointer(static_cast<GObject *>(said.imhtml), &said.imhtml);
    if (said.tag)
        p_g_object_unref(said.tag);
    return g_said.erase(it);
}

static gboolean turn(gpointer)
{
    for (auto it = g_said.begin(); it != g_said.end(); ) {
        Said &said = it->second;
        said.step++;
        // Closed, it is kept for who holds it still, unless nobody does
        if (said.finished && (!said.imhtml || (--said.turnsLeft <= 0))) {
            it = forget(it);
            continue;
        }
        // The last word is drawn but once, unless hidden or gone since
        if (!said.text.empty() && (said.step >= TURNS_BEFORE_SHOWN) && (!said.finished || !isDrawn(said)))
            draw(said);
        ++it;
    }
    if (!g_said.empty())
        return G_SOURCE_CONTINUE;
    g_timer = 0;
    return G_SOURCE_REMOVE;
}

namespace {

class PidginLinkProgress: public LinkProgress {
public:
    explicit PidginLinkProgress(unsigned number) : m_number(number) {}
    ~PidginLinkProgress() override
    {
        auto it = g_said.find(m_number);
        if ((it != g_said.end()) && !it->second.finished)
            forget(it);
    }
    void say(const std::string &text) override { change(text, false); }
    void finish(const std::string &text) override { change(text, true); }

private:
    void change(const std::string &text, bool finished)
    {
        auto it = g_said.find(m_number);
        if (it == g_said.end())
            return;
        it->second.text     = text;
        it->second.finished = finished;
        if (finished || (it->second.step >= TURNS_BEFORE_SHOWN))
            draw(it->second);
    }

    unsigned m_number;
};

} // namespace

LinkProgressRef startLinkProgress(PidginIMHtml *imhtml, PidginIMHtmlLink *link)
{
    const char *url = (g_found && imhtml && link) ? p_gtk_imhtml_link_get_url(link) : nullptr;
    if (!url)
        return nullptr;
    GtkTextTag *tag = const_cast<GtkTextTag *>(p_gtk_imhtml_link_get_text_tag(link));
    if (!tag)
        tag = findTagUnderPointer(imhtml, url);
    static unsigned count = 0;
    unsigned        number = ++count;
    Said           &said   = g_said[number];
    said.url    = url;
    said.tag    = tag ? static_cast<GtkTextTag *>(p_g_object_ref(tag)) : nullptr;
    said.imhtml = imhtml;
    p_g_object_add_weak_pointer(static_cast<GObject *>(said.imhtml), &said.imhtml);
    if (!g_timer)
        g_timer = g_timeout_add(TURN_MS, turn, nullptr);
    return std::make_shared<PidginLinkProgress>(number);
}

void hideLinkProgress(PidginIMHtml *imhtml)
{
    GtkTextIter where;
    for (auto &item: g_said)
        if (item.second.imhtml == imhtml)
            takeOff(item.second, where);
}

void pidginLinkProgressLoad()
{
    g_found = pidginUiFound() && LOOK_UP(g_object_add_weak_pointer) && LOOK_UP(g_object_get_data) &&
              LOOK_UP(g_object_ref) && LOOK_UP(g_object_remove_weak_pointer) && LOOK_UP(g_object_unref) &&
              LOOK_UP(gtk_imhtml_delete) && LOOK_UP(gtk_imhtml_insert_html_at_iter) &&
              LOOK_UP(gtk_imhtml_link_get_text_tag) && LOOK_UP(gtk_imhtml_link_get_url) &&
              LOOK_UP(gtk_text_buffer_create_mark) && LOOK_UP(gtk_text_buffer_delete_mark) &&
              LOOK_UP(gtk_text_buffer_get_end_iter) && LOOK_UP(gtk_text_buffer_get_iter_at_mark) &&
              LOOK_UP(gtk_text_buffer_get_iter_at_offset) && LOOK_UP(gtk_text_iter_backward_to_tag_toggle) &&
              LOOK_UP(gtk_text_iter_compare) && LOOK_UP(gtk_text_iter_forward_to_tag_toggle) &&
              LOOK_UP(gtk_text_iter_get_offset) && LOOK_UP(gtk_text_iter_get_tags) &&
              LOOK_UP(gtk_text_iter_get_toggled_tags) && LOOK_UP(gtk_text_view_get_iter_at_location) &&
              LOOK_UP(gtk_text_view_scroll_to_mark) && LOOK_UP(gtk_text_view_window_to_buffer_coords) &&
              LOOK_UP(gtk_widget_get_pointer);
    if (pidginUiFound() && !g_found)
        purple_debug_warning(config::pluginId, "Cannot show what becomes of links clicked: some of GTK is not found\n");
}

void pidginLinkProgressUnload()
{
    for (auto it = g_said.begin(); it != g_said.end(); )
        it = forget(it);
    if (g_timer)
        g_source_remove(g_timer);
    g_timer = 0;
    g_found = false;
}

#else

LinkProgressRef startLinkProgress(PidginIMHtml *, PidginIMHtmlLink *)
{
    return nullptr;
}

void hideLinkProgress(PidginIMHtml *)
{
}

void pidginLinkProgressLoad()
{
}

void pidginLinkProgressUnload()
{
}

#endif
