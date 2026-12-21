#include "live-route.h"
#include "buildopt.h"
#include "gpx-track.h"
#include <fmt/format.h>
#include <glib.h>
#include <algorithm>
#include <map>
#include <utility>
#include <vector>

namespace {
// A point as charted: its coordinates as GPX writes them, and when it was
struct MemoryPoint {
    std::string latitude, longitude;
    time_t      when;
};
}

// The ways not written to a file, by the name it would have
static std::map<std::string, std::vector<MemoryPoint>> g_memoryRoutes;

static bool hasFile(const std::string &path)
{
    return g_file_test(path.c_str(), G_FILE_TEST_EXISTS);
}

bool getLiveRouteEnd(const std::string &gpxPath, time_t &when)
{
    // The later of the file's last point and memory's
    time_t file  = 0;
    bool   found = hasFile(gpxPath) && getLastTrackPointTime(gpxPath, file);
    when         = file;
    auto it = g_memoryRoutes.find(gpxPath);
    if ((it != g_memoryRoutes.end()) && !it->second.empty()) {
        when  = std::max(when, it->second.back().when);
        found = true;
    }
    return found;
}

#ifndef NoLibsoup

#include "config.h"
#include "format.h"
#include "translate.h"
#include <libsoup/soup.h>
#include <purple.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

// A request for points that are not there yet is answered once one comes, or after this long
enum { WAIT_SECONDS = 25 };

static const char LEAFLET[] = "https://cdnjs.cloudflare.com/ajax/libs/leaflet/1.9.4";
// The page gets the way's points: a Leaflet that is not the one released, as one tampered with on
// its way, is refused
static const char LEAFLET_JS_SRI[]  = "sha512-BwHfrr4c9kmRkLw6iXFdzcdWV/PGkVgiIyIWLLlTSXzWQzxuSg4DiQUCpauz/EWjgk5TYQqX/kvn9pG1NpYfqg==";
static const char LEAFLET_CSS_SRI[] = "sha512-Zcn6bjR/8RZbLEpLIeOwNtzREBAJnUKESxces60Mpoj+2okopSAcSUIUOseddDm0cxnGQzxIR7vJgsLZbdLE3w==";

// As lively-track's page, asking for the points again as soon as it has them, the server holding
// the request until one is added
static const char PAGE[] = R"(<!doctype html>
<meta charset=utf-8>
<meta name=viewport content="width=device-width, initial-scale=1">
<title>%4$s</title>
<link rel=stylesheet href="%1$s/leaflet.css" integrity="%3$s" crossorigin=anonymous>
<script src="%1$s/leaflet.js" integrity="%2$s" crossorigin=anonymous></script>
<div id=m style="position:fixed;inset:0"></div>
<script>
var m = L.map('m'), line = null, dot = null, fitting = false, touched = false, count = 0;

L.tileLayer('https://tile.openstreetmap.org/{z}/{x}/{y}.png', {
	attribution: '&copy; OpenStreetMap contributors',
	maxZoom: 19
}).addTo(m);
/* The view follows the way until the user moves or zooms it */
m.on('zoomstart movestart', function () {
	if (!fitting)
		touched = true;
});

function show(points)
{
	/* The time in its title is when the way last grew */
	if (!points.length || (points.length == count))
		return;
	count = points.length;
	if (line) {
		line.setLatLngs(points);
		dot.setLatLng(points[points.length - 1]);
	} else {
		line = L.polyline(points, {weight: 3}).addTo(m);
		dot = L.circleMarker(points[points.length - 1], {radius: 6}).addTo(m);
	}
	/* Not animated, so that its own zooming is over before fitting is */
	if (!touched) {
		fitting = true;
		m.fitBounds(line.getBounds().pad(0.1), {maxZoom: 17, animate: false});
		fitting = false;
	}
	document.title = %5$s.replace('{}', new Date().toLocaleTimeString());
}

function poll()
{
	fetch('points?after=' + count, {cache: 'no-store'})
	    .then(function (r) { return r.json(); })
	    .then(function (p) { show(p); poll(); })
	    .catch(function () { setTimeout(poll, 30000); });
}

poll();
</script>
)";

#if SOUP_MAJOR_VERSION >= 3
using RouteMessage = SoupServerMessage;
#else
using RouteMessage = SoupMessage;
#endif

// Each route under a path of its own, made up at random, which only the page opened for it is told:
// one address leads to no other way, of another chat or account
struct Route {
    std::string path;  // its GPX file
    std::string token;
};

namespace {
struct Waiting {
    RouteMessage *message;
    std::string   path;  // its route's GPX file
    size_t        after;
    guint         timer;
    gulong        finished;
};
}

static SoupServer              *g_server = nullptr;
static std::string              g_base;   // http://127.0.0.1:<port>/
static std::vector<Route>       g_routes;
static std::vector<Waiting *>   g_waiting;

// The way's points, as GPX has them, in the order they came: those written to its file, while the
// conversation was logged, and those kept in memory, while it was not, together
static std::vector<std::pair<std::string, std::string>> readPoints(const std::string &path)
{
    // Memory has every point since the plugin was loaded, logged or not, in the order they came; the
    // file, those of the conversation's history from before, which come first
    std::vector<MemoryPoint> all;
    auto        it    = g_memoryRoutes.find(path);
    const bool  held  = (it != g_memoryRoutes.end()) && !it->second.empty();
    const time_t since = held ? it->second.front().when : 0;
    gchar *data = nullptr;
    if (g_file_get_contents(path.c_str(), &data, nullptr, nullptr)) {
        for (const char *p = strstr(data, "<trkpt lat=\""); p; p = strstr(p + 1, "<trkpt lat=\"")) {
            const char *lat    = p + strlen("<trkpt lat=\"");
            const char *latEnd = strchr(lat, '"');
            const char *lon    = latEnd ? strstr(latEnd, "lon=\"") : nullptr;
            const char *lonEnd = lon ? strchr(lon + 5, '"') : nullptr;
            if (!lonEnd)
                break;
            const char *time  = strstr(lonEnd, "<time>");
            struct tm   utc   = {};
            time_t      when  = (time && strptime(time + 6, "%Y-%m-%dT%H:%M:%SZ", &utc)) ? timegm(&utc) : 0;
            if (!held || (when < since))
                all.push_back({std::string(lat, latEnd), std::string(lon + 5, lonEnd), when});
        }
        g_free(data);
    }
    if (held)
        all.insert(all.end(), it->second.begin(), it->second.end());
    std::vector<std::pair<std::string, std::string>> points;
    // Numbers only: what goes into the page as JSON
    auto isNumber = [](const std::string &s) {
        return !s.empty() && (s.find_first_not_of("-.0123456789") == std::string::npos);
    };
    for (const MemoryPoint &point: all)
        if (isNumber(point.latitude) && isNumber(point.longitude))
            points.emplace_back(point.latitude, point.longitude);
    return points;
}

static std::string makePointsJson(const std::vector<std::pair<std::string, std::string>> &points)
{
    std::string json = "[";
    for (const auto &point: points)
        json += ((json.size() > 1) ? ",[" : "[") + point.first + "," + point.second + "]";
    return json + "]";
}

static void reply(RouteMessage *message, guint status, const char *type, const std::string &body)
{
#if SOUP_MAJOR_VERSION >= 3
    soup_server_message_set_status(message, status, nullptr);
    SoupMessageHeaders *headers = soup_server_message_get_response_headers(message);
#else
    soup_message_set_status(message, status);
    SoupMessageHeaders *headers = message->response_headers;
#endif
    soup_message_headers_replace(headers, "Cache-Control", "no-store");
    if (type)
#if SOUP_MAJOR_VERSION >= 3
        soup_server_message_set_response(message, type, SOUP_MEMORY_COPY, body.data(), body.size());
#else
        soup_message_set_response(message, type, SOUP_MEMORY_COPY, body.data(), body.size());
#endif
}

// libsoup 3.2 moved these to the message, deprecating the server's own
static void pause(RouteMessage *message)
{
#if SOUP_CHECK_VERSION(3, 2, 0)
    soup_server_message_pause(message);
#else
    soup_server_pause_message(g_server, message);
#endif
}

static void unpause(RouteMessage *message)
{
#if SOUP_CHECK_VERSION(3, 2, 0)
    soup_server_message_unpause(message);
#else
    soup_server_unpause_message(g_server, message);
#endif
}

// Text for the page's markup, or for a string of its script
static std::string escapeHtml(const std::string &text)
{
    gchar      *escaped = g_markup_escape_text(text.c_str(), -1);
    std::string result  = escaped;
    g_free(escaped);
    return result;
}

static std::string makeScriptString(const std::string &text)
{
    std::string result = "'";
    for (char c: text) {
        unsigned char u = c;
        if ((c == '\\') || (c == '\'') || (c == '<') || (u < 0x20)) {
            char escape[8];
            snprintf(escape, sizeof(escape), "\\x%02x", u);
            result += escape;
        } else
            result += c;
    }
    return result + "'";
}

// Its points, all of them, the page's own being replaced, and the waiting it no longer does
static void answer(Waiting *waiting)
{
    g_waiting.erase(std::remove(g_waiting.begin(), g_waiting.end(), waiting), g_waiting.end());
    if (waiting->timer)
        g_source_remove(waiting->timer);
    g_signal_handler_disconnect(waiting->message, waiting->finished);
    reply(waiting->message, SOUP_STATUS_OK, "application/json", makePointsJson(readPoints(waiting->path)));
    unpause(waiting->message);
    delete waiting;
}

// Gone, as the page was closed while waiting
static void waitingFinished(RouteMessage *, gpointer data)
{
    Waiting *waiting = static_cast<Waiting *>(data);
    g_waiting.erase(std::remove(g_waiting.begin(), g_waiting.end(), waiting), g_waiting.end());
    if (waiting->timer)
        g_source_remove(waiting->timer);
    delete waiting;
}

static gboolean waitedLongEnough(gpointer data)
{
    Waiting *waiting = static_cast<Waiting *>(data);
    waiting->timer   = 0;
    answer(waiting);
    return FALSE;
}

static void handle(RouteMessage *message, const char *method, const char *path, GHashTable *query)
{
    // Only a route's own address, its page or its points: nothing by a file name
    size_t      route = g_routes.size();
    std::string what;
    for (size_t i = 0; path && (i < g_routes.size()); i++) {
        std::string prefix = "/" + g_routes[i].token + "/";
        if (g_str_has_prefix(path, prefix.c_str())) {
            route = i;
            what  = path + prefix.size();
        }
    }
    if ((route == g_routes.size()) || (!what.empty() && (what != "points"))) {
        reply(message, SOUP_STATUS_NOT_FOUND, "text/plain", "Not found\n");
        return;
    }
    if (strcmp(method, "GET")) {
        reply(message, SOUP_STATUS_METHOD_NOT_ALLOWED, "text/plain", "Only GET\n");
        return;
    }
    if (what.empty()) {
        // TRANSLATOR: Title of the web page charting a live location's route
        std::string title = _("Route");
        // TRANSLATOR: Title of the web page charting a live location's route, as it is updated. Keep {}, the time it was.
        std::string updated = _("Route, {}");
        gchar *page = g_strdup_printf(PAGE, LEAFLET, LEAFLET_JS_SRI, LEAFLET_CSS_SRI, escapeHtml(title).c_str(),
                                      makeScriptString(updated).c_str());
        reply(message, SOUP_STATUS_OK, "text/html; charset=utf-8", page);
        g_free(page);
        return;
    }
    // Answered at once if it has more than the page has, or held until it does
    const char *after  = query ? static_cast<const char *>(g_hash_table_lookup(query, "after")) : nullptr;
    size_t      known  = after ? strtoul(after, nullptr, 10) : 0;
    auto        points = readPoints(g_routes[route].path);
    if (points.size() > known) {
        reply(message, SOUP_STATUS_OK, "application/json", makePointsJson(points));
        return;
    }
    Waiting *waiting  = new Waiting{message, g_routes[route].path, known, 0, 0};
    waiting->timer    = g_timeout_add_seconds(WAIT_SECONDS, waitedLongEnough, waiting);
    waiting->finished = g_signal_connect(message, "finished", G_CALLBACK(waitingFinished), waiting);
    g_waiting.push_back(waiting);
    pause(message);
}

#if SOUP_MAJOR_VERSION >= 3
static void serverCallback(SoupServer *, SoupServerMessage *message, const char *path, GHashTable *query, gpointer)
{
    handle(message, soup_server_message_get_method(message), path, query);
}
#else
static void serverCallback(SoupServer *, SoupMessage *message, const char *path, GHashTable *query,
                           SoupClientContext *, gpointer)
{
    handle(message, message->method, path, query);
}
#endif

// Not to be guessed by whoever else may connect to 127.0.0.1
static std::string makeToken()
{
    unsigned char bytes[16];
    FILE         *random = fopen("/dev/urandom", "rb");
    bool          read   = random && (fread(bytes, 1, sizeof(bytes), random) == sizeof(bytes));
    if (random)
        fclose(random);
    if (!read)
        for (unsigned char &byte: bytes)
            byte = g_random_int_range(0, 256);
    std::string token;
    char        hex[3];
    for (unsigned char byte: bytes) {
        snprintf(hex, sizeof(hex), "%02x", byte);
        token += hex;
    }
    return token;
}

static bool startServer()
{
    if (g_server)
        return true;
    g_server     = soup_server_new(nullptr, nullptr);
    GError *error = nullptr;
    if (!g_server || !soup_server_listen_local(g_server, 0, SOUP_SERVER_LISTEN_IPV4_ONLY, &error)) {
        purple_debug_warning(config::pluginId, "Cannot serve routes: %s\n", error ? error->message : "no server");
        if (error)
            g_error_free(error);
        if (g_server)
            g_object_unref(g_server);
        g_server = nullptr;
        return false;
    }
    GSList *uris = soup_server_get_uris(g_server);
    guint   port = 0;
#if SOUP_MAJOR_VERSION >= 3
    if (uris)
        port = g_uri_get_port(static_cast<GUri *>(uris->data));
    g_slist_free_full(uris, reinterpret_cast<GDestroyNotify>(g_uri_unref));
#else
    if (uris)
        port = soup_uri_get_port(static_cast<SoupURI *>(uris->data));
    g_slist_free_full(uris, reinterpret_cast<GDestroyNotify>(soup_uri_free));
#endif
    g_base = "http://127.0.0.1:" + std::to_string(port) + "/";
    soup_server_add_handler(g_server, nullptr, serverCallback, nullptr, nullptr);
    purple_debug_info(config::pluginId, "Serving routes on 127.0.0.1:%u\n", port);
    return true;
}

bool canChartLiveRoutes()
{
    return true;
}

std::string serveLiveRoute(const std::string &gpxPath)
{
    if (!startServer())
        return std::string();
    auto it = std::find_if(g_routes.begin(), g_routes.end(), [&gpxPath](const Route &r) { return r.path == gpxPath; });
    if (it == g_routes.end())
        it = g_routes.insert(g_routes.end(), Route{gpxPath, makeToken()});
    return g_base + it->token + "/";
}

void liveRouteUpdated(const std::string &gpxPath)
{
    std::vector<Waiting *> ready;
    for (Waiting *waiting: g_waiting)
        if (waiting->path == gpxPath)
            ready.push_back(waiting);
    for (Waiting *waiting: ready)
        answer(waiting);
}

void addLiveRoutePoint(const std::string &gpxPath, double latitude, double longitude, time_t when)
{
    g_memoryRoutes[gpxPath].push_back({fmt::format("{:.6f}", latitude), fmt::format("{:.6f}", longitude), when});
    liveRouteUpdated(gpxPath);
}

void forgetLiveRoutes(const std::string &pathPrefix)
{
    for (auto it = g_memoryRoutes.begin(); it != g_memoryRoutes.end();)
        it = it->first.compare(0, pathPrefix.size(), pathPrefix) ? std::next(it) : g_memoryRoutes.erase(it);
    // Pages waiting for points of a way that is no more are let go, with nothing
    std::vector<Waiting *> gone;
    for (Waiting *waiting: g_waiting)
        if (!waiting->path.compare(0, pathPrefix.size(), pathPrefix))
            gone.push_back(waiting);
    for (Waiting *waiting: gone) {
        g_waiting.erase(std::remove(g_waiting.begin(), g_waiting.end(), waiting), g_waiting.end());
        if (waiting->timer)
            g_source_remove(waiting->timer);
        g_signal_handler_disconnect(waiting->message, waiting->finished);
        reply(waiting->message, SOUP_STATUS_NOT_FOUND, "text/plain", "Not found\n");
        unpause(waiting->message);
        delete waiting;
    }
    g_routes.erase(std::remove_if(g_routes.begin(), g_routes.end(),
                                  [&pathPrefix](const Route &r) { return !r.path.compare(0, pathPrefix.size(), pathPrefix); }),
                   g_routes.end());
}

void stopLiveRoutes()
{
    while (!g_waiting.empty())
        answer(g_waiting.front());
    if (g_server) {
        soup_server_disconnect(g_server);
        g_object_unref(g_server);
    }
    g_server = nullptr;
    g_routes.clear();
    g_memoryRoutes.clear();
}

#else

bool canChartLiveRoutes()
{
    return false;
}

std::string serveLiveRoute(const std::string &)
{
    return std::string();
}

void liveRouteUpdated(const std::string &)
{
}

void addLiveRoutePoint(const std::string &, double, double, time_t)
{
}

void forgetLiveRoutes(const std::string &pathPrefix)
{
    for (auto it = g_memoryRoutes.begin(); it != g_memoryRoutes.end();)
        it = it->first.compare(0, pathPrefix.size(), pathPrefix) ? std::next(it) : g_memoryRoutes.erase(it);
}

void stopLiveRoutes()
{
}

#endif
