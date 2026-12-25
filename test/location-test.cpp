#include "fixture.h"
#include "libpurple-mock.h"
#include "buildopt.h"
#include "config.h"
#include "receiving.h"
#include "td-client.h"
#include "client-utils.h"
#include "gpx-track.h"
#include "live-route.h"
#include "map-pin.h"
#include "log-history.h"
#include <glib.h>
#include <clocale>
#include <ctime>

class LocationTest: public CommTest {
protected:
    const int64_t messageId = 1;
    const int32_t date      = 10001;
    const int32_t editDate  = 10100;

    void receive(object_ptr<MessageContent> content, const std::string &expectedText,
                 object_ptr<getMapThumbnailFile> mapRequest);
};

// A message come, its update made by field name
static object_ptr<updateNewMessage> newMessageUpdate(object_ptr<message> &&message)
{
    auto update      = make_object<updateNewMessage>();
    update->message_ = std::move(message);
    return update;
}

// Telegram's map of the place: outside Pidgin's tab, as big as its thumbnails
static object_ptr<getMapThumbnailFile> makeMapRequest(double latitude, double longitude, int32_t zoom, int64_t chatId)
{
    auto request                   = make_object<getMapThumbnailFile>();
    request->location_             = make_object<location>();
    request->location_->latitude_  = latitude;
    request->location_->longitude_ = longitude;
    request->zoom_                 = zoom;
    request->width_                = 320;
    request->height_               = 240;
    request->scale_                = 1;
    request->chat_id_              = chatId;
    return request;
}

static object_ptr<MessageContent> makeLocation(double latitude, double longitude, double accuracy,
                                               int32_t livePeriod = 0, int32_t expiresIn = 0)
{
    return makeMessageLocation(latitude, longitude, accuracy, livePeriod, expiresIn);
}

static ChatId chatIdOf(int64_t id)
{
    return ChatId::fromString(std::to_string(id).c_str());
}

static MessageId messageIdOf(int64_t id)
{
    return MessageId::fromString(std::to_string(id).c_str());
}

// The latitudes of a way, in the order they came
static std::vector<std::string> getLatitudes(const std::vector<RoutePoint> &points)
{
    std::vector<std::string> latitudes;
    for (const RoutePoint &point: points)
        latitudes.push_back(point.latitude);
    return latitudes;
}

// The way's points the lines logged give
static std::vector<RoutePoint> getLoggedPoints(const std::vector<std::string> &logged, int64_t messageId)
{
    std::vector<RoutePoint> points;
    for (const std::string &line: logged)
        parseLoggedRoute(line, messageIdOf(messageId), points);
    return points;
}

// Without a map, as where Telegram has none to give
void LocationTest::receive(object_ptr<MessageContent> content, const std::string &expectedText,
                           object_ptr<getMapThumbnailFile> mapRequest)
{
    tgl.update(newMessageUpdate(makeMessage(
        messageId, userIds[0], chatIds[0], false, date, std::move(content)
    )));
    tgl.verifyRequest(*mapRequest);
    tgl.reply(makeError(400, "No map"));
    prpl.verifyEvents(ServGotImEvent(connection, purpleUserName(0), expectedText, PURPLE_MESSAGE_RECV, date));
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
}

TEST_F(LocationTest, Location)
{
    loginWithOneContact();

    // A decimal comma, as some locales would have it, would break the URI
    std::string oldLocale = setlocale(LC_NUMERIC, nullptr);
    if (!setlocale(LC_NUMERIC, "uk_UA.UTF-8"))
        GTEST_SKIP() << "No uk_UA.UTF-8 locale here";
    // For Pidgin, behind "file://", which its handler strips before passing the rest on
    receive(makeLocation(50.4501, 30.5234, 25),
            "Location: <a href=\"file://geo:50.450100,30.523400;u=25\">50.450100, 30.523400</a>",
            makeMapRequest(50.4501, 30.5234, 15, chatIds[0]));
    setlocale(LC_NUMERIC, oldLocale.c_str());
}

TEST_F(LocationTest, Location_NotPidgin)
{
    loginWithOneContact();
    setUiName("BitlBee");

    receive(makeLocation(-33.8568, 151.2153, 0),
            "Location: <a href=\"geo:-33.856800,151.215300\">-33.856800, 151.215300</a>",
            makeMapRequest(-33.8568, 151.2153, 15, chatIds[0]));
}

// Its tip is at the middle, where the place is; the rest of the map is left alone, as is what lies
// between the rows
TEST_F(LocationTest, MapPin)
{
    enum { WIDTH = 320, HEIGHT = 240, GREY = 200 };
    for (int channels = 3; channels <= 4; channels++) {
        const int                  rowstride = WIDTH * channels + 8;
        std::vector<unsigned char> pixels(rowstride * HEIGHT, GREY);
        drawMapPin(pixels.data(), WIDTH, HEIGHT, rowstride, channels);

        int left = WIDTH, right = 0, top = HEIGHT, bottom = 0;
        for (int y = 0; y < HEIGHT; y++) {
            for (int x = 0; x < WIDTH; x++)
                if (pixels[y * rowstride + x * channels + 1] != GREY) {
                    left   = std::min(left, x);
                    right  = std::max(right, x);
                    top    = std::min(top, y);
                    bottom = std::max(bottom, y);
                }
            for (int x = WIDTH * channels; x < rowstride; x++)
                ASSERT_EQ(GREY, pixels[y * rowstride + x]);
        }
        for (int y = 0; y < HEIGHT; y++)
            for (int x = 0; x < WIDTH; x++)
                if ((x < left) || (x > right) || (y < top) || (y > bottom))
                    for (int c = 0; c < channels; c++)
                        ASSERT_EQ(GREY, pixels[y * rowstride + x * channels + c]) << x << "," << y << "," << c;
        EXPECT_NEAR(WIDTH / 2.0, (left + right + 1) / 2.0, 0.5);
        EXPECT_NEAR(HEIGHT / 2, bottom, 2);
        EXPECT_NEAR(HEIGHT / 9, bottom - top, 5);
        // Red, above the tip
        const unsigned char *above = &pixels[(HEIGHT / 2 - 5) * rowstride + WIDTH / 2 * channels];
        EXPECT_GT(above[0], 2 * above[1]);
    }

    // None on a picture too small for it
    std::vector<unsigned char> small(8 * 8 * 3, GREY);
    drawMapPin(small.data(), 8, 8, 8 * 3, 3);
    EXPECT_EQ(std::vector<unsigned char>(8 * 8 * 3, GREY), small);
}

// The maps the pin is drawn on as a tab is filled from the log, told from pictures people send
TEST_F(LocationTest, MapsByName)
{
    EXPECT_TRUE(isTelegramMap("/home/ann/.purple/tdlib/1/thumbnails/map_15_9660_12323.png"));
    EXPECT_FALSE(isTelegramMap("/home/ann/.purple/tdlib/1/documents/map_15_9660_12323.png"));
    EXPECT_FALSE(isTelegramMap("/home/ann/thumbnails/map_1/photo.jpg"));
    EXPECT_FALSE(isTelegramMap("/home/ann/.purple/tdlib/1/thumbnails/5.jpg"));
    EXPECT_FALSE(isTelegramMap("map_1.png"));
    EXPECT_FALSE(isTelegramMap(""));
}

TEST_F(LocationTest, Venue)
{
    loginWithOneContact();

    receive(makeMessageVenue(50.4501, 30.5234, "Mriya <b>cafe</b>", "Khreshchatyk 1"),
            "<b>Mriya &lt;b&gt;cafe&lt;/b&gt;</b>\nKhreshchatyk 1\n"
            "Location: <a href=\"file://geo:50.450100,30.523400\">50.450100, 30.523400</a>",
            makeMapRequest(50.4501, 30.5234, 16, chatIds[0]));
}

TEST_F(LocationTest, LiveLocationMovedAndStopped)
{
    loginWithOneContact();
    // Its way, each point it was told to be at
    const std::string route = getRouteName(account, chatIdOf(chatIds[0]), messageIdOf(messageId));
    // Charted through a link of the plugin's own, where Pidgin takes them; the desktop here has no
    // program for GPS tracks, whatever the one the tests run on has
    setMessageLinksEnabled(true);
    overrideGpxProgramName("");
    // Built without libsoup, no route is kept, nor linked to: the moves are told by their coordinates
    const bool        charted = canChartLiveRoutes();
    const std::string links   = !charted ? std::string() :
                                " (<a href=\"tdlib://%2B" + selfPhoneNumber + "/" + std::to_string(chatIds[0]) + "/" +
                                std::to_string(messageId) + "/route\">route</a>)";
    receive(makeLocation(50.4501, 30.5234, 0, 0x7FFFFFFF, 0x7FFFFFFF),
            "Live location: <a href=\"file://geo:50.450100,30.523400\">50.450100, 30.523400</a>",
            makeMapRequest(50.4501, 30.5234, 15, chatIds[0]));

    // Moving is said, as of the message fetched again
    tgl.update(makeUpdateMessageContent(chatIds[0], messageId,
                                                 makeLocation(50.4502, 30.5235, 0, 0x7FFFFFFF, 0x7FFFFFFF)));
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    object_ptr<message> moved = makeMessage(messageId, userIds[0], chatIds[0], false, date,
                                            makeLocation(50.4502, 30.5235, 0, 0x7FFFFFFF, 0x7FFFFFFF));
    moved->edit_date_ = editDate - 50;
    tgl.reply(std::move(moved));
    char sentAt[80];
    time_t timestamp = date;
    strftime(sentAt, sizeof(sentAt), "%x %X", localtime(&timestamp));
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), purpleUserName(0),
        userFirstNames[0] + " " + userLastNames[0] + " moved the live location from " + sentAt +
        ": <a href=\"file://geo:50.450200,30.523500\">50.450200, 30.523500</a>" + links,
        PURPLE_MESSAGE_SYSTEM, editDate - 50
    ));
    tgl.verifyNoRequests();

    // ...but not again within a minute
    tgl.update(makeUpdateMessageContent(chatIds[0], messageId,
                                                 makeLocation(50.4504, 30.5237, 0, 0x7FFFFFFF, 0x7FFFFFFF)));
    tgl.verifyNoRequests();
    prpl.verifyNoEvents();

    // Stopping is said whenever it comes; with a program for GPS tracks on the desktop, the way so far
    // can be opened in it too
    overrideGpxProgramName("GpsPrune");
    tgl.update(makeUpdateMessageContent(chatIds[0], messageId,
                                                 makeLocation(50.4503, 30.5236, 0, 0x7FFFFFFF, 0)));
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    object_ptr<message> stopped = makeMessage(messageId, userIds[0], chatIds[0], false, date,
                                              makeLocation(50.4503, 30.5236, 0, 0x7FFFFFFF, 0));
    stopped->edit_date_ = editDate;
    tgl.reply(std::move(stopped));

    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), purpleUserName(0),
        userFirstNames[0] + " " + userLastNames[0] + " stopped sharing the live location from " +
        sentAt + ": <a href=\"file://geo:50.450300,30.523600\">50.450300, 30.523600</a>" +
        (charted ? links.substr(0, links.size() - 1) + ", <a href=\"tdlib://%2B" + selfPhoneNumber + "/" +
                   std::to_string(chatIds[0]) + "/" + std::to_string(messageId) + "/gpx\">in GpsPrune</a>)"
                 : std::string()),
        PURPLE_MESSAGE_SYSTEM, editDate
    ));
    tgl.verifyNoRequests();

    // Deleted, it is not said to have been edited, only moved as it has
    tgl.update(makeUpdateDeleteMessages(chatIds[0], messageId, true, false));
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), purpleUserName(0),
        "The message " + userFirstNames[0] + " " + userLastNames[0] + " sent at " + sentAt + " has been deleted",
        PURPLE_MESSAGE_SYSTEM, 0
    ));

    setMessageLinksEnabled(false);
    overrideGpxProgramName(nullptr);
    // The move let be within the minute is in it too
    EXPECT_EQ(charted ? std::vector<std::string>({"50.450100", "50.450200", "50.450400", "50.450300"})
                      : std::vector<std::string>(),
              getLatitudes(getLiveRoutePoints(route)));
    wipeChatLiveTracks(account, chatIdOf(chatIds[0]));
}

TEST_F(LocationTest, ReplyToLocation)
{
    const int64_t replyId = 2;
    loginWithOneContact();
    receive(makeLocation(50.4501, 30.5234, 0),
            "Location: <a href=\"file://geo:50.450100,30.523400\">50.450100, 30.523400</a>",
            makeMapRequest(50.4501, 30.5234, 15, chatIds[0]));

    object_ptr<message> reply = makeMessage(replyId, userIds[0], chatIds[0], false, date, makeTextMessage("here"));
    reply->reply_to_ = makeReplyTo(messageId);
    tgl.update(make_object<updateNewMessage>(std::move(reply)));
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeMessage(messageId, userIds[0], chatIds[0], false, date, makeLocation(50.4501, 30.5234, 0)));
    prpl.verifyEvents(ServGotImEvent(
        connection, purpleUserName(0),
        "<b>&gt; " + userFirstNames[0] + " " + userLastNames[0] + " wrote:</b>\n&gt; [location]\nhere",
        PURPLE_MESSAGE_RECV, date
    ));
    tgl.verifyRequest(viewMessages(chatIds[0], {replyId}, nullptr, true));
}

// The map is shown above the place, where it is here already, as Telegram's apps show one
TEST_F(LocationTest, Map)
{
    loginWithOneContact();
    tgl.update(newMessageUpdate(makeMessage(
        messageId, userIds[0], chatIds[0], false, date, makeLocation(50.4501, 30.5234, 0)
    )));
    tgl.verifyRequest(*makeMapRequest(50.4501, 30.5234, 15, chatIds[0]));
    tgl.reply(::makeFile(1234, 10000, TEST_SOURCE_DIR "/test.webp"));
    prpl.verifyEvents(ServGotImEvent(
        connection, purpleUserName(0),
        "\n<img id=\"" + std::to_string(getLastImgstoreId()) + "\">\nLocation: <a href=\"file://geo:50.450100,30.523400\">50.450100, 30.523400</a>",
        PurpleMessageFlags(PURPLE_MESSAGE_RECV | PURPLE_MESSAGE_IMAGES), date));
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
}

// Not where the chat's media are not fetched unasked
TEST_F(LocationTest, NoMapWithoutDownloads)
{
    purple_account_set_bool(account, "download-media", FALSE);
    loginWithOneContact();
    tgl.update(newMessageUpdate(makeMessage(
        messageId, userIds[0], chatIds[0], false, date, makeLocation(50.4501, 30.5234, 0)
    )));
    prpl.verifyEvents(ServGotImEvent(
        connection, purpleUserName(0),
        "Location: <a href=\"file://geo:50.450100,30.523400\">50.450100, 30.523400</a>", PURPLE_MESSAGE_RECV,
        date));
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
}

// A map not here yet is fetched once the place is shown, to be written over its stand-in
TEST_F(LocationTest, MapComing)
{
    loginWithOneContact();
    tgl.update(newMessageUpdate(makeMessage(
        messageId, userIds[0], chatIds[0], false, date, makeLocation(50.4501, 30.5234, 0)
    )));
    tgl.verifyRequest(*makeMapRequest(50.4501, 30.5234, 15, chatIds[0]));
    tgl.reply(::makeFile(1234, 10000));
    prpl.verifyEvents(ServGotImEvent(
        connection, purpleUserName(0),
        "Location: <a href=\"file://geo:50.450100,30.523400\">50.450100, 30.523400</a>", PURPLE_MESSAGE_RECV,
        date));
    auto view          = make_object<viewMessages>();
    view->chat_id_     = chatIds[0];
    view->message_ids_ = {messageId};
    view->force_read_  = true;
    auto download          = make_object<downloadFile>();
    download->file_id_     = 1234;
    download->priority_    = 1;
    download->synchronous_ = true;
    tgl.verifyRequests({std::move(view), std::move(download)});
}

// A move of a live location not shown since the account connected is kept in its way all the same,
// which outlives what the conversation shows
TEST_F(LocationTest, MoveOfUnshownMessage)
{
    loginWithOneContact();
    const std::string route = getRouteName(account, chatIdOf(chatIds[0]), messageIdOf(7));
    tgl.update(makeUpdateMessageContent(chatIds[0], 7, makeLocation(50.4502, 30.5235, 0, 0x7FFFFFFF, 0x7FFFFFFF)));
    tgl.verifyNoRequests();
    prpl.verifyNoEvents();
    time_t end = 0;
    EXPECT_EQ(canChartLiveRoutes(), getLiveRouteEnd(route, end));
    wipeChatLiveTracks(account, chatIdOf(chatIds[0]));
}

// The phone may correct the place as soon as it is shared: told a minute later, not before the
// message itself is in the log, which waits for its map's picture
TEST_F(LocationTest, LiveLocationMovedAsShared)
{
    loginWithOneContact();
    tgl.update(newMessageUpdate(makeMessage(messageId, userIds[0], chatIds[0], false, time(nullptr),
                                            makeLocation(50.4501, 30.5234, 0, 28800, 28800))));
    tgl.verifyRequest(*makeMapRequest(50.4501, 30.5234, 15, chatIds[0]));
    tgl.reply(makeError(400, "No map"));
    prpl.discardEvents();
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));

    tgl.update(makeUpdateMessageContent(chatIds[0], messageId, makeLocation(50.4502, 30.5235, 0, 28800, 28800)));
    tgl.verifyNoRequests();
    prpl.verifyNoEvents();
    wipeChatLiveTracks(account, chatIdOf(chatIds[0]));
}

// A phone lying still gives places a few metres apart, or as far as it is unsure of: neither told nor
// charted, till they add up to a move its map would show
TEST_F(LocationTest, LiveLocationLyingStill)
{
    const std::string route = getRouteName(account, chatIdOf(chatIds[0]), messageIdOf(messageId));
    loginWithOneContact();
    receive(makeLocation(50.4501, 30.5234, 5, 0x7FFFFFFF, 0x7FFFFFFF),
            "Live location: <a href=\"file://geo:50.450100,30.523400;u=5\">50.450100, 30.523400</a>",
            makeMapRequest(50.4501, 30.5234, 15, chatIds[0]));
    setLogMarkersEnabled(true);
    takeLoggedMessages();

    tgl.update(makeUpdateMessageContent(chatIds[0], messageId,
                                        makeLocation(50.45013, 30.5234, 5, 0x7FFFFFFF, 0x7FFFFFFF)));
    tgl.update(makeUpdateMessageContent(chatIds[0], messageId,
                                        makeLocation(50.45008, 30.52345, 5, 0x7FFFFFFF, 0x7FFFFFFF)));
    tgl.update(makeUpdateMessageContent(chatIds[0], messageId,
                                        makeLocation(50.4511, 30.5234, 200, 0x7FFFFFFF, 0x7FFFFFFF)));
    tgl.verifyNoRequests();
    prpl.verifyNoEvents();
    EXPECT_TRUE(takeLoggedMessages().empty());
    if (canChartLiveRoutes())
        EXPECT_EQ(std::vector<std::string>({"50.450100"}), getLatitudes(getLiveRoutePoints(route)));

    // Slowly, as from where it was last shown
    tgl.update(makeUpdateMessageContent(chatIds[0], messageId,
                                        makeLocation(50.45018, 30.5234, 5, 0x7FFFFFFF, 0x7FFFFFFF)));
    tgl.verifyNoRequests();
    tgl.update(makeUpdateMessageContent(chatIds[0], messageId,
                                        makeLocation(50.45026, 30.5234, 5, 0x7FFFFFFF, 0x7FFFFFFF)));
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    if (canChartLiveRoutes())
        EXPECT_EQ(std::vector<std::string>({"50.450100", "50.450260"}), getLatitudes(getLiveRoutePoints(route)));
    wipeChatLiveTracks(account, chatIdOf(chatIds[0]));
}

// A logged conversation's notices of a live location's moves have its points since the last notice,
// for the log alone: those let be within the minute too
TEST_F(LocationTest, LiveRouteLoggedWithNotices)
{
    setLogMarkersEnabled(true);
    loginWithOneContact();
    tgl.update(newMessageUpdate(makeMessage(messageId, userIds[0], chatIds[0], false, date,
                                            makeLocation(50.4501, 30.5234, 0, 0x7FFFFFFF, 0x7FFFFFFF))));
    tgl.verifyRequest(*makeMapRequest(50.4501, 30.5234, 15, chatIds[0]));
    tgl.reply(makeError(400, "No map"));
    prpl.discardEvents();
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
    takeLoggedMessages();

    time_t before = time(nullptr);
    tgl.update(makeUpdateMessageContent(chatIds[0], messageId,
                                        makeLocation(50.4502, 30.5235, 0, 0x7FFFFFFF, 0x7FFFFFFF)));
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeMessage(messageId, userIds[0], chatIds[0], false, date,
                          makeLocation(50.4502, 30.5235, 0, 0x7FFFFFFF, 0x7FFFFFFF)));
    prpl.discardEvents();
    std::vector<std::string> logged = takeLoggedMessages();
    ASSERT_EQ(1u, logged.size());
    EXPECT_NE(std::string::npos, logged[0].find("moved the live location"));
    // Where it was is a version of the message, found by its marks in whatever language
    EXPECT_NE(std::string::npos, logged[0].find("<!--tdlib-edit--><a href=\"file://geo:50.450200,30.523500\">"
                                                "50.450200, 30.523500</a><!--/tdlib-edit-->"));
    std::vector<RoutePoint> points = getLoggedPoints(logged, messageId);
    if (!canChartLiveRoutes()) {
        EXPECT_TRUE(points.empty());
        return;
    }
    ASSERT_EQ(std::vector<std::string>({"50.450100", "50.450200"}), getLatitudes(points));
    EXPECT_EQ("30.523500", points[1].longitude);
    EXPECT_EQ(date, points[0].when);
    EXPECT_LE(before, points[1].when);
    EXPECT_GE(time(nullptr), points[1].when);
    // Not shown in the tab
    std::string shown = logged[0];
    EXPECT_TRUE(takeLogOnly(shown));
    EXPECT_EQ(std::string::npos, shown.find("tdlib-route"));

    // Within the minute: nothing logged, till the next notice
    tgl.update(makeUpdateMessageContent(chatIds[0], messageId,
                                        makeLocation(50.4504, 30.5237, 0, 0x7FFFFFFF, 0x7FFFFFFF)));
    tgl.verifyNoRequests();
    EXPECT_TRUE(takeLoggedMessages().empty());
    tgl.update(makeUpdateMessageContent(chatIds[0], messageId, makeLocation(50.4503, 30.5236, 0, 0x7FFFFFFF, 0)));
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeMessage(messageId, userIds[0], chatIds[0], false, date,
                          makeLocation(50.4503, 30.5236, 0, 0x7FFFFFFF, 0)));
    prpl.discardEvents();
    logged = takeLoggedMessages();
    ASSERT_EQ(1u, logged.size());
    EXPECT_NE(std::string::npos, logged[0].find("stopped sharing the live location"));
    EXPECT_EQ(std::vector<std::string>({"50.450400", "50.450300"}), getLatitudes(getLoggedPoints(logged, messageId)));
    wipeChatLiveTracks(account, chatIdOf(chatIds[0]));
}

// One not shown has a line of the log alone, with its place, once its points not logged span a minute,
// or as it stops; the conversation not open, in a log of its own
TEST_F(LocationTest, LiveRouteOfUnshownMessageLogged)
{
    setLogMarkersEnabled(true);
    loginWithOneContact();
    tgl.update(makeUpdateMessageContent(chatIds[0], 7, makeLocation(50.4502, 30.5235, 0, 0x7FFFFFFF, 0x7FFFFFFF)));
    tgl.update(makeUpdateMessageContent(chatIds[0], 7, makeLocation(50.4503, 30.5236, 0, 0x7FFFFFFF, 0x7FFFFFFF)));
    EXPECT_TRUE(takeLoggedMessages().empty());
    tgl.update(makeUpdateMessageContent(chatIds[0], 7, makeLocation(50.4504, 30.5237, 0, 0x7FFFFFFF, 0)));
    tgl.verifyNoRequests();
    prpl.verifyNoEvents();
    std::vector<std::string> logged = takeLoggedMessages();
    if (!canChartLiveRoutes()) {
        EXPECT_TRUE(logged.empty());
        return;
    }
    ASSERT_EQ(1u, logged.size());
    EXPECT_EQ(0u, logged[0].find("Location: <a href=\"file://geo:50.450400,30.523700\">50.450400, 30.523700</a>"
                                 "<!--tdlib-route 7 "));
    EXPECT_EQ(std::vector<std::string>({"50.450200", "50.450300", "50.450400"}),
              getLatitudes(getLoggedPoints(logged, 7)));
    wipeChatLiveTracks(account, chatIdOf(chatIds[0]));
}

// Points not logged yet as the account disconnects are logged then
TEST_F(LocationTest, LiveRouteLoggedOnDisconnect)
{
    setLogMarkersEnabled(true);
    loginWithOneContact();
    tgl.update(makeUpdateMessageContent(chatIds[0], 7, makeLocation(50.4502, 30.5235, 0, 0x7FFFFFFF, 0x7FFFFFFF)));
    EXPECT_TRUE(takeLoggedMessages().empty());
    pluginInfo().close(connection);
    prpl.discardEvents();
    std::vector<std::string> logged = takeLoggedMessages();
    if (!canChartLiveRoutes()) {
        EXPECT_TRUE(logged.empty());
        return;
    }
    ASSERT_EQ(1u, logged.size());
    EXPECT_EQ(0u, logged[0].find("Live location: <a href=\"file://geo:50.450200,30.523500\">"));
    EXPECT_EQ(std::vector<std::string>({"50.450200"}), getLatitudes(getLoggedPoints(logged, 7)));
    wipeChatLiveTracks(account, chatIdOf(chatIds[0]));
}

// ...and as Pidgin quits, before its chats are logged no more
TEST_F(LocationTest, LiveRouteLoggedAsPidginQuits)
{
    setLogMarkersEnabled(true);
    loginWithOneContact();
    tgl.update(makeUpdateMessageContent(chatIds[0], 7, makeLocation(50.4502, 30.5235, 0, 0x7FFFFFFF, 0x7FFFFFFF)));
    EXPECT_TRUE(takeLoggedMessages().empty());
    emitSignal("quitting");
    prpl.discardEvents();
    std::vector<std::string> logged = takeLoggedMessages();
    if (canChartLiveRoutes())
        EXPECT_EQ(std::vector<std::string>({"50.450200"}), getLatitudes(getLoggedPoints(logged, 7)));
    // Once
    pluginInfo().close(connection);
    prpl.discardEvents();
    EXPECT_TRUE(takeLoggedMessages().empty());
    wipeChatLiveTracks(account, chatIdOf(chatIds[0]));
}

// Points not logged yet as their conversation is closed go by its own switch, not by what Pidgin
// logs of others: logged at once, or not at all
TEST_F(LocationTest, LiveRouteOfConversationClosed)
{
    setLogMarkersEnabled(true);
    loginWithOneContact();
    for (bool logging: {false, true}) {
        setLoggingPreferred(!logging);
        PurpleConversation *conv = purple_conversation_new(PURPLE_CONV_TYPE_IM, account, purpleUserName(0).c_str());
        purple_conversation_set_logging(conv, TRUE);
        tgl.update(makeUpdateMessageContent(chatIds[0], logging ? 8 : 7,
                                            makeLocation(50.4502, 30.5235, 0, 0x7FFFFFFF, 0x7FFFFFFF)));
        purple_conversation_set_logging(conv, logging);
        purple_conversation_destroy(conv);
        EXPECT_EQ((logging && canChartLiveRoutes()) ? 1u : 0u, takeLoggedMessages().size());
    }
    setLoggingPreferred(true);
    pluginInfo().close(connection);
    prpl.discardEvents();
    EXPECT_TRUE(takeLoggedMessages().empty());
    wipeChatLiveTracks(account, chatIdOf(chatIds[0]));
}

// Lines of a closed conversation's ways go to one log, until the conversation is opened, when its own
// log begins: the next ones go to a log begun later still, as the logs read back are picked by when
// they began. Not after logging is turned off, the log kept or not.
TEST_F(LocationTest, LiveRouteLogOfClosedConversation)
{
    setLogMarkersEnabled(true);
    loginWithOneContact();
    tgl.update(makeUpdateMessageContent(chatIds[0], 7, makeLocation(50.4502, 30.5235, 0, 0x7FFFFFFF, 0)));
    tgl.update(makeUpdateMessageContent(chatIds[0], 8, makeLocation(50.4503, 30.5236, 0, 0x7FFFFFFF, 0)));
    if (!canChartLiveRoutes())
        return;
    EXPECT_EQ(2u, takeLoggedMessages().size());
    unsigned begun = getLogsBegun();

    PurpleConversation *conv = purple_conversation_new(PURPLE_CONV_TYPE_IM, account, purpleUserName(0).c_str());
    routeConversationOpened(conv);
    purple_conversation_destroy(conv);
    prpl.discardEvents();
    tgl.update(makeUpdateMessageContent(chatIds[0], 9, makeLocation(50.4504, 30.5237, 0, 0x7FFFFFFF, 0)));
    EXPECT_EQ(1u, takeLoggedMessages().size());
    EXPECT_EQ(begun + 1, getLogsBegun());

    tgl.update(makeUpdateMessageContent(chatIds[0], 11, makeLocation(50.4505, 30.5238, 0, 0x7FFFFFFF, 0x7FFFFFFF)));
    setLoggingPreferred(false);
    tgl.update(makeUpdateMessageContent(chatIds[0], 12, makeLocation(50.4506, 30.5239, 0, 0x7FFFFFFF, 0)));
    pluginInfo().close(connection);
    prpl.discardEvents();
    EXPECT_TRUE(takeLoggedMessages().empty());
    setLoggingPreferred(true);
    wipeChatLiveTracks(account, chatIdOf(chatIds[0]));
}

// ...or until another log of it begins, as for a message of ours sent once its tab is closed
TEST_F(LocationTest, LiveRouteLogBeforeAnother)
{
    const int64_t tempId  = 0x100001;
    const int64_t finalId = 0x200000;
    setLogMarkersEnabled(true);
    loginWithOneContact();
    PurpleConversation *conv = purple_conversation_new(PURPLE_CONV_TYPE_IM, account, purpleUserName(0).c_str());
    object_ptr<message> pending = makeMessage(tempId, userIds[0], chatIds[0], true, date, makeTextMessage("Bye"));
    pending->sending_state_ = make_object<messageSendingStatePending>();
    tgl.update(newMessageUpdate(std::move(pending)));
    tgl.verifyRequest(viewMessages(chatIds[0], {tempId}, nullptr, true));
    purple_conversation_destroy(conv);
    prpl.discardEvents();
    tgl.update(makeUpdateMessageContent(chatIds[0], 7, makeLocation(50.4502, 30.5235, 0, 0x7FFFFFFF, 0)));
    unsigned begun = getLogsBegun();

    tgl.update(makeUpdateMessageSendSucceeded(
        makeMessage(finalId, userIds[0], chatIds[0], true, date, makeTextMessage("Bye")), tempId));
    ASSERT_EQ(begun + 1, getLogsBegun());
    tgl.update(makeUpdateMessageContent(chatIds[0], 9, makeLocation(50.4504, 30.5237, 0, 0x7FFFFFFF, 0)));
    EXPECT_EQ(begun + (canChartLiveRoutes() ? 2 : 1), getLogsBegun());
    prpl.discardEvents();
    wipeChatLiveTracks(account, chatIdOf(chatIds[0]));
}

// ...or until its logs are deleted with the chat: not into the file deleted, nor holding it open
TEST_F(LocationTest, LiveRouteLogOfDeletedChat)
{
    setLogMarkersEnabled(true);
    loginWithOneContact();
    tgl.update(makeUpdateMessageContent(chatIds[0], 7, makeLocation(50.4502, 30.5235, 0, 0x7FFFFFFF, 0)));
    unsigned begun = getLogsBegun();
    wipeChatTraces(account, chatIdOf(chatIds[0]), purpleUserName(0), PURPLE_CONV_TYPE_IM);
    tgl.update(makeUpdateMessageContent(chatIds[0], 9, makeLocation(50.4504, 30.5237, 0, 0x7FFFFFFF, 0)));
    EXPECT_EQ(begun + (canChartLiveRoutes() ? 1 : 0), getLogsBegun());
    prpl.discardEvents();
    wipeChatLiveTracks(account, chatIdOf(chatIds[0]));
}

// When its message was sent not known, as for a link in an old notice, all of the log is read: past a
// later log, and further back than a day
TEST_F(LocationTest, LiveRouteReadFromAllLogs)
{
    setLogMarkersEnabled(true);
    loginWithOneContact();
    const time_t now = time(nullptr);
    setLogContent("<html><body>(00:00:01) Hello<br/>\n", now - 3 * 24 * 3600);
    setOlderLogContent("<html><body>(00:00:01) <!--tdlib-route 7 50.440000,30.510000," +
                       std::to_string(now - 9 * 24 * 3600) + "--><br/>\n", now - 10 * 24 * 3600);
    PurpleTdClient *client = PurpleTdClient::findConnected(purple_account_get_username(account));
    ASSERT_NE(nullptr, client);
    client->loadLiveRoute(chatIdOf(chatIds[0]), messageIdOf(7));
    setLogContent("", 0);
    setOlderLogContent("", 0);
    EXPECT_EQ(std::vector<std::string>({"50.440000"}),
              getLatitudes(getLiveRoutePoints(getRouteName(account, chatIdOf(chatIds[0]), messageIdOf(7)))));
    wipeChatLiveTracks(account, chatIdOf(chatIds[0]));
}

// The way as logged before is read as the message is shown, and charted before what comes now
TEST_F(LocationTest, LiveRouteReadFromLog)
{
    setLogMarkersEnabled(true);
    loginWithOneContact();
    setLogContent("<html><body>(00:00:01) <!--tdlib-route 1 50.440000,30.510000,9000-->"
                  "<!--tdlib-route 2 1.000000,2.000000,9000--><br/>\n"
                  "(00:01:00) <!--tdlib-route 1 50.445000,30.515000,9500--><br/>\n", 5000);
    tgl.update(newMessageUpdate(makeMessage(messageId, userIds[0], chatIds[0], false, date,
                                            makeLocation(50.4501, 30.5234, 0, 0x7FFFFFFF, 0x7FFFFFFF))));
    tgl.verifyRequest(*makeMapRequest(50.4501, 30.5234, 15, chatIds[0]));
    tgl.reply(makeError(400, "No map"));
    prpl.discardEvents();
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
    setLogContent("", 0);
    const std::string route = getRouteName(account, chatIdOf(chatIds[0]), messageIdOf(messageId));
    EXPECT_EQ(canChartLiveRoutes() ? std::vector<std::string>({"50.440000", "50.445000", "50.450100"})
                                   : std::vector<std::string>(),
              getLatitudes(getLiveRoutePoints(route)));

    // Written whole for the desktop's program for GPS tracks
    std::string path;
    EXPECT_EQ(canChartLiveRoutes(), writeLiveTrack(account, chatIdOf(chatIds[0]), messageIdOf(messageId), path));
    gchar *data = nullptr;
    if (canChartLiveRoutes()) {
        ASSERT_TRUE(g_file_get_contents(path.c_str(), &data, nullptr, nullptr));
        EXPECT_NE(nullptr, strstr(data, "<trkpt lat=\"50.440000\" lon=\"30.510000\">"));
        EXPECT_NE(nullptr, strstr(data, "<trkpt lat=\"50.450100\" lon=\"30.523400\">"));
    }
    g_free(data);
    wipeChatLiveTracks(account, chatIdOf(chatIds[0]));
    EXPECT_FALSE(g_file_test(path.c_str(), G_FILE_TEST_EXISTS));
}

// A live location's way: its start as it comes, kept to where it went since when an older copy of the
// message is shown again; the minute between moves shown kept across that; gone with the message's
// traces, as its chat's are wiped
TEST_F(LocationTest, LiveRouteKept)
{
    loginWithOneContact();
    const std::string route = getRouteName(account, chatIdOf(chatIds[0]), messageIdOf(messageId));
    receive(makeLocation(50.4501, 30.5234, 0, 0x7FFFFFFF, 0x7FFFFFFF),
            "Live location: <a href=\"file://geo:50.450100,30.523400\">50.450100, 30.523400</a>",
            makeMapRequest(50.4501, 30.5234, 15, chatIds[0]));
    tgl.update(makeUpdateMessageContent(chatIds[0], messageId,
                                        makeLocation(50.4502, 30.5235, 0, 0x7FFFFFFF, 0x7FFFFFFF)));
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeMessage(messageId, userIds[0], chatIds[0], false, date,
                          makeLocation(50.4502, 30.5235, 0, 0x7FFFFFFF, 0x7FFFFFFF)));
    prpl.discardEvents();
    tgl.verifyNoRequests();
    if (!canChartLiveRoutes())
        return;

    // The message as it was first, from the chat's history
    tgl.update(newMessageUpdate(makeMessage(messageId, userIds[0], chatIds[0], false, date,
                                                         makeLocation(50.4501, 30.5234, 0, 0x7FFFFFFF,
                                                                      0x7FFFFFFF))));
    tgl.verifyRequest(*makeMapRequest(50.4501, 30.5234, 15, chatIds[0]));
    tgl.reply(makeError(400, "No map"));
    prpl.discardEvents();
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
    EXPECT_EQ(std::vector<std::string>({"50.450100", "50.450200"}), getLatitudes(getLiveRoutePoints(route)));

    // Not shown again within the minute, drawn again or not
    tgl.update(makeUpdateMessageContent(chatIds[0], messageId,
                                        makeLocation(50.4503, 30.5236, 0, 0x7FFFFFFF, 0x7FFFFFFF)));
    tgl.verifyNoRequests();
    prpl.verifyNoEvents();

    // Deleted, its way stays, as its lines in the log do, unless they are wiped
    tgl.update(makeUpdateDeleteMessages(chatIds[0], messageId, true, false));
    prpl.discardEvents();
    time_t end = 0;
    EXPECT_TRUE(getLiveRouteEnd(route, end));
    wipeChatLiveTracks(account, chatIdOf(chatIds[0]));
    EXPECT_FALSE(getLiveRouteEnd(route, end));
}

// A live location deleted, where such are wiped from the log, takes its way with it: its points in the
// log's own lines and in memory
TEST_F(LocationTest, LiveRouteWipedAsDeleted)
{
    purple_account_set_bool(account, "wipe-others-deleted", TRUE);
    loginWithOneContact();
    receive(makeLocation(50.4501, 30.5234, 0, 0x7FFFFFFF, 0x7FFFFFFF),
            "Live location: <a href=\"file://geo:50.450100,30.523400\">50.450100, 30.523400</a>",
            makeMapRequest(50.4501, 30.5234, 15, chatIds[0]));
    const std::string route = getRouteName(account, chatIdOf(chatIds[0]), messageIdOf(messageId));
    time_t            end   = 0;
    EXPECT_EQ(canChartLiveRoutes(), getLiveRouteEnd(route, end));

    gchar            *path   = g_build_filename(purple_user_dir(), "wiped-route.html", nullptr);
    const std::string notice = "<span style=\"font-size: smaller\">(11:39:12)</span><b> ";
    const std::string place  = "Live location: <a href=\"file://geo:50.450200,30.523500\">50.450200, 30.523500</a>";
    auto              points = [](int64_t id) {
        return makeLoggedRoute(messageIdOf(id), {{"50.450200", "30.523500", 1700000000}});
    };
    const std::string other   = notice + place + points(messageId + 1) + "</b><br>\n";
    const std::string content = notice + place + points(messageId) + "</b><br>\n" + other;
    ASSERT_TRUE(g_file_set_contents(path, content.data(), content.size(), nullptr));
    setLogFile(path);
    tgl.update(makeUpdateDeleteMessages(chatIds[0], messageId, true, false));
    prpl.discardEvents();
    EXPECT_FALSE(getLiveRouteEnd(route, end));
    gchar *data = nullptr;
    gsize  size = 0;
    ASSERT_TRUE(g_file_get_contents(path, &data, &size, nullptr));
    EXPECT_EQ(notice + std::string(place.size() + points(messageId).size(), ' ') + "</b><br>\n" + other,
              std::string(data, size));
    // Nothing of it is left to show in a tab filled from the log
    std::vector<object_ptr<message>> none;
    EXPECT_EQ(1u, pickLoggedLines(parseLoggedLines(std::string(data, size), 1700000000), none, false, true,
                                  MessageId(), 0).size());
    g_free(data);
    setLogFile("");
    remove(path);
    g_free(path);
}

// Media not downloaded unasked: no map is fetched, but the way is kept and charted
TEST_F(LocationTest, LiveRouteWithoutDownloads)
{
    purple_account_set_bool(account, "download-media", FALSE);
    loginWithOneContact();
    tgl.update(makeUpdateMessageContent(chatIds[0], 8, makeLocation(50.4502, 30.5235, 0, 0x7FFFFFFF, 0x7FFFFFFF)));
    tgl.verifyNoRequests();

    // One shown fetches no map either
    tgl.update(newMessageUpdate(makeMessage(messageId, userIds[0], chatIds[0], false, date,
                                            makeLocation(50.4501, 30.5234, 0, 0x7FFFFFFF, 0x7FFFFFFF))));
    prpl.verifyEvents(ServGotImEvent(
        connection, purpleUserName(0),
        "Live location: <a href=\"file://geo:50.450100,30.523400\">50.450100, 30.523400</a>", PURPLE_MESSAGE_RECV,
        date));
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
    tgl.verifyNoRequests();

    if (!canChartLiveRoutes())
        return;
    const std::string unshown = getRouteName(account, chatIdOf(chatIds[0]), messageIdOf(8));
    const std::string shown   = getRouteName(account, chatIdOf(chatIds[0]), messageIdOf(messageId));
    EXPECT_EQ(std::vector<std::string>({"50.450200"}), getLatitudes(getLiveRoutePoints(unshown)));
    EXPECT_FALSE(serveLiveRoute(unshown).empty());
    EXPECT_EQ(std::vector<std::string>({"50.450100"}), getLatitudes(getLiveRoutePoints(shown)));
    wipeChatLiveTracks(account, chatIdOf(chatIds[0]));
}

// Logging turned off, a route's points are logged no more: kept in memory, charted all the same
TEST_F(LocationTest, LiveRouteLoggingTurnedOff)
{
    setLogMarkersEnabled(true);
    loginWithOneContact();
    tgl.update(makeUpdateMessageContent(chatIds[0], 8, makeLocation(50.4502, 30.5235, 0, 0x7FFFFFFF, 0x7FFFFFFF)));
    setLoggingPreferred(false);
    tgl.update(makeUpdateMessageContent(chatIds[0], 8, makeLocation(50.4503, 30.5236, 0, 0x7FFFFFFF, 0)));
    // Nothing logged once logging is off, not even the point that waited for a line
    pluginInfo().close(connection);
    prpl.discardEvents();
    std::vector<std::string> logged = takeLoggedMessages();
    setLoggingPreferred(true);
    if (!canChartLiveRoutes())
        return;
    EXPECT_TRUE(logged.empty());
    const std::string route = getRouteName(account, chatIdOf(chatIds[0]), messageIdOf(8));
    EXPECT_EQ(std::vector<std::string>({"50.450200", "50.450300"}), getLatitudes(getLiveRoutePoints(route)));
    EXPECT_FALSE(serveLiveRoute(route).empty());
    wipeChatLiveTracks(account, chatIdOf(chatIds[0]));
}

// In a conversation not logged, a live location's way is kept in memory only, as the rest of the
// conversation is: charted all the same, logged nowhere, gone with the plugin
TEST_F(LocationTest, LiveRouteNotLogged)
{
    setLogMarkersEnabled(true);
    setLoggingPreferred(false);
    loginWithOneContact();
    const std::string route = getRouteName(account, chatIdOf(chatIds[0]), messageIdOf(9));
    tgl.update(makeUpdateMessageContent(chatIds[0], 9, makeLocation(50.4502, 30.5235, 0, 0x7FFFFFFF, 0)));
    EXPECT_TRUE(takeLoggedMessages().empty());
    time_t end = 0;
    EXPECT_EQ(canChartLiveRoutes(), getLiveRouteEnd(route, end));
    wipeChatLiveTracks(account, chatIdOf(chatIds[0]));
    EXPECT_FALSE(getLiveRouteEnd(route, end));
    setLoggingPreferred(true);
}

// Logging turned on in the middle of a live location's way: what was kept in memory before is
// charted with what is logged since, in the order it came; only the points since are logged
TEST_F(LocationTest, LiveRouteLoggingTurnedOn)
{
    setLogMarkersEnabled(true);
    setLoggingPreferred(false);
    loginWithOneContact();
    const std::string route = getRouteName(account, chatIdOf(chatIds[0]), messageIdOf(11));
    tgl.update(makeUpdateMessageContent(chatIds[0], 11, makeLocation(50.4501, 30.5234, 0, 0x7FFFFFFF, 0x7FFFFFFF)));
    setLoggingPreferred(true);
    tgl.update(makeUpdateMessageContent(chatIds[0], 11, makeLocation(50.4502, 30.5235, 0, 0x7FFFFFFF, 0)));
    if (!canChartLiveRoutes())
        return;
    EXPECT_EQ(std::vector<std::string>({"50.450200"}), getLatitudes(getLoggedPoints(takeLoggedMessages(), 11)));
    EXPECT_EQ(std::vector<std::string>({"50.450100", "50.450200"}), getLatitudes(getLiveRoutePoints(route)));
    ASSERT_FALSE(serveLiveRoute(route).empty());
    wipeChatLiveTracks(account, chatIdOf(chatIds[0]));
}

// The account removed, its routes' addresses are let go, even with its logs kept: an account added
// again under the same name begins them anew
TEST_F(LocationTest, LiveRouteForgottenWithAccount)
{
    loginWithOneContact();
    const std::string route = getRouteName(account, chatIdOf(chatIds[0]), messageIdOf(8));
    tgl.update(makeUpdateMessageContent(chatIds[0], 8, makeLocation(50.4502, 30.5235, 0, 0x7FFFFFFF, 0x7FFFFFFF)));
    if (!canChartLiveRoutes())
        return;
    std::string url = serveLiveRoute(route);
    ASSERT_FALSE(url.empty());
    EXPECT_EQ(url, serveLiveRoute(route));

    // Connected once the program is running
    while (g_main_context_iteration(nullptr, FALSE)) {}
    emitAccountRemoved(account);
    takeRequestCheckBoxes();
    takeLastNotifyMessage();
    prpl.discardEvents();
    time_t end = 0;
    EXPECT_FALSE(getLiveRouteEnd(route, end));
    std::string again = serveLiveRoute(route);
    EXPECT_FALSE(again.empty());
    EXPECT_NE(url, again);
    wipeChatLiveTracks(account, chatIdOf(chatIds[0]));
}
