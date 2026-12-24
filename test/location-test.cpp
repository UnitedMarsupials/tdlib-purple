#include "fixture.h"
#include "libpurple-mock.h"
#include "buildopt.h"
#include "config.h"
#include "receiving.h"
#include "client-utils.h"
#include "gpx-track.h"
#include "live-route.h"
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
    const std::string track = std::string(purple_user_dir()) + "/" + config::configSubdir + "/+" + selfPhoneNumber +
                              "/live-locations/" + std::to_string(chatIds[0]) + "-" + std::to_string(messageId) +
                              ".gpx";
    // Charted through a link of the plugin's own, where Pidgin takes them; the desktop here has no
    // program for GPS tracks, whatever the one the tests run on has
    setMessageLinksEnabled(true);
    overrideGpxProgramName("");
    // Built without libsoup, no route is kept, nor linked to: the moves are told by their coordinates
    const bool        charted = canChartLiveRoutes();
    const std::string route   = !charted ? std::string() :
                                " (<a href=\"tdlib://%2B" + selfPhoneNumber + "/" + std::to_string(chatIds[0]) + "/" +
                                std::to_string(messageId) + "/route\">route</a>)";
    remove(track.c_str());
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
        ": <a href=\"file://geo:50.450200,30.523500\">50.450200, 30.523500</a>" + route,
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
        (charted ? route.substr(0, route.size() - 1) + ", <a href=\"file://" + makeFileUri(track) +
                   "\">in GpsPrune</a>)"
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
    if (!charted) {
        EXPECT_FALSE(g_file_test(track.c_str(), G_FILE_TEST_EXISTS));
        return;
    }
    // The move let be within the minute is in it too
    gchar *data = nullptr;
    ASSERT_TRUE(g_file_get_contents(track.c_str(), &data, nullptr, nullptr));
    std::string gpx = data;
    g_free(data);
    std::vector<std::string> points;
    for (size_t pos = gpx.find("<trkpt lat=\""); pos != std::string::npos; pos = gpx.find("<trkpt lat=\"", pos + 1))
        points.push_back(gpx.substr(pos + 12, gpx.find('"', pos + 12) - pos - 12));
    EXPECT_EQ(std::vector<std::string>({"50.450100", "50.450200", "50.450400", "50.450300"}), points);
    EXPECT_NE(std::string::npos, gpx.find("</trkseg></trk>\n</gpx>\n"));
    remove(track.c_str());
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
        "<img id=\"" + std::to_string(getLastImgstoreId()) + "\">\nLocation: <a href=\"file://geo:50.450100,30.523400\">50.450100, 30.523400</a>",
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

// Each point is added, one at the same place as the last too, as a way come back where it was
TEST(GpxTrack, Append)
{
    gchar      *dir  = g_build_filename(g_get_tmp_dir(), "gpx-track-test-XXXXXX", nullptr);
    ASSERT_NE(nullptr, g_mkdtemp(dir));
    std::string path = std::string(dir) + "/new/walk.gpx";
    ASSERT_TRUE(appendTrackPoint(path, 50.45, 30.52, 1000));
    ASSERT_TRUE(appendTrackPoint(path, 50.45, 30.52, 1060));
    ASSERT_TRUE(appendTrackPoint(path, 50.46, 30.53, 1120));
    gchar *data = nullptr;
    ASSERT_TRUE(g_file_get_contents(path.c_str(), &data, nullptr, nullptr));
    std::string gpx = data;
    g_free(data);
    EXPECT_EQ("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
              "<gpx version=\"1.1\" creator=\"tdlib-purple\" xmlns=\"http://www.topografix.com/GPX/1/1\">\n"
              "<trk><trkseg>\n"
              "<trkpt lat=\"50.450000\" lon=\"30.520000\"><time>1970-01-01T00:16:40Z</time></trkpt>\n"
              "<trkpt lat=\"50.450000\" lon=\"30.520000\"><time>1970-01-01T00:17:40Z</time></trkpt>\n"
              "<trkpt lat=\"50.460000\" lon=\"30.530000\"><time>1970-01-01T00:18:40Z</time></trkpt>\n"
              "</trkseg></trk>\n</gpx>\n", gpx);
    remove(path.c_str());
    rmdir((std::string(dir) + "/new").c_str());
    rmdir(dir);
    g_free(dir);
}

// A track there that is not one of ours, or cannot be read, keeps its points: nothing is written
// over it
TEST(GpxTrack, NotOurs)
{
    gchar *dir = g_build_filename(g_get_tmp_dir(), "gpx-track-test-XXXXXX", nullptr);
    ASSERT_NE(nullptr, g_mkdtemp(dir));
    std::string path  = std::string(dir) + "/walk.gpx";
    const char  other[] = "<gpx><trk><trkseg><trkpt lat=\"1\" lon=\"2\"/></trkseg></trk></gpx>";
    ASSERT_TRUE(g_file_set_contents(path.c_str(), other, -1, nullptr));
    EXPECT_FALSE(appendTrackPoint(path, 50.45, 30.52, 1000));
    gchar *data = nullptr;
    ASSERT_TRUE(g_file_get_contents(path.c_str(), &data, nullptr, nullptr));
    EXPECT_STREQ(other, data);
    g_free(data);
    remove(path.c_str());
    rmdir(dir);
    g_free(dir);
}

// A move of a live location not shown since the account connected is kept in its way all the same,
// which outlives what the conversation shows
TEST_F(LocationTest, MoveOfUnshownMessage)
{
    loginWithOneContact();
    const std::string track = std::string(purple_user_dir()) + "/" + config::configSubdir + "/+" + selfPhoneNumber +
                              "/live-locations/" + std::to_string(chatIds[0]) + "-7.gpx";
    remove(track.c_str());
    tgl.update(makeUpdateMessageContent(chatIds[0], 7, makeLocation(50.4502, 30.5235, 0, 0x7FFFFFFF, 0x7FFFFFFF)));
    tgl.verifyNoRequests();
    prpl.verifyNoEvents();
    EXPECT_EQ(canChartLiveRoutes(), g_file_test(track.c_str(), G_FILE_TEST_EXISTS) != FALSE);
    remove(track.c_str());
}

// A live location's way: its start as it comes, kept to where it went since when an older copy of the
// message is shown again; the minute between moves shown kept across that; gone with the message
TEST_F(LocationTest, LiveRouteKept)
{
    loginWithOneContact();
    const std::string track = std::string(purple_user_dir()) + "/" + config::configSubdir + "/+" + selfPhoneNumber +
                              "/live-locations/" + std::to_string(chatIds[0]) + "-" + std::to_string(messageId) +
                              ".gpx";
    remove(track.c_str());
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
    time_t last = 0;
    ASSERT_TRUE(getLastTrackPointTime(track, last));

    // The message as it was first, from the chat's history
    tgl.update(newMessageUpdate(makeMessage(messageId, userIds[0], chatIds[0], false, date,
                                                         makeLocation(50.4501, 30.5234, 0, 0x7FFFFFFF,
                                                                      0x7FFFFFFF))));
    tgl.verifyRequest(*makeMapRequest(50.4501, 30.5234, 15, chatIds[0]));
    tgl.reply(makeError(400, "No map"));
    prpl.discardEvents();
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
    time_t still = 0;
    ASSERT_TRUE(getLastTrackPointTime(track, still));
    EXPECT_EQ(last, still);
    gchar *data = nullptr;
    ASSERT_TRUE(g_file_get_contents(track.c_str(), &data, nullptr, nullptr));
    std::string gpx = data;
    g_free(data);
    EXPECT_EQ(gpx.rfind("50.450200"), gpx.rfind("<trkpt lat=\"") + 12);

    // Not shown again within the minute, drawn again or not
    tgl.update(makeUpdateMessageContent(chatIds[0], messageId,
                                        makeLocation(50.4503, 30.5236, 0, 0x7FFFFFFF, 0x7FFFFFFF)));
    tgl.verifyNoRequests();
    prpl.verifyNoEvents();

    // Deleted, its way stays, as its lines in the log do, unless they are wiped
    tgl.update(makeUpdateDeleteMessages(chatIds[0], messageId, true, false));
    prpl.discardEvents();
    EXPECT_TRUE(g_file_test(track.c_str(), G_FILE_TEST_EXISTS));
    wipeChatLiveTracks(account, ChatId::fromString(std::to_string(chatIds[0]).c_str()));
    EXPECT_FALSE(g_file_test(track.c_str(), G_FILE_TEST_EXISTS));
}

// A live location deleted, where such are wiped from the log, takes its way with it
TEST_F(LocationTest, LiveRouteWipedAsDeleted)
{
    purple_account_set_bool(account, "wipe-others-deleted", TRUE);
    loginWithOneContact();
    const std::string track = std::string(purple_user_dir()) + "/" + config::configSubdir + "/+" + selfPhoneNumber +
                              "/live-locations/" + std::to_string(chatIds[0]) + "-" + std::to_string(messageId) +
                              ".gpx";
    receive(makeLocation(50.4501, 30.5234, 0, 0x7FFFFFFF, 0x7FFFFFFF),
            "Live location: <a href=\"file://geo:50.450100,30.523400\">50.450100, 30.523400</a>",
            makeMapRequest(50.4501, 30.5234, 15, chatIds[0]));
    EXPECT_EQ(canChartLiveRoutes(), bool(g_file_test(track.c_str(), G_FILE_TEST_EXISTS)));
    tgl.update(makeUpdateDeleteMessages(chatIds[0], messageId, true, false));
    prpl.discardEvents();
    EXPECT_FALSE(g_file_test(track.c_str(), G_FILE_TEST_EXISTS));
}

// Media not downloaded unasked: no map is fetched, but the way is kept as the conversation is, logged
// here, in its file, and charted
TEST_F(LocationTest, LiveRouteWithoutDownloads)
{
    purple_account_set_bool(account, "download-media", FALSE);
    loginWithOneContact();
    const std::string track = std::string(purple_user_dir()) + "/" + config::configSubdir + "/+" + selfPhoneNumber +
                              "/live-locations/" + std::to_string(chatIds[0]) + "-8.gpx";
    remove(track.c_str());
    tgl.update(makeUpdateMessageContent(chatIds[0], 8, makeLocation(50.4502, 30.5235, 0, 0x7FFFFFFF, 0x7FFFFFFF)));
    tgl.verifyNoRequests();

    // One shown fetches no map either
    const std::string shownTrack = std::string(purple_user_dir()) + "/" + config::configSubdir + "/+" +
                                   selfPhoneNumber + "/live-locations/" + std::to_string(chatIds[0]) + "-" +
                                   std::to_string(messageId) + ".gpx";
    remove(shownTrack.c_str());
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
    gchar *data = nullptr;
    ASSERT_TRUE(g_file_get_contents(track.c_str(), &data, nullptr, nullptr));
    std::string gpx = data;
    g_free(data);
    EXPECT_NE(std::string::npos, gpx.find("<trkpt lat=\"50.450200\" lon=\"30.523500\">"));
    EXPECT_FALSE(serveLiveRoute(track).empty());
    ASSERT_TRUE(g_file_get_contents(shownTrack.c_str(), &data, nullptr, nullptr));
    gpx = data;
    g_free(data);
    EXPECT_NE(std::string::npos, gpx.find("<trkpt lat=\"50.450100\" lon=\"30.523400\">"));
    wipeChatLiveTracks(account, ChatId::fromString(std::to_string(chatIds[0]).c_str()));
}

// Logging turned off, a route whose file is there from before is written to no more: its new points
// are kept in memory, charted all the same
TEST_F(LocationTest, LiveRouteLoggingTurnedOff)
{
    loginWithOneContact();
    const std::string track = std::string(purple_user_dir()) + "/" + config::configSubdir + "/+" + selfPhoneNumber +
                              "/live-locations/" + std::to_string(chatIds[0]) + "-8.gpx";
    remove(track.c_str());
    tgl.update(makeUpdateMessageContent(chatIds[0], 8, makeLocation(50.4502, 30.5235, 0, 0x7FFFFFFF, 0x7FFFFFFF)));
    if (!canChartLiveRoutes())
        return;
    gchar *before = nullptr;
    ASSERT_TRUE(g_file_get_contents(track.c_str(), &before, nullptr, nullptr));
    setLoggingPreferred(false);
    tgl.update(makeUpdateMessageContent(chatIds[0], 8, makeLocation(50.4503, 30.5236, 0, 0x7FFFFFFF, 0x7FFFFFFF)));
    gchar *after = nullptr;
    ASSERT_TRUE(g_file_get_contents(track.c_str(), &after, nullptr, nullptr));
    EXPECT_STREQ(before, after);
    g_free(before);
    g_free(after);
    std::string url = serveLiveRoute(track);
    ASSERT_FALSE(url.empty());
    setLoggingPreferred(true);
    wipeChatLiveTracks(account, ChatId::fromString(std::to_string(chatIds[0]).c_str()));
}

// In a conversation not logged, a live location's way is kept in memory only, as the rest of the
// conversation is: charted all the same, written nowhere, gone with the plugin
TEST_F(LocationTest, LiveRouteNotLogged)
{
    setLoggingPreferred(false);
    loginWithOneContact();
    const std::string track = std::string(purple_user_dir()) + "/" + config::configSubdir + "/+" + selfPhoneNumber +
                              "/live-locations/" + std::to_string(chatIds[0]) + "-9.gpx";
    remove(track.c_str());
    tgl.update(makeUpdateMessageContent(chatIds[0], 9, makeLocation(50.4502, 30.5235, 0, 0x7FFFFFFF, 0x7FFFFFFF)));
    EXPECT_FALSE(g_file_test(track.c_str(), G_FILE_TEST_EXISTS));
    time_t end = 0;
    EXPECT_EQ(canChartLiveRoutes(), getLiveRouteEnd(track, end));
    wipeChatLiveTracks(account, ChatId::fromString(std::to_string(chatIds[0]).c_str()));
    EXPECT_FALSE(getLiveRouteEnd(track, end));
    setLoggingPreferred(true);
}

// Logging turned on in the middle of a live location's way: what was kept in memory before is
// charted with what is written to its file since, in the order it came
TEST_F(LocationTest, LiveRouteLoggingTurnedOn)
{
    setLoggingPreferred(false);
    loginWithOneContact();
    const std::string track = std::string(purple_user_dir()) + "/" + config::configSubdir + "/+" + selfPhoneNumber +
                              "/live-locations/" + std::to_string(chatIds[0]) + "-11.gpx";
    remove(track.c_str());
    tgl.update(makeUpdateMessageContent(chatIds[0], 11, makeLocation(50.4501, 30.5234, 0, 0x7FFFFFFF, 0x7FFFFFFF)));
    EXPECT_FALSE(g_file_test(track.c_str(), G_FILE_TEST_EXISTS));
    setLoggingPreferred(true);
    tgl.update(makeUpdateMessageContent(chatIds[0], 11, makeLocation(50.4502, 30.5235, 0, 0x7FFFFFFF, 0x7FFFFFFF)));
    if (!canChartLiveRoutes())
        return;
    EXPECT_TRUE(g_file_test(track.c_str(), G_FILE_TEST_EXISTS));
    std::string url = serveLiveRoute(track);
    ASSERT_FALSE(url.empty());
    wipeChatLiveTracks(account, ChatId::fromString(std::to_string(chatIds[0]).c_str()));
}

// The account removed, its routes' addresses are let go, even with its logs kept: an account added
// again under the same name begins them anew
TEST_F(LocationTest, LiveRouteForgottenWithAccount)
{
    loginWithOneContact();
    const std::string track = std::string(purple_user_dir()) + "/" + config::configSubdir + "/+" + selfPhoneNumber +
                              "/live-locations/" + std::to_string(chatIds[0]) + "-8.gpx";
    remove(track.c_str());
    tgl.update(makeUpdateMessageContent(chatIds[0], 8, makeLocation(50.4502, 30.5235, 0, 0x7FFFFFFF, 0x7FFFFFFF)));
    if (!canChartLiveRoutes())
        return;
    std::string url = serveLiveRoute(track);
    ASSERT_FALSE(url.empty());
    EXPECT_EQ(url, serveLiveRoute(track));

    // Connected once the program is running
    while (g_main_context_iteration(nullptr, FALSE)) {}
    emitAccountRemoved(account);
    takeRequestCheckBoxes();
    takeLastNotifyMessage();
    prpl.discardEvents();
    EXPECT_TRUE(g_file_test(track.c_str(), G_FILE_TEST_EXISTS));
    std::string again = serveLiveRoute(track);
    EXPECT_FALSE(again.empty());
    EXPECT_NE(url, again);
    wipeChatLiveTracks(account, ChatId::fromString(std::to_string(chatIds[0]).c_str()));
}
