#include "buildopt.h"
#include "gpx-track.h"
#include "live-route.h"
#include "client-utils.h"
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <gtest/gtest.h>
#include <string>

#ifndef NoLibsoup

namespace {
// A request to the server, which answers only as the main loop turns: its reply as it comes, whole
// once the server has closed the connection
struct Request {
    GSocketConnection *connection = nullptr;
    GCancellable      *cancel     = g_cancellable_new();
    std::string        reply;
    bool               done = false;
    char               buffer[4096];
    // A read still under way is called off, and its callback let run, before this is gone
    ~Request()
    {
        g_cancellable_cancel(cancel);
        while (connection && !done)
            g_main_context_iteration(nullptr, TRUE);
        if (connection)
            g_object_unref(connection);
        g_object_unref(cancel);
    }
};
}

static void readMore(GObject *stream, GAsyncResult *result, gpointer data)
{
    Request *request = static_cast<Request *>(data);
    gssize   size    = g_input_stream_read_finish(G_INPUT_STREAM(stream), result, nullptr);
    if (size <= 0) {
        request->done = true;
        return;
    }
    request->reply.append(request->buffer, size);
    g_input_stream_read_async(G_INPUT_STREAM(stream), request->buffer, sizeof(request->buffer), G_PRIORITY_DEFAULT,
                              request->cancel, readMore, request);
}

// "http://127.0.0.1:<port>/<path>" asked for, and the loop turned until answered, or only so many
// times, as for a reply held back
static void startRequest(Request &request, const std::string &url)
{
    std::string rest = url.substr(strlen("http://127.0.0.1:"));
    guint16     port = atoi(rest.c_str());
    std::string path = rest.substr(rest.find('/'));
    // Straight to 127.0.0.1: GLib's proxy resolver, libproxy's, is not to be asked, as its JavaScript
    // engine, duktape, trips valgrind
    GSocketClient *client = g_socket_client_new();
    g_socket_client_set_enable_proxy(client, FALSE);
    request.connection = g_socket_client_connect_to_host(client, "127.0.0.1", port, nullptr, nullptr);
    g_object_unref(client);
    ASSERT_NE(nullptr, request.connection);
    std::string head = "GET " + path + " HTTP/1.0\r\nHost: 127.0.0.1\r\n\r\n";
    GOutputStream *out = g_io_stream_get_output_stream(G_IO_STREAM(request.connection));
    ASSERT_TRUE(g_output_stream_write_all(out, head.data(), head.size(), nullptr, nullptr, nullptr));
    GInputStream *in = g_io_stream_get_input_stream(G_IO_STREAM(request.connection));
    g_input_stream_read_async(in, request.buffer, sizeof(request.buffer), G_PRIORITY_DEFAULT, request.cancel,
                              readMore, &request);
}

static void turnLoop(Request &request, int times)
{
    for (int i = 0; (i < times) && !request.done; i++)
        g_main_context_iteration(nullptr, FALSE), g_usleep(1000);
}

static std::string get(const std::string &url)
{
    Request request;
    startRequest(request, url);
    turnLoop(request, 5000);
    EXPECT_TRUE(request.done);
    return request.reply;
}

static std::string body(const std::string &reply)
{
    size_t start = reply.find("\r\n\r\n");
    return (start == std::string::npos) ? std::string() : reply.substr(start + 4);
}

// A message's way forgotten is not another's whose id only begins with its own; a chat's or an
// account's are all of them
TEST(LiveRoute, OneOrAllOfChat)
{
    EXPECT_TRUE(isRouteOf("/account/5-1048576", "/account/5-1048576"));
    EXPECT_FALSE(isRouteOf("/account/5-10485760", "/account/5-1048576"));
    EXPECT_FALSE(isRouteOf("/account/5-104857", "/account/5-1048576"));
    EXPECT_TRUE(isRouteOf("/account/5-1048576", "/account/5-"));
    EXPECT_FALSE(isRouteOf("/account/55-1048576", "/account/5-"));
    EXPECT_TRUE(isRouteOf("/account/5-1048576", "/account/"));
}

TEST(LiveRoute, Served)
{
    EXPECT_TRUE(canChartLiveRoutes());
    const std::string walk = "/account/walk";
    addLiveRoutePoint(walk, 50.45, 30.52, 1000);

    std::string url = serveLiveRoute(walk);
    ASSERT_EQ(0u, url.find("http://127.0.0.1:"));
    // The same way, the same page
    EXPECT_EQ(url, serveLiveRoute(walk));

    std::string page = get(url);
    EXPECT_EQ(0u, page.find("HTTP/1.0 200")) << page.substr(0, 40);
    EXPECT_NE(std::string::npos, page.find("leaflet.js\" integrity=\"sha512-"));
    EXPECT_NE(std::string::npos, page.find("<title>Route</title>"));
    EXPECT_EQ("[[50.450000,30.520000]]", body(get(url + "points?after=0")));

    // Nothing to be had under another token, or by a way's name
    std::string base = url.substr(0, url.find('/', strlen("http://127.0.0.1:")));
    EXPECT_EQ(0u, get(base + "/wrong/").find("HTTP/1.0 404"));
    EXPECT_EQ(0u, get(url + "../../account/walk").find("HTTP/1.0 404"));

    // Held until a point is added
    Request waiting;
    startRequest(waiting, url + "points?after=1");
    turnLoop(waiting, 300);
    EXPECT_FALSE(waiting.done);
    addLiveRoutePoint(walk, 50.46, 30.53, 1060);
    turnLoop(waiting, 5000);
    EXPECT_TRUE(waiting.done);
    EXPECT_EQ("[[50.450000,30.520000],[50.460000,30.530000]]", body(waiting.reply));

    // ...or until those from before are read back
    Request history;
    startRequest(history, url + "points?after=2");
    turnLoop(history, 300);
    EXPECT_FALSE(history.done);
    setLiveRouteHistory(walk, {{"50.440000", "30.510000", 900}});
    turnLoop(history, 5000);
    EXPECT_TRUE(history.done);
    EXPECT_EQ("[[50.440000,30.510000],[50.450000,30.520000],[50.460000,30.530000]]", body(history.reply));
    // One left out, as no earlier than memory's first, is not its end either
    time_t walkEnd = 0;
    setLiveRouteHistory(walk, {{"50.440000", "30.510000", 2000}});
    EXPECT_TRUE(getLiveRouteEnd(walk, walkEnd));
    EXPECT_EQ(1060, walkEnd);
    setLiveRouteHistory(walk, {});

    // Another route has an address of its own, which the first one's does not reach
    const std::string drive = "/account/drive";
    addLiveRoutePoint(drive, 48.85, 2.35, 1000);
    std::string otherUrl = serveLiveRoute(drive);
    EXPECT_NE(url, otherUrl);
    EXPECT_EQ("[[48.850000,2.350000]]", body(get(otherUrl + "points?after=0")));
    EXPECT_EQ("[[50.450000,30.520000],[50.460000,30.530000]]", body(get(url + "points?after=0")));

    // A route with points logged before, and this session's in memory, in the order they came, two of
    // them in the same second: the logged ones from memory's first on left to memory
    const std::string mixed = "/account/mixed";
    setLiveRouteHistory(mixed, {{"40.690000", "-73.990000", 800}, {"40.710000", "-74.010000", 1000}});
    addLiveRoutePoint(mixed, 40.70, -74.00, 900);
    addLiveRoutePoint(mixed, 40.71, -74.01, 1000);
    addLiveRoutePoint(mixed, 40.72, -74.02, 1000);
    addLiveRoutePoint(mixed, 40.71, -74.01, 1100);
    EXPECT_EQ("[[40.690000,-73.990000],[40.700000,-74.000000],[40.710000,-74.010000],[40.720000,-74.020000],"
              "[40.710000,-74.010000]]",
              body(get(serveLiveRoute(mixed) + "points?after=0")));
    time_t end = 0;
    EXPECT_TRUE(getLiveRouteEnd(mixed, end));
    EXPECT_EQ(1100, end);

    // Those of the account forgotten together
    forgetLiveRoutes("/account/");
    EXPECT_FALSE(getLiveRouteEnd(mixed, end));
    EXPECT_FALSE(getLiveRouteEnd(walk, end));
    EXPECT_EQ(0u, get(url + "points?after=0").find("HTTP/1.0 404"));
    stopLiveRoutes();
}

// The way written for the desktop's program for GPS tracks, whole, for the user alone
TEST(GpxTrack, Written)
{
    gchar *dir = g_build_filename(g_get_tmp_dir(), "gpx-track-test-XXXXXX", nullptr);
    ASSERT_NE(nullptr, g_mkdtemp(dir));
    std::string path = std::string(dir) + "/new/walk.gpx";
    ASSERT_TRUE(writeTrack(path, {{"50.450000", "30.520000", 1000}, {"50.460000", "30.530000", 1060}}));
    gchar *data = nullptr;
    ASSERT_TRUE(g_file_get_contents(path.c_str(), &data, nullptr, nullptr));
    EXPECT_STREQ("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                 "<gpx version=\"1.1\" creator=\"tdlib-purple\" xmlns=\"http://www.topografix.com/GPX/1/1\">\n"
                 "<trk><trkseg>\n"
                 "<trkpt lat=\"50.450000\" lon=\"30.520000\"><time>1970-01-01T00:16:40Z</time></trkpt>\n"
                 "<trkpt lat=\"50.460000\" lon=\"30.530000\"><time>1970-01-01T00:17:40Z</time></trkpt>\n"
                 "</trkseg></trk>\n</gpx>\n", data);
    g_free(data);
    GStatBuf status;
    ASSERT_EQ(0, g_stat(path.c_str(), &status));
    EXPECT_EQ(0600u, status.st_mode & 0777);
    g_remove(path.c_str());
    gchar *made = g_path_get_dirname(path.c_str());
    g_rmdir(made);
    g_free(made);
    g_rmdir(dir);
    g_free(dir);
}

// Linked with libsoup, and with it a plain SQLite, the process still finds SQLite in SQLCipher first,
// which TDLib's database needs
TEST(LiveRoute, SqlcipherFirst)
{
    EXPECT_EQ("", findForeignSqlite());
}

#else

TEST(LiveRoute, NotBuilt)
{
    EXPECT_FALSE(canChartLiveRoutes());
    EXPECT_EQ("", serveLiveRoute("/nowhere"));
}

#endif
