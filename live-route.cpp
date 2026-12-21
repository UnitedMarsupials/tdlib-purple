#include "live-route.h"
#include "buildopt.h"

#ifndef NoLibsoup

#include "config.h"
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

// As lively-track's page, asking for the points again as soon as it has them, the server holding
// the request until one is added
static const char PAGE[] = R"(<!doctype html>
<meta charset=utf-8>
<meta name=viewport content="width=device-width, initial-scale=1">
<title>Route</title>
<link rel=stylesheet href="%1$s/leaflet.css">
<script src="%1$s/leaflet.js"></script>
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
	if (!points.length)
		return;
	count = points.length;
	if (line) {
		line.setLatLngs(points);
		dot.setLatLng(points[points.length - 1]);
	} else {
		line = L.polyline(points, {weight: 3}).addTo(m);
		dot = L.circleMarker(points[points.length - 1], {radius: 6}).addTo(m);
	}
	if (!touched) {
		fitting = true;
		m.fitBounds(line.getBounds().pad(0.1), {maxZoom: 17});
		fitting = false;
	}
	document.title = 'Route, ' + new Date().toLocaleTimeString();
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

namespace {
struct Waiting {
    RouteMessage *message;
    size_t        route;
    size_t        after;
    guint         timer;
    gulong        finished;
};
}

static SoupServer              *g_server = nullptr;
static std::string              g_base;   // http://127.0.0.1:<port>/<token>/
static std::string              g_prefix; // /<token>/
static std::vector<std::string> g_routes; // their files, by the number in their address
static std::vector<Waiting *>   g_waiting;

// The way's points, as GPX has them: in the order they came
static std::vector<std::pair<std::string, std::string>> readPoints(const std::string &path)
{
    std::vector<std::pair<std::string, std::string>> points;
    gchar *data = nullptr;
    if (!g_file_get_contents(path.c_str(), &data, nullptr, nullptr))
        return points;
    for (const char *p = strstr(data, "<trkpt lat=\""); p; p = strstr(p + 1, "<trkpt lat=\"")) {
        const char *lat    = p + strlen("<trkpt lat=\"");
        const char *latEnd = strchr(lat, '"');
        const char *lon    = latEnd ? strstr(latEnd, "lon=\"") : nullptr;
        const char *lonEnd = lon ? strchr(lon + 5, '"') : nullptr;
        if (!lonEnd)
            break;
        std::string latitude(lat, latEnd), longitude(lon + 5, lonEnd);
        // Numbers only: what goes into the page as JSON
        auto isNumber = [](const std::string &s) {
            return !s.empty() && (s.find_first_not_of("-.0123456789") == std::string::npos);
        };
        if (isNumber(latitude) && isNumber(longitude))
            points.emplace_back(latitude, longitude);
    }
    g_free(data);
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

static void pause(RouteMessage *message)
{
#if SOUP_MAJOR_VERSION >= 3
    soup_server_message_pause(message);
#else
    soup_server_pause_message(g_server, message);
#endif
}

static void unpause(RouteMessage *message)
{
#if SOUP_MAJOR_VERSION >= 3
    soup_server_message_unpause(message);
#else
    soup_server_unpause_message(g_server, message);
#endif
}

// Its points, all of them, the page's own being replaced, and the waiting it no longer does
static void answer(Waiting *waiting)
{
    g_waiting.erase(std::remove(g_waiting.begin(), g_waiting.end(), waiting), g_waiting.end());
    if (waiting->timer)
        g_source_remove(waiting->timer);
    g_signal_handler_disconnect(waiting->message, waiting->finished);
    reply(waiting->message, SOUP_STATUS_OK, "application/json", makePointsJson(readPoints(g_routes[waiting->route])));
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
    // Only under the address it was given out under; a route by its number, nothing by a file name
    std::string rest = (path && g_str_has_prefix(path, g_prefix.c_str())) ? path + g_prefix.size() : "";
    char       *end  = nullptr;
    unsigned long route = (rest.size() > 1 && rest[0] == 'r') ? strtoul(rest.c_str() + 1, &end, 10) : 0;
    std::string what  = end ? end : "";
    if (!end || (end == rest.c_str() + 1) || (route >= g_routes.size()) || ((what != "/") && (what != "/points"))) {
        reply(message, SOUP_STATUS_NOT_FOUND, "text/plain", "Not found\n");
        return;
    }
    if (strcmp(method, "GET")) {
        reply(message, SOUP_STATUS_METHOD_NOT_ALLOWED, "text/plain", "Only GET\n");
        return;
    }
    if (what == "/") {
        gchar *page = g_strdup_printf(PAGE, LEAFLET);
        reply(message, SOUP_STATUS_OK, "text/html; charset=utf-8", page);
        g_free(page);
        return;
    }
    // Answered at once if it has more than the page has, or held until it does
    const char *after  = query ? static_cast<const char *>(g_hash_table_lookup(query, "after")) : nullptr;
    size_t      known  = after ? strtoul(after, nullptr, 10) : 0;
    auto        points = readPoints(g_routes[route]);
    if (points.size() > known) {
        reply(message, SOUP_STATUS_OK, "application/json", makePointsJson(points));
        return;
    }
    Waiting *waiting  = new Waiting{message, route, known, 0, 0};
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
    g_prefix = "/" + makeToken() + "/";
    g_base   = "http://127.0.0.1:" + std::to_string(port) + g_prefix;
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
    auto it = std::find(g_routes.begin(), g_routes.end(), gpxPath);
    size_t route = it - g_routes.begin();
    if (it == g_routes.end())
        g_routes.push_back(gpxPath);
    return g_base + "r" + std::to_string(route) + "/";
}

void liveRouteUpdated(const std::string &gpxPath)
{
    auto it = std::find(g_routes.begin(), g_routes.end(), gpxPath);
    if (it == g_routes.end())
        return;
    size_t route = it - g_routes.begin();
    std::vector<Waiting *> ready;
    for (Waiting *waiting: g_waiting)
        if (waiting->route == route)
            ready.push_back(waiting);
    for (Waiting *waiting: ready)
        answer(waiting);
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

void stopLiveRoutes()
{
}

#endif
