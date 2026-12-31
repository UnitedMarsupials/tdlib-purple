#include "fixture.h"
#include "libpurple-mock.h"
#include "tdlib-purple.h"
#include "client-utils.h"
#include "buildopt.h"
#include "rich-message.h"
#include "td-client.h"
#include "file-opener.h"
#include "config.h"
#include "receiving.h"
#include "download-check.h"
#include "thumbnail.h"
#include <glib/gstdio.h>
#include <algorithm>
#include <memory>
#if defined(HAVE_EXTATTR_SET_FILE)
#include <sys/types.h>
#include <sys/extattr.h>
#elif defined(HAVE_SETXATTR)
#include <sys/xattr.h>
#endif

// Files linked to by their messages, which the plugin fetches and opens when clicked, as it does
// where the front-end lets it handle a scheme of its own: in Pidgin
class MessageLinkTest: public CommTest {
protected:
    const int64_t messageId = 1;
    const int32_t date      = 10001;
    const int32_t fileId    = 1234;

    void SetUp() override
    {
        CommTest::SetUp();
        setMessageLinksEnabled(true);
        setFilesTakenForThere(true);
    }
    void TearDown() override
    {
        setMessageLinksEnabled(false);
        setFilesTakenForThere(false);
        CommTest::TearDown();
        // After this one's, as the buddy list is checked empty then
        if (otherAccount)
            purple_account_destroy(otherAccount);
        otherAccount = nullptr;
    }
    // Another account, of another protocol, which the test case makes
    PurpleAccount *otherAccount = nullptr;

    object_ptr<message> makeDocumentMessage(int32_t size, const std::string &path, bool downloaded);
    std::string         link() { return "tdlib://%2B" + selfPhoneNumber + "/" + std::to_string(chatIds[0]) +
                                        "/" + std::to_string(messageId); }
    object_ptr<file>    makeFile(int32_t size, const std::string &path, bool downloaded);
};

object_ptr<file> MessageLinkTest::makeFile(int32_t size, const std::string &path, bool downloaded)
{
    return ::makeFile(fileId, size, downloaded ? path : "");
}

object_ptr<message> MessageLinkTest::makeDocumentMessage(int32_t size, const std::string &path, bool downloaded)
{
    return makeMessage(
        messageId, userIds[0], chatIds[0], false, date,
        makeMessageDocument("video.mp4", "video/mp4", makeFile(size, path, downloaded), "caption")
    );
}

TEST_F(MessageLinkTest, ShownAtOnce)
{
    loginWithOneContact();

    // Fetched in the background, but nothing waits for it
    tgl.update(make_object<updateNewMessage>(makeDocumentMessage(10000, "", false)));
    tgl.verifyRequests({
        make_object<viewMessages>(chatIds[0], std::vector<int64_t>(1, messageId), nullptr, true),
        make_object<downloadFile>(fileId, 1, 0, 0, false)
    });
    prpl.verifyEvents(ServGotImEvent(
        connection, purpleUserName(0),
        "<a href=\"" + link() + "\">video.mp4 [video/mp4]</a>\ncaption",
        PURPLE_MESSAGE_RECV, date
    ));
}

TEST_F(MessageLinkTest, AboveLimit)
{
    purple_account_set_string(account, "media-size-threshold", "0.5");
    loginWithOneContact();

    // Fetched only when clicked; nobody is asked beforehand
    tgl.update(make_object<updateNewMessage>(makeDocumentMessage(655360, "", false)));
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
    prpl.verifyEvents(ServGotImEvent(
        connection, purpleUserName(0),
        "<a href=\"" + link() + "\">video.mp4 [video/mp4]</a>\ncaption",
        PURPLE_MESSAGE_RECV, date
    ));
}

TEST_F(MessageLinkTest, OpenDownloaded)
{
    loginWithOneContact();
    tgl.update(make_object<updateNewMessage>(makeDocumentMessage(10000, "/path/video.mp4", true)));
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
    prpl.verifyEvents(ServGotImEvent(
        connection, purpleUserName(0),
        "<a href=\"" + link() + "\">video.mp4 [video/mp4]</a>\ncaption",
        PURPLE_MESSAGE_RECV, date
    ));

    tgprpl_open_message_link(link().c_str());
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeDocumentMessage(10000, "/path/video.mp4", true));
    prpl.verifyEvents(NotifyUriEvent("file:///path/video.mp4"));

    // Clicked again while the player is still starting
    tgprpl_open_message_link(link().c_str());
    tgl.verifyNoRequests();
    prpl.verifyNoEvents();
}

// An animated sticker's own file, gzipped Lottie, is nothing a desktop program opens: its picture is
// opened instead, as Telegram's thumbnail of it
TEST_F(MessageLinkTest, OpenAnimatedSticker)
{
    loginWithOneContact();
    auto makeStickerMessage = [&]() {
        auto stickerObject = makeSticker(512, 512, "", ::makeFile(fileId, 10000, "/path/sticker.tgs"),
                                         makeThumbnail(make_object<thumbnailFormatWebp>(), 128, 128,
                                                       ::makeFile(fileId + 1, 1000, "/path/thumb.webp")));
        stickerObject->format_ = make_object<stickerFormatTgs>();
        return makeMessage(messageId, userIds[0], chatIds[0], false, date, makeMessageSticker(std::move(stickerObject)));
    };

    tgprpl_open_message_link(link().c_str());
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeStickerMessage());
    prpl.verifyEvents(NotifyUriEvent("file:///path/thumb.webp"));

    // Dragged, it is its picture too, a picture to drop
    PurpleTdClient *client = PurpleTdClient::findConnected(("+" + selfPhoneNumber).c_str());
    ASSERT_NE(nullptr, client);
    std::string path;
    bool        picture = false;
    client->dragMessageFile(ChatId::fromString(std::to_string(chatIds[0]).c_str()), MessageId::fromString("1"),
                            std::string(), [&](const std::string &found, bool isPicture) {
                                path    = found;
                                picture = isPicture;
                            });
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeStickerMessage());
    EXPECT_EQ("/path/thumb.webp", path);
    EXPECT_TRUE(picture);
}

// An animated sticker whose picture cannot be had, while its own file is here: that is dragged
TEST_F(MessageLinkTest, DragAnimatedStickerWithoutPicture)
{
    loginWithOneContact();
    auto stickerObject = makeSticker(512, 512, "", ::makeFile(fileId, 10000, "/path/sticker.tgs"),
                                     makeThumbnail(make_object<thumbnailFormatWebp>(), 128, 128,
                                                   ::makeFile(fileId + 1, 1000)));
    stickerObject->format_ = make_object<stickerFormatTgs>();

    PurpleTdClient *client = PurpleTdClient::findConnected(("+" + selfPhoneNumber).c_str());
    ASSERT_NE(nullptr, client);
    std::string path;
    bool        picture = true;
    client->dragMessageFile(ChatId::fromString(std::to_string(chatIds[0]).c_str()), MessageId::fromString("1"),
                            std::string(), [&](const std::string &found, bool isPicture) {
                                path    = found;
                                picture = isPicture;
                            });
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeMessage(messageId, userIds[0], chatIds[0], false, date, makeMessageSticker(std::move(stickerObject))));
    tgl.verifyRequest(downloadFile(fileId + 1, 32, 0, 0, true));
    prpl.discardEvents();
    tgl.reply(makeError(400, "FILE_REFERENCE_EXPIRED"));
    EXPECT_EQ("/path/sticker.tgs", path);
    EXPECT_FALSE(picture);
}

// The sticker's own file, opened where its picture cannot be had, is checked against its own size,
// not its picture's: nothing is said of it, and it is opened at the first click
TEST_F(MessageLinkTest, OpenAnimatedStickerWithoutPicture)
{
    loginWithOneContact();
    // Removed however the test ends
    std::unique_ptr<gchar, void (*)(gchar *)> dir(g_dir_make_tmp("sticker-original-XXXXXX", nullptr),
                                                  [](gchar *path) {
                                                      g_unlink((std::string(path) + "/sticker.tgs").c_str());
                                                      g_rmdir(path);
                                                      g_free(path);
                                                  });
    ASSERT_NE(nullptr, dir);
    std::string original = std::string(dir.get()) + "/sticker.tgs";
    ASSERT_TRUE(g_file_set_contents(original.c_str(), std::string(10000, 'x').c_str(), 10000, nullptr));
    auto stickerObject = makeSticker(512, 512, "", ::makeFile(fileId, 10000, original),
                                     makeThumbnail(make_object<thumbnailFormatWebp>(), 128, 128,
                                                   ::makeFile(fileId + 1, 1000)));
    stickerObject->format_ = make_object<stickerFormatTgs>();

    tgprpl_open_message_link(link().c_str());
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeMessage(messageId, userIds[0], chatIds[0], false, date, makeMessageSticker(std::move(stickerObject))));
    tgl.verifyRequest(downloadFile(fileId + 1, 32, 0, 0, true));
    prpl.discardEvents();
    tgl.reply(makeError(400, "FILE_REFERENCE_EXPIRED"));
    prpl.verifyEvents(NotifyUriEvent("file://" + original));
}

// An animated sticker of which neither the picture nor its own file is here: its own file is
// downloaded where the picture cannot be, for a drop to have something
TEST_F(MessageLinkTest, DragAnimatedStickerDownloadedWithoutPicture)
{
    loginWithOneContact();
    auto stickerObject = makeSticker(512, 512, "", ::makeFile(fileId, 10000),
                                     makeThumbnail(make_object<thumbnailFormatWebp>(), 128, 128,
                                                   ::makeFile(fileId + 1, 1000)));
    stickerObject->format_ = make_object<stickerFormatTgs>();

    PurpleTdClient *client = PurpleTdClient::findConnected(("+" + selfPhoneNumber).c_str());
    ASSERT_NE(nullptr, client);
    std::string path;
    bool        picture = true;
    int         found   = 0;
    client->dragMessageFile(ChatId::fromString(std::to_string(chatIds[0]).c_str()), MessageId::fromString("1"),
                            std::string(), [&](const std::string &filePath, bool isPicture) {
                                path    = filePath;
                                picture = isPicture;
                                found++;
                            });
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeMessage(messageId, userIds[0], chatIds[0], false, date, makeMessageSticker(std::move(stickerObject))));
    tgl.verifyRequest(downloadFile(fileId + 1, 32, 0, 0, true));
    prpl.discardEvents();
    tgl.reply(makeError(400, "FILE_REFERENCE_EXPIRED"));
    tgl.verifyRequest(downloadFile(fileId, 32, 0, 0, true));
    EXPECT_EQ(0, found);
    tgl.reply(::makeFile(fileId, 10000, "/path/sticker.tgs"));
    EXPECT_EQ("/path/sticker.tgs", path);
    EXPECT_FALSE(picture);
    EXPECT_EQ(1, found);
}

namespace {

using Said = std::vector<std::string>;

// What would be said next to the link, in order; "gone" as it is taken off. Its record is shared, as
// an opener that never ends would hold it past the test.
class RecordedProgress: public LinkProgress {
public:
    explicit RecordedProgress(const std::shared_ptr<Said> &said) : m_said(said) {}
    ~RecordedProgress() override { m_said->push_back("gone"); }
    void say(const std::string &text) override { m_said->push_back(text); }
    void finish(const std::string &text) override { m_said->push_back("finished: " + text); }

private:
    std::shared_ptr<Said> m_said;
};

// Until the opener has ended and been told of, or 5 seconds
void waitForOpener()
{
    unsigned ended = getOpenersEnded();
    for (int i = 0; (i < 500) && (getOpenersEnded() == ended); i++) {
        g_main_context_iteration(nullptr, FALSE);
        g_usleep(10000);
    }
    EXPECT_NE(ended, getOpenersEnded());
}

} // namespace

// The desktop's opener failing, as xdg-open does with nothing to open the file with, is told where
// the link was clicked, with what it said; another click tries again
TEST_F(MessageLinkTest, OpenerFailed)
{
    loginWithOneContact();
    tgl.update(make_object<updateNewMessage>(makeDocumentMessage(10000, "/path/video.mp4", true)));
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
    prpl.discardEvents();

    setFileOpener(TEST_SOURCE_DIR "/failing-opener.sh");
    for (int click = 0; click < 2; click++) {
        tgprpl_open_message_link(link().c_str());
        tgl.verifyRequest(getMessage(chatIds[0], messageId));
        tgl.reply(makeDocumentMessage(10000, "/path/video.mp4", true));
        prpl.verifyNoEvents();
        waitForOpener();
        prpl.verifyEvents(ConversationWriteEvent(
            purpleUserName(0), purpleUserName(0),
            "Could not open video.mp4 [video/mp4]: " TEST_SOURCE_DIR "/failing-opener.sh failed with exit code 3: "
            "xdg-open: no method available for opening 'file:///path/video.mp4'",
            PURPLE_MESSAGE_SYSTEM, 0
        ));
    }

    // One that succeeds says nothing
    setFileOpener("true");
    tgprpl_open_message_link(link().c_str());
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeDocumentMessage(10000, "/path/video.mp4", true));
    waitForOpener();
    prpl.verifyNoEvents();
    setFileOpener("");
}

// What becomes of a file whose link was clicked is said next to it, rather than on a line of its own
TEST_F(MessageLinkTest, ProgressSaid)
{
    purple_account_set_string(account, "media-size-threshold", "0.5");
    loginWithOneContact();
    tgl.update(makeUpdateNewMessage(makeDocumentMessage(655360, "", false)));
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
    prpl.discardEvents();

    auto said      = std::make_shared<Said>();
    auto saidAgain = std::make_shared<Said>();
    auto click     = [this](const std::shared_ptr<Said> &where) {
        tgprpl_open_message_link(link().c_str(), std::make_shared<RecordedProgress>(where));
    };

    // Not downloaded for a reason, which is told as before
    click(said);
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    EXPECT_EQ(Said(), *said);
    tgl.reply(makeDocumentMessage(655360, "", false));
    tgl.verifyRequest(downloadFile(fileId, 32, 0, 0, true));
    EXPECT_EQ(Said({"Downloading…"}), *said);
    prpl.verifyNoEvents();
    tgl.reply(makeError(400, "FILE_REFERENCE_EXPIRED"));
    EXPECT_EQ(Said({"Downloading…", "gone"}), *said);
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), purpleUserName(0),
        "Could not open video.mp4 [video/mp4]: code 400 (FILE_REFERENCE_EXPIRED)", PURPLE_MESSAGE_SYSTEM, 0
    ));

    // Downloaded, and opened; clicked again meanwhile, nothing more is said
    setFileOpener("true");
    said->clear();
    click(said);
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeDocumentMessage(655360, "", false));
    tgl.verifyRequest(downloadFile(fileId, 32, 0, 0, true));
    click(saidAgain);
    tgl.verifyNoRequests();
    EXPECT_EQ(Said({"gone"}), *saidAgain);
    tgl.reply(makeFile(655360, "/path/video.mp4", true));
    EXPECT_EQ(Said({"Downloading…", "Launching the viewer…"}), *said);
    waitForOpener();
    EXPECT_EQ(Said({"Downloading…", "Launching the viewer…", "finished: Handed to the viewer", "gone"}), *said);
    prpl.verifyNoEvents();
    setFileOpener("");
}

// Here already, it is not said to be downloading; and one the opener fails to open is not said to
// be handed to a viewer
TEST_F(MessageLinkTest, ProgressOpenerFailed)
{
    loginWithOneContact();
    tgl.update(makeUpdateNewMessage(makeDocumentMessage(10000, "/path/video.mp4", true)));
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
    prpl.discardEvents();

    auto said = std::make_shared<Said>();
    setFileOpener(TEST_SOURCE_DIR "/failing-opener.sh");
    tgprpl_open_message_link(link().c_str(), std::make_shared<RecordedProgress>(said));
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeDocumentMessage(10000, "/path/video.mp4", true));
    waitForOpener();
    EXPECT_EQ(Said({"Launching the viewer…", "gone"}), *said);
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), purpleUserName(0),
        "Could not open video.mp4 [video/mp4]: " TEST_SOURCE_DIR "/failing-opener.sh failed with exit code 3: "
        "xdg-open: no method available for opening 'file:///path/video.mp4'",
        PURPLE_MESSAGE_SYSTEM, 0
    ));
    setFileOpener("");
}

TEST_F(MessageLinkTest, OpenNotDownloaded)
{
    purple_account_set_string(account, "media-size-threshold", "0.5");
    loginWithOneContact();
    tgl.update(make_object<updateNewMessage>(makeDocumentMessage(655360, "", false)));
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
    prpl.verifyEvents(ServGotImEvent(
        connection, purpleUserName(0),
        "<a href=\"" + link() + "\">video.mp4 [video/mp4]</a>\ncaption",
        PURPLE_MESSAGE_RECV, date
    ));

    tgprpl_open_message_link(link().c_str());
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeDocumentMessage(655360, "", false));
    tgl.verifyRequest(downloadFile(fileId, 32, 0, 0, true));
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), purpleUserName(0), "Downloading video.mp4 [video/mp4]",
        PURPLE_MESSAGE_SYSTEM, 0
    ));

    // Clicked again while it downloads
    tgprpl_open_message_link(link().c_str());
    tgl.verifyNoRequests();
    prpl.verifyNoEvents();

    tgl.reply(makeFile(655360, "/path/video.mp4", true));
    prpl.verifyEvents(NotifyUriEvent("file:///path/video.mp4"));
}

// Moved or deleted since it was sent or downloaded, which TDLib does not know before it is asked to
// download it: it is, rather than a path with nothing there opened
TEST_F(MessageLinkTest, FileGone)
{
    setFilesTakenForThere(false);
    loginWithOneContact();
    tgl.update(make_object<updateNewMessage>(makeDocumentMessage(10000, "/path/video.mp4", true)));
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
    prpl.verifyEvents(ServGotImEvent(
        connection, purpleUserName(0),
        "<a href=\"" + link() + "\">video.mp4 [video/mp4]</a>\ncaption",
        PURPLE_MESSAGE_RECV, date
    ));

    tgprpl_open_message_link(link().c_str());
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeDocumentMessage(10000, "/path/video.mp4", true));
    tgl.verifyRequest(downloadFile(fileId, 32, 0, 0, true));
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), purpleUserName(0), "Downloading video.mp4 [video/mp4]",
        PURPLE_MESSAGE_SYSTEM, 0
    ));
    tgl.reply(makeFile(10000, "/elsewhere/video.mp4", true));
    prpl.verifyEvents(NotifyUriEvent("file:///elsewhere/video.mp4"));
}

TEST_F(MessageLinkTest, MessageGone)
{
    loginWithOneContact();

    tgprpl_open_message_link(link().c_str());
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeError(404, "Not Found"));
    prpl.verifyEvents(
        NewConversationEvent(PURPLE_CONV_TYPE_IM, account, purpleUserName(0)),
        ConversationWriteEvent(
        purpleUserName(0), purpleUserName(0), "Could not open the file: code 404 (Not Found)",
        PURPLE_MESSAGE_SYSTEM, 0
    ));

    // Nothing was opened, so clicking again tries again
    tgprpl_open_message_link(link().c_str());
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
}

TEST_F(MessageLinkTest, CopyWithoutClipboard)
{
    loginWithOneContact();
    PurpleTdClient *client = PurpleTdClient::findConnected(("+" + selfPhoneNumber).c_str());
    ASSERT_NE(nullptr, client);
    const ChatId    chat    = ChatId::fromString(std::to_string(chatIds[0]).c_str());
    const MessageId message = MessageId::fromString("1");

    // Fetched as for opening it, but without Pidgin, there is no clipboard to put it on
    client->openMessageFile(chat, message, std::string(), PurpleTdClient::FileUse::Copy);
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeDocumentMessage(10000, "/path/video.mp4", true));
    prpl.verifyEvents(
        NewConversationEvent(PURPLE_CONV_TYPE_IM, account, purpleUserName(0)),
        ConversationWriteEvent(
            purpleUserName(0), purpleUserName(0),
            "Could not copy video.mp4 [video/mp4]: there is no clipboard to put it on",
            PURPLE_MESSAGE_SYSTEM, 0
        )
    );

    // Opening it is not held up by that
    tgprpl_open_message_link(link().c_str());
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeDocumentMessage(10000, "/path/video.mp4", true));
    prpl.verifyEvents(NotifyUriEvent("file:///path/video.mp4"));
}

TEST_F(MessageLinkTest, Drag)
{
    loginWithOneContact();
    PurpleTdClient *client = PurpleTdClient::findConnected(("+" + selfPhoneNumber).c_str());
    ASSERT_NE(nullptr, client);
    const ChatId    chat    = ChatId::fromString(std::to_string(chatIds[0]).c_str());
    const MessageId message = MessageId::fromString("1");
    std::string     path;
    bool            picture = true;
    int             found   = 0;
    auto            fileFound = [&](const std::string &filePath, bool isPicture) {
        path    = filePath;
        picture = isPicture;
        found++;
    };

    // Fetched as for opening it, and told where it is
    client->dragMessageFile(chat, message, std::string(), fileFound);
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeDocumentMessage(10000, "/path/video.mp4", true));
    ASSERT_EQ(1, found);
    ASSERT_EQ("/path/video.mp4", path);
    ASSERT_FALSE(picture);
    prpl.verifyNoEvents();

    // A photo and a still sticker are dropped as pictures too, an animated sticker is not
    auto makeStickerMessage = [&](const std::string &stickerPath, object_ptr<StickerFormat> format) {
        auto stickerObject = makeSticker(320, 200, "", ::makeFile(fileId, 10000, stickerPath));
        stickerObject->format_ = std::move(format);
        return makeMessage(messageId, userIds[0], chatIds[0], false, date,
                           make_object<messageSticker>(std::move(stickerObject), false));
    };
    std::vector<object_ptr<photoSize>> sizes;
    sizes.push_back(makePhotoSize(::makeFile(fileId, 10000, "/path/photo.jpg"), 640, 480));
    object_ptr<td::td_api::message> pictures[] = {
        makeMessage(messageId, userIds[0], chatIds[0], false, date,
                    makeMessagePhoto(make_object<photo>(false, nullptr, std::move(sizes)),
                                     make_object<formattedText>("", std::vector<object_ptr<textEntity>>()),
                                     false, false, false)),
        makeStickerMessage("/path/sticker.webp", make_object<stickerFormatWebp>()),
        makeStickerMessage("/path/sticker.tgs", make_object<stickerFormatTgs>())
    };
    const char *paths[]   = {"/path/photo.jpg", "/path/sticker.webp", "/path/sticker.tgs"};
    const bool  isPicture[] = {true, true, false};
    for (unsigned i = 0; i < 3; i++) {
        client->dragMessageFile(chat, message, std::string(), fileFound);
        tgl.verifyRequest(getMessage(chatIds[0], messageId));
        tgl.reply(std::move(pictures[i]));
        ASSERT_EQ(int(2 + i), found) << paths[i];
        ASSERT_EQ(paths[i], path);
        ASSERT_EQ(isPicture[i], picture) << paths[i];
    }
    prpl.verifyNoEvents();

    // Gone, it cannot be had, which the conversation is told
    client->dragMessageFile(chat, message, std::string(), fileFound);
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeError(404, "Not Found"));
    ASSERT_EQ(5, found);
    ASSERT_EQ("", path);
    prpl.verifyEvents(
        NewConversationEvent(PURPLE_CONV_TYPE_IM, account, purpleUserName(0)),
        ConversationWriteEvent(
            purpleUserName(0), purpleUserName(0), "Could not copy the file: code 404 (Not Found)",
            PURPLE_MESSAGE_SYSTEM, 0
        )
    );
}

TEST_F(MessageLinkTest, NotALink)
{
    loginWithOneContact();
    tgprpl_open_message_link("tdlib://only/two");
    tgprpl_open_message_link("file:///path");
    tgl.verifyNoRequests();
    prpl.verifyNoEvents();
}

// A video Telegram has in three sizes; the largest above the default limit of 32 MB
class VideoSizesTest: public MessageLinkTest {
protected:
    const int32_t mainId   = 1300;
    const int32_t largerId = 1301;
    const int32_t smallId  = 1302;

    object_ptr<file>    makeVideoFile(int32_t id, int64_t size, const std::string &path = "");
    object_ptr<message> makeVideoMessage();
    std::string         sizeLinks();
    void                verifyVideoMessage();
};

object_ptr<file> VideoSizesTest::makeVideoFile(int32_t id, int64_t size, const std::string &path)
{
    return ::makeFile(id, size, path);
}

object_ptr<message> VideoSizesTest::makeVideoMessage()
{
    auto video = make_object<td::td_api::video>();
    video->width_     = 1920;
    video->height_    = 1080;
    video->file_name_ = "video.mp4";
    video->mime_type_ = "video/mp4";
    video->video_     = makeVideoFile(mainId, 45 << 20);
    std::vector<object_ptr<alternativeVideo>> alternatives;
    alternatives.push_back(makeAlternativeVideo(11, 1280, 720, "h265", makeVideoFile(largerId, 12 << 20)));
    alternatives.push_back(makeAlternativeVideo(12, 854, 480, "", makeVideoFile(smallId, 6 << 20)));
    return makeMessage(messageId, userIds[0], chatIds[0], false, date, makeMessageVideo(
        std::move(video), std::move(alternatives), nullptr, 0,
        makeFormattedText("caption"), false, false, false
    ));
}

// Smallest first, each a link of its own; the video as sent has the message's link
std::string VideoSizesTest::sizeLinks()
{
    return "<a href=\"" + link() + "/a12\">854×480, purple_str_size_to_units</a> · "
           "<a href=\"" + link() + "/a11\">1280×720 (h265), purple_str_size_to_units</a>";
}

void VideoSizesTest::verifyVideoMessage()
{
    prpl.verifyEvents(ServGotImEvent(
        connection, purpleUserName(0),
        "<a href=\"" + link() + "\">video.mp4 [video/mp4, 1920×1080 (original), purple_str_size_to_units]</a>\n" + sizeLinks() + "\ncaption",
        PURPLE_MESSAGE_RECV, date
    ));
}

TEST_F(VideoSizesTest, LargestWithinLimit)
{
    loginWithOneContact();

    tgl.update(make_object<updateNewMessage>(makeVideoMessage()));
    tgl.verifyRequests({
        make_object<viewMessages>(chatIds[0], std::vector<int64_t>(1, messageId), nullptr, true),
        make_object<downloadFile>(largerId, 1, 0, 0, false)
    });
    prpl.verifyEvents(ServGotImEvent(
        connection, purpleUserName(0),
        "<a href=\"" + link() + "\">video.mp4 [video/mp4, 1920×1080 (original), purple_str_size_to_units]</a>\n" + sizeLinks() + "\ncaption",
        PURPLE_MESSAGE_RECV, date
    ));
}

TEST_F(VideoSizesTest, UnknownSize)
{
    loginWithOneContact();

    // A size not known yet may be above the limit
    object_ptr<message> msg = makeVideoMessage();
    auto &video = static_cast<messageVideo &>(*msg->content_);
    video.alternative_videos_[0]->video_->size_          = 0;
    video.alternative_videos_[0]->video_->expected_size_ = 0;
    tgl.update(make_object<updateNewMessage>(std::move(msg)));
    tgl.verifyRequests({
        make_object<viewMessages>(chatIds[0], std::vector<int64_t>(1, messageId), nullptr, true),
        make_object<downloadFile>(smallId, 1, 0, 0, false)
    });
    // ...whose link says no size
    prpl.verifyEvents(ServGotImEvent(
        connection, purpleUserName(0),
        "<a href=\"" + link() + "\">video.mp4 [video/mp4, 1920×1080 (original), purple_str_size_to_units]</a>\n"
        "<a href=\"" + link() + "/a12\">854×480, purple_str_size_to_units</a> · "
        "<a href=\"" + link() + "/a11\">1280×720 (h265)</a>\ncaption",
        PURPLE_MESSAGE_RECV, date
    ));
}

TEST_F(VideoSizesTest, Smallest)
{
    purple_account_set_string(account, "prefetch-videos", "smallest");
    loginWithOneContact();

    tgl.update(make_object<updateNewMessage>(makeVideoMessage()));
    tgl.verifyRequests({
        make_object<viewMessages>(chatIds[0], std::vector<int64_t>(1, messageId), nullptr, true),
        make_object<downloadFile>(smallId, 1, 0, 0, false)
    });
    verifyVideoMessage();
}

TEST_F(VideoSizesTest, SmallestUnknownSize)
{
    purple_account_set_string(account, "prefetch-videos", "smallest");
    loginWithOneContact();

    // The smallest of those known to be within the limit
    object_ptr<message> msg = makeVideoMessage();
    auto &video = static_cast<messageVideo &>(*msg->content_);
    video.alternative_videos_[1]->video_->size_          = 0;
    video.alternative_videos_[1]->video_->expected_size_ = 0;
    tgl.update(make_object<updateNewMessage>(std::move(msg)));
    tgl.verifyRequests({
        make_object<viewMessages>(chatIds[0], std::vector<int64_t>(1, messageId), nullptr, true),
        make_object<downloadFile>(largerId, 1, 0, 0, false)
    });
    prpl.verifyEvents(ServGotImEvent(
        connection, purpleUserName(0),
        "<a href=\"" + link() + "\">video.mp4 [video/mp4, 1920×1080 (original), purple_str_size_to_units]</a>\n"
        "<a href=\"" + link() + "/a12\">854×480</a> · "
        "<a href=\"" + link() + "/a11\">1280×720 (h265), purple_str_size_to_units</a>\ncaption",
        PURPLE_MESSAGE_RECV, date
    ));
}

TEST_F(VideoSizesTest, LargestOnly)
{
    // Above the limit, so nothing
    purple_account_set_string(account, "prefetch-videos", "largest");
    loginWithOneContact();

    tgl.update(make_object<updateNewMessage>(makeVideoMessage()));
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
    verifyVideoMessage();
}

TEST_F(VideoSizesTest, None)
{
    purple_account_set_string(account, "prefetch-videos", "none");
    loginWithOneContact();

    tgl.update(make_object<updateNewMessage>(makeVideoMessage()));
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
    verifyVideoMessage();
}

// Where the conversation's media are not fetched unasked, a video is not fetched beforehand either
TEST_F(VideoSizesTest, NotDownloaded)
{
    purple_account_set_bool(account, "download-media", FALSE);
    loginWithOneContact();

    tgl.update(make_object<updateNewMessage>(makeVideoMessage()));
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
    verifyVideoMessage();
}

// A cover too big to be fetched unasked in any of its sizes stays as its stand-in
TEST_F(VideoSizesTest, CoverAboveLimit)
{
    const int32_t coverIds[2] = {1311, 1312};
    purple_account_set_string(account, "prefetch-videos", "none");
    purple_account_set_string(account, "media-size-threshold", "0.5");
    loginWithOneContact();

    object_ptr<message> msg = makeVideoMessage();
    auto &video = static_cast<messageVideo &>(*msg->content_);
    std::vector<object_ptr<photoSize>> sizes;
    sizes.push_back(makePhotoSize(::makeFile(coverIds[0], 600000), 320, 180));
    sizes.push_back(makePhotoSize(::makeFile(coverIds[1], 900000), 1280, 720));
    video.cover_ = makePhotoWithSizes(std::move(sizes));
    tgl.update(make_object<updateNewMessage>(std::move(msg)));
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
    verifyVideoMessage();
}

TEST_F(VideoSizesTest, CoverPreview)
{
    const int32_t thumbnailId = 1310;
    const int32_t coverIds[3] = {1311, 1312, 1313};
    purple_account_set_string(account, "prefetch-videos", "none");
    loginWithOneContact();

    // The thumbnail is the first frame, often a title card; the sender's chosen cover is shown instead,
    // in the size nearest a thumbnail's
    object_ptr<message> msg = makeVideoMessage();
    auto &video = static_cast<messageVideo &>(*msg->content_);
    auto thumb = make_object<thumbnail>();
    thumb->format_ = make_object<thumbnailFormatJpeg>();
    thumb->width_  = 80; // not Telegram's usual 320
    thumb->height_ = 45;
    thumb->file_   = ::makeFile(thumbnailId, 2000, "/thumbnail.jpg");
    video.video_->thumbnail_ = std::move(thumb);
    std::vector<object_ptr<photoSize>> sizes;
    sizes.push_back(makePhotoSize(::makeFile(coverIds[0], 1000), 90, 50));
    sizes.push_back(makePhotoSize(::makeFile(coverIds[1], 20000), 320, 180));
    sizes.push_back(makePhotoSize(::makeFile(coverIds[2], 200000), 1280, 720));
    video.cover_ = makePhotoWithSizes(std::move(sizes));
    tgl.update(make_object<updateNewMessage>(std::move(msg)));
    // Shown at once, the cover fetched to be written over its stand-in, which only Pidgin can show
    prpl.verifyEvents(ServGotImEvent(
        connection, purpleUserName(0),
        "<a href=\"" + link() + "\">video.mp4 [video/mp4, 1920×1080 (original), purple_str_size_to_units]</a>\n" +
        sizeLinks() + "\ncaption",
        PURPLE_MESSAGE_RECV, date
    ));
    uint64_t download = tgl.verifyRequests({
        make_object<viewMessages>(chatIds[0], std::vector<int64_t>(1, messageId), nullptr, true),
        make_object<downloadFile>(coverIds[0], 1, 0, 0, true)
    })[1];

    tgl.reply(download, ::makeFile(coverIds[0], 1000, TEST_SOURCE_DIR "/test.webp"));
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
}

TEST_F(VideoSizesTest, OpenSize)
{
    purple_account_set_string(account, "prefetch-videos", "none");
    loginWithOneContact();
    tgl.update(make_object<updateNewMessage>(makeVideoMessage()));
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
    verifyVideoMessage();

    tgprpl_open_message_link((link() + "/a11").c_str());
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeVideoMessage());
    tgl.verifyRequest(downloadFile(largerId, 32, 0, 0, true));
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), purpleUserName(0), "Downloading 1280×720 (h265), purple_str_size_to_units",
        PURPLE_MESSAGE_SYSTEM, 0
    ));

    tgl.reply(makeVideoFile(largerId, 12 << 20, "/path/video-720.mp4"));
    prpl.verifyEvents(NotifyUriEvent("file:///path/video-720.mp4"));

    // Another size is another file, not a second click on this one
    tgprpl_open_message_link((link() + "/a12").c_str());
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    prpl.verifyNoEvents();
    tgl.reply(makeVideoMessage());
    tgl.verifyRequest(downloadFile(smallId, 32, 0, 0, true));
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), purpleUserName(0), "Downloading 854×480, purple_str_size_to_units",
        PURPLE_MESSAGE_SYSTEM, 0
    ));
    tgl.reply(makeVideoFile(smallId, 6 << 20, "/path/video-480.mp4"));
    prpl.verifyEvents(NotifyUriEvent("file:///path/video-480.mp4"));
}

TEST_F(MessageLinkTest, PhotoSizes)
{
    loginWithOneContact();

    std::vector<object_ptr<photoSize>> sizes;
    sizes.push_back(makePhotoSize(makeFile(1000, "/path", true), 320, 240));
    sizes.back()->type_ = "m";
    // Shown is the larger, downloaded here already, so as not to wait for it
    sizes.push_back(makePhotoSize(::makeFile(fileId + 1, 50000, "/path"), 1280, 960));
    sizes.back()->type_ = "y";
    tgl.update(make_object<updateNewMessage>(makeMessage(
        messageId, userIds[0], chatIds[0], false, date,
        makeMessagePhoto(makePhotoWithSizes(std::move(sizes)), makeFormattedText("caption"), false, false, false)
    )));
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
    prpl.verifyEvents(ServGotImEvent(
        connection, purpleUserName(0),
        "<a href=\"file://file:///path\">photo</a>\n"
        "<a href=\"" + link() + "/pm\">320×240, purple_str_size_to_units</a> · "
        "<a href=\"" + link() + "/py\">1280×960, purple_str_size_to_units</a>\ncaption",
        PURPLE_MESSAGE_RECV, date
    ));
}

#ifndef NoPidgin
TEST_F(MessageLinkTest, PhotoSizesIgnored)
{
    purple_account_set_string(account, "media-size-threshold", "0.5");
    purple_account_set_string(account, "media-handling-behavior", "discard");
    loginWithOneContact();

    // Both above the limit, yet a click on either fetches it
    std::vector<object_ptr<photoSize>> sizes;
    sizes.push_back(makePhotoSize(makeFile(600000, "", false), 320, 240));
    sizes.back()->type_ = "m";
    sizes.push_back(makePhotoSize(makeFile(900000, "", false), 1280, 960));
    sizes.back()->type_ = "y";
    tgl.update(make_object<updateNewMessage>(makeMessage(
        messageId, userIds[0], chatIds[0], false, date,
        makeMessagePhoto(makePhotoWithSizes(std::move(sizes)), makeFormattedText("caption"), false, false, false)
    )));
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
    // The stand-in of the one shown, not fetched
    prpl.verifyEvents(
        ServGotImEvent(connection, purpleUserName(0),
                       "[photo]\n"
                       "<a href=\"" + link() + "/pm\">320×240, purple_str_size_to_units</a> · "
                       "<a href=\"" + link() + "/py\">1280×960, purple_str_size_to_units</a>\ncaption",
                       PURPLE_MESSAGE_RECV, date)
    );
    tgl.verifyNoRequests();

    // Opened from the link to the message, in its biggest size, the limit notwithstanding
    tgprpl_open_message_link(link().c_str());
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    std::vector<object_ptr<photoSize>> again;
    again.push_back(makePhotoSize(makeFile(600000, "", false), 320, 240));
    again.push_back(makePhotoSize(::makeFile(fileId + 1, 900000), 1280, 960));
    tgl.reply(makeMessage(messageId, userIds[0], chatIds[0], false, date,
        makeMessagePhoto(makePhotoWithSizes(std::move(again)), makeFormattedText("caption"), false, false, false)));
    tgl.verifyRequest(downloadFile(fileId + 1, 32, 0, 0, true));
    prpl.verifyEvents(ConversationWriteEvent(purpleUserName(0), purpleUserName(0), "Downloading photo",
                                             PURPLE_MESSAGE_SYSTEM, 0));
}
#endif

#ifndef NoPidgin
// A photo in one size only, too big to be fetched unasked: its stand-in, and a link that fetches it
TEST_F(MessageLinkTest, BigPhotoLinked)
{
    purple_account_set_string(account, "media-size-threshold", "0.5");
    loginWithOneContact();

    std::vector<object_ptr<photoSize>> sizes;
    sizes.push_back(makePhotoSize(::makeFile(fileId, 655360), 640, 480));
    tgl.update(make_object<updateNewMessage>(makeMessage(
        messageId, userIds[0], chatIds[0], false, date,
        makeMessagePhoto(makePhotoWithSizes(std::move(sizes)), makeFormattedText("caption"), false, false, false)
    )));
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
    prpl.verifyEvents(ServGotImEvent(
        connection, purpleUserName(0),
        "[photo]\n<a href=\"" + link() + "\">photo, purple_str_size_to_units</a>\ncaption",
        PURPLE_MESSAGE_RECV, date
    ));
    tgl.verifyNoRequests();
}
#endif

TEST_F(MessageLinkTest, MessageMenu)
{
    loginWithOneContact();
    PurpleTdClient *client = PurpleTdClient::findConnected(("+" + selfPhoneNumber).c_str());
    ASSERT_NE(nullptr, client);
    const ChatId    chat    = ChatId::fromString(std::to_string(chatIds[0]).c_str());
    const MessageId message = MessageId::fromString("1");

    // The message for its reactions, then what may be done to it, then whether its sender is
    // blocked, then the reactions it may have; without Pidgin, there is no menu to add them to
    client->showMessageMenu(chat, message, nullptr);
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeDocumentMessage(10000, "", false));
    tgl.verifyRequest(getMessageProperties(chatIds[0], messageId));
    tgl.reply(make_object<messageProperties>());
    tgl.verifyRequest(getUserFullInfo(userIds[0]));
    {
        auto fullInfo = make_object<userFullInfo>();
        fullInfo->block_list_ = make_object<blockListMain>();
        tgl.reply(std::move(fullInfo));
    }
    // Pidgin's list of blocked users follows
    ASSERT_EQ(1u, g_slist_length(account->deny));
    ASSERT_EQ(purpleUserName(0), static_cast<const char *>(account->deny->data));
    tgl.verifyRequest(getMessageAvailableReactions(chatIds[0], messageId, 8));
    tgl.reply(make_object<availableReactions>());
    prpl.verifyNoEvents();

    client->setMessageReaction(chat, message, "\xF0\x9F\x91\x8D", true);
    tgl.verifyRequest(addMessageReaction(chatIds[0], messageId, make_object<reactionTypeEmoji>("\xF0\x9F\x91\x8D"),
                                         false, true));
    tgl.reply(make_object<ok>());
    client->setMessageReaction(chat, message, "\xF0\x9F\x91\x8D", false);
    tgl.verifyRequest(removeMessageReaction(chatIds[0], messageId, make_object<reactionTypeEmoji>("\xF0\x9F\x91\x8D")));
    tgl.reply(make_object<ok>());
    prpl.verifyNoEvents();

    // Editing and deleting, as the menu's dialogs end
    client->editMessage(chat, message, parseFormattedText("<b>new</b> text"), false);
    {
        auto content = make_object<inputMessageText>();
        content->text_ = makeFormattedText("new text");
        content->text_->entities_.push_back(makeTextEntity(0, 3, make_object<textEntityTypeBold>()));
        tgl.verifyRequest(editMessageText(chatIds[0], messageId, nullptr, std::move(content)));
    }
    tgl.reply(makeDocumentMessage(10000, "", false));
    client->editMessage(chat, message, parseFormattedText("new caption"), true);
    tgl.verifyRequest(editMessageCaption(chatIds[0], messageId, nullptr, makeFormattedText("new caption"), false));
    tgl.reply(makeDocumentMessage(10000, "", false));
    client->deleteMessage(chat, message, true);
    tgl.verifyRequest(*makeDeleteMessages(chatIds[0], {messageId}, true));
    tgl.reply(make_object<ok>());
    prpl.verifyNoEvents();

    // A failure is told in the conversation
    client->deleteMessage(chat, message, false);
    tgl.verifyRequest(*makeDeleteMessages(chatIds[0], {messageId}, false));
    tgl.reply(makeError(400, "MESSAGE_DELETE_FORBIDDEN"));
    prpl.verifyEvents(NewConversationEvent(PURPLE_CONV_TYPE_IM, account, purpleUserName(0)),
                      ConversationWriteEvent(purpleUserName(0), purpleUserName(0),
                                             "Cannot delete the message: code 400 (MESSAGE_DELETE_FORBIDDEN)",
                                             PURPLE_MESSAGE_ERROR, 0));
}

// A bot's button, clicked, as the message has it now: the bot's answer told in the conversation, a
// link opened, one only Telegram's apps can follow said so
TEST_F(MessageLinkTest, MessageButtons)
{
    loginWithOneContact();
    PurpleTdClient *client = PurpleTdClient::findConnected(("+" + selfPhoneNumber).c_str());
    ASSERT_NE(nullptr, client);
    const ChatId    chat    = ChatId::fromString(std::to_string(chatIds[0]).c_str());
    const MessageId message = MessageId::fromString(std::to_string(messageId).c_str());
    auto makeButtonsMessage = [this]() {
        auto result = makeMessage(messageId, userIds[0], chatIds[0], false, 1, makeTextMessage("Choose"));
        auto keyboard = make_object<replyMarkupInlineKeyboard>();
        keyboard->rows_.resize(2);
        keyboard->rows_[0].push_back(make_object<inlineKeyboardButton>());
        keyboard->rows_[0][0]->text_ = "Yes";
        keyboard->rows_[0][0]->type_ = make_object<inlineKeyboardButtonTypeCallback>("yes");
        keyboard->rows_[0].push_back(make_object<inlineKeyboardButton>());
        keyboard->rows_[0][1]->text_ = "Site";
        keyboard->rows_[0][1]->type_ = make_object<inlineKeyboardButtonTypeUrl>("https://example.com/");
        keyboard->rows_[1].push_back(make_object<inlineKeyboardButton>());
        keyboard->rows_[1][0]->text_ = "Pay";
        keyboard->rows_[1][0]->type_ = make_object<inlineKeyboardButtonTypeBuy>();
        result->reply_markup_ = std::move(keyboard);
        return result;
    };

    client->buttonClicked(chat, message, "button 0 0");
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeButtonsMessage());
    tgl.verifyRequest(getCallbackQueryAnswer(chatIds[0], messageId, make_object<callbackQueryPayloadData>("yes")));
    {
        auto answer = make_object<callbackQueryAnswer>();
        answer->text_       = "Done <now>";
        answer->show_alert_ = false;
        answer->url_        = "";
        tgl.reply(std::move(answer));
    }
    prpl.verifyEvents(NewConversationEvent(PURPLE_CONV_TYPE_IM, account, purpleUserName(0)),
                      ConversationWriteEvent(purpleUserName(0), purpleUserName(0), "Done &lt;now&gt;",
                                             PURPLE_MESSAGE_NO_LOG, 0));

    client->buttonClicked(chat, message, "button 0 1 https://example.com/");
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeButtonsMessage());
    prpl.verifyEvents(NotifyUriEvent("https://example.com/"));

    client->buttonClicked(chat, message, "button 1 0");
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeButtonsMessage());
    prpl.verifyEvents(ConversationWriteEvent(purpleUserName(0), purpleUserName(0),
                                             "\"Pay\" works only in Telegram's own apps.",
                                             PURPLE_MESSAGE_NO_LOG, 0));

    // A file here is not for a bot to open, by a button's address or by its answer
    client->buttonClicked(chat, message, "button 0 1");
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    {
        auto changed = makeButtonsMessage();
        static_cast<replyMarkupInlineKeyboard &>(*changed->reply_markup_).rows_[0][1]->type_ =
            make_object<inlineKeyboardButtonTypeUrl>("file:///etc/passwd");
        tgl.reply(std::move(changed));
    }
    prpl.verifyEvents(ConversationWriteEvent(purpleUserName(0), purpleUserName(0),
                                             "The address \"Site\" leads to is not safe to open.",
                                             PURPLE_MESSAGE_NO_LOG, 0));
    client->buttonClicked(chat, message, "button 0 0");
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeButtonsMessage());
    tgl.verifyRequest(getCallbackQueryAnswer(chatIds[0], messageId, make_object<callbackQueryPayloadData>("yes")));
    {
        auto answer = make_object<callbackQueryAnswer>();
        answer->url_ = "file:///etc/passwd";
        tgl.reply(std::move(answer));
    }
    prpl.verifyEvents(ConversationWriteEvent(purpleUserName(0), purpleUserName(0),
                                             "The address \"Yes\" leads to is not safe to open.",
                                             PURPLE_MESSAGE_NO_LOG, 0));

    // Gone since the line was drawn: nothing done
    client->buttonClicked(chat, message, "button 2 0");
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeButtonsMessage());
    tgl.verifyNoRequests();
    prpl.verifyNoEvents();

    // The bot changing them, which there is no Pidgin to show
    auto edited = make_object<updateMessageEdited>();
    edited->chat_id_    = chatIds[0];
    edited->message_id_ = messageId;
    tgl.update(std::move(edited));
    prpl.verifyNoEvents();
}

// Addresses that are of a safe kind, and read as they are
TEST(LinkAllowed, SchemesAndCharacters)
{
    EXPECT_TRUE(isLinkAllowed("https://example.com/"));
    EXPECT_TRUE(isLinkAllowed("tg://resolve?domain=example"));
    EXPECT_TRUE(isLinkAllowed("https://uk.wikipedia.org/wiki/\xd0\x9a\xd0\xb8\xd1\x97\xd0\xb2"));
    EXPECT_FALSE(isLinkAllowed(""));
    EXPECT_FALSE(isLinkAllowed("example.com"));
    EXPECT_FALSE(isLinkAllowed("file:///etc/passwd"));
    EXPECT_FALSE(isLinkAllowed("https://example.com/\n"));
    EXPECT_FALSE(isLinkAllowed("https://example.com/\xe2\x80\xaegpj.exe"));
    EXPECT_FALSE(isLinkAllowed("https://example.com/\xe2\x81\xa6x"));
    EXPECT_FALSE(isLinkAllowed("https://example.com/\xff"));
}

TEST_F(MessageLinkTest, CopyMessageLink)
{
    loginWithOneContact();
    PurpleTdClient *client = PurpleTdClient::findConnected(("+" + selfPhoneNumber).c_str());
    ASSERT_NE(nullptr, client);
    const ChatId    chat    = ChatId::fromString(std::to_string(chatIds[0]).c_str());
    const MessageId message = MessageId::fromString("1");

    // Without Pidgin there is no clipboard to put it on, nor anything to tell
    client->copyMessageLink(chat, message);
    tgl.verifyRequest(*makeGetMessageLink(chatIds[0], messageId));
    {
        auto link     = make_object<messageLink>();
        link->link_      = "https://t.me/channel/1";
        link->is_public_ = true;
        tgl.reply(std::move(link));
    }
    prpl.verifyNoEvents();

    // A failure is told in the conversation
    client->copyMessageLink(chat, message);
    tgl.verifyRequest(*makeGetMessageLink(chatIds[0], messageId));
    tgl.reply(makeError(400, "MESSAGE_ID_INVALID"));
    prpl.verifyEvents(NewConversationEvent(PURPLE_CONV_TYPE_IM, account, purpleUserName(0)),
                      ConversationWriteEvent(purpleUserName(0), purpleUserName(0),
                                             "Cannot copy the message's link: code 400 (MESSAGE_ID_INVALID)",
                                             PURPLE_MESSAGE_ERROR, 0));

    // So is a link that only members could open, as the chat stopped being public
    client->copyMessageLink(chat, message);
    tgl.verifyRequest(*makeGetMessageLink(chatIds[0], messageId));
    {
        auto link     = make_object<messageLink>();
        link->link_      = "https://t.me/c/1/1";
        link->is_public_ = false;
        tgl.reply(std::move(link));
    }
    prpl.verifyEvents(ConversationWriteEvent(purpleUserName(0), purpleUserName(0),
                                             "Cannot copy the message's link: only the chat's members could open it",
                                             PURPLE_MESSAGE_ERROR, 0));
}

TEST_F(MessageLinkTest, BlockUser)
{
    loginWithOneContact();
    PurpleTdClient *client = PurpleTdClient::findConnected(("+" + selfPhoneNumber).c_str());
    ASSERT_NE(nullptr, client);
    // As Telegram has it
    ASSERT_EQ(PURPLE_PRIVACY_DENY_USERS, account->perm_deny);

    // Pidgin's list told the server; a failure takes the user off it again
    purple_privacy_deny_add(account, purpleUserName(0).c_str(), TRUE);
    client->setUserBlocked(UserId::fromString(std::to_string(userIds[0]).c_str()), true);
    tgl.verifyRequest(setMessageSenderBlockList(make_object<messageSenderUser>(userIds[0]),
                                                make_object<blockListMain>()));
    tgl.reply(make_object<ok>());
    ASSERT_EQ(1u, g_slist_length(account->deny));
    client->setUserBlocked(UserId::fromString(std::to_string(userIds[0]).c_str()), false);
    tgl.verifyRequest(setMessageSenderBlockList(make_object<messageSenderUser>(userIds[0]), nullptr));
    tgl.reply(makeError(400, "FAILED"));
    ASSERT_EQ(1u, g_slist_length(account->deny));
    prpl.discardEvents();

    // Another client unblocked
    auto fullInfo = make_object<userFullInfo>();
    tgl.update(make_object<updateUserFullInfo>(userIds[0], std::move(fullInfo)));
    ASSERT_EQ(0u, g_slist_length(account->deny));
}

TEST_F(MessageLinkTest, ReportMessage)
{
    loginWithOneContact();
    PurpleTdClient *client = PurpleTdClient::findConnected(("+" + selfPhoneNumber).c_str());
    ASSERT_NE(nullptr, client);
    const ChatId    chat    = ChatId::fromString(std::to_string(chatIds[0]).c_str());
    const MessageId message = MessageId::fromString("1");

    // The reason, chosen in a dialog, then details, then the result
    client->reportChat(chat, {message});
    tgl.verifyRequest(reportChat(chatIds[0], "", {messageId}, ""));
    {
        std::vector<object_ptr<reportOption>> options;
        options.push_back(makeReportOption("spam", "Spam"));
        tgl.reply(makeReportOptionRequired("Why?", std::move(options)));
    }
    client->reportChat(chat, {message}, "spam");
    tgl.verifyRequest(reportChat(chatIds[0], "spam", {messageId}, ""));
    tgl.reply(makeReportTextRequired("spam2", true));
    prpl.verifyEvents(RequestInputEvent(nullptr, account, nullptr, nullptr));
    prpl.inputEnter("Sells things");
    tgl.verifyRequest(reportChat(chatIds[0], "spam2", {messageId}, "Sells things"));
    tgl.reply(make_object<reportChatResultOk>());
    prpl.verifyEvents(NewConversationEvent(PURPLE_CONV_TYPE_IM, account, purpleUserName(0)),
                      ConversationWriteEvent(purpleUserName(0), purpleUserName(0), "Reported to Telegram's moderators.",
                                             PURPLE_MESSAGE_SYSTEM, 0));
}

TEST(JumpLink, Parse)
{
    std::string accountName;
    ChatId      chatId;
    MessageId   messageId;
    ASSERT_TRUE(parseJumpLink("tdlib-message://%2B1234/-100/5", accountName, chatId, messageId));
    ASSERT_EQ(std::string("+1234"), accountName);
    ASSERT_EQ(-100, chatId.value());
    ASSERT_EQ(5, messageId.value());

    // A file's link, or one naming a size, is something else
    ASSERT_FALSE(parseJumpLink("tdlib://%2B1234/-100/5", accountName, chatId, messageId));
    ASSERT_FALSE(parseJumpLink("tdlib-message://%2B1234/-100/5/original", accountName, chatId, messageId));
    ASSERT_FALSE(parseJumpLink("tdlib-message://%2B1234/-100", accountName, chatId, messageId));
}

TEST(JumpLink, OnlyWhereEnabled)
{
    PurpleAccount *account = purple_account_new("+1234", nullptr);
    ASSERT_EQ(std::string("12:00"), linkToMessage(account, ChatId::fromString("-100"), MessageId::fromString("5"), "12:00"));
    setJumpLinksEnabled(true);
    ASSERT_EQ(std::string("<a href=\"tdlib-message://%2B1234/-100/5\">12:00</a>"),
              linkToMessage(account, ChatId::fromString("-100"), MessageId::fromString("5"), "12:00"));
    // Nothing to link to
    ASSERT_EQ(std::string("12:00"), linkToMessage(account, ChatId::fromString("-100"), MessageId::invalid, "12:00"));
    setJumpLinksEnabled(false);
    purple_account_destroy(account);
}

TEST(MarkChanges, Words)
{
    auto changes = [](const char *previous, const char *html) {
        return markChanges(previous, html, "red", "green");
    };
    // A word changed, one added, one removed
    ASSERT_EQ(std::string("the <font back=\"red\">quick</font> <font back=\"green\">slow</font> brown fox <font back=\"green\">gladly</font> jumps over the dog"),
              changes("the quick brown fox jumps over the dog", "the slow brown fox gladly jumps over the dog"));
    ASSERT_EQ(std::string("over the <font back=\"red\">lazy</font> dog"), changes("over the lazy\ndog", "over the dog"));
    // Formatting of the new text is kept; entities compare as the characters they stand for
    ASSERT_EQ(std::string("<b>Tom</b> &amp; <font back=\"red\">Spike</font> <i><font back=\"green\">Jerry</font></i>"),
              changes("Tom & Spike", "<b>Tom</b> &amp; <i>Jerry</i>"));
    // Removed at either end, and all of it
    ASSERT_EQ(std::string("<font back=\"red\">Well,</font> yes <font back=\"red\">&lt;indeed&gt;</font>"), changes("Well, yes <indeed>", "yes"));
    ASSERT_EQ(std::string("<font back=\"red\">gone</font>"), changes("gone", ""));
    // ...but for a picture, as of a caption removed: after it
    ASSERT_EQ(std::string("<img id=\"3\">\n<font back=\"red\">gone</font>"), changes("gone", "<img id=\"3\">\n"));
    // Only spacing or formatting changed
    ASSERT_EQ(std::string("a<br><b>b</b>"), changes("a b", "a<br><b>b</b>"));
    // A word formatted in part is one word, whichever of its versions has the formatting
    ASSERT_EQ(std::string("<b>snow</b><i>fall</i> today"), changes("snowfall today", "<b>snow</b><i>fall</i> today"));
    ASSERT_EQ(std::string("snowfall today"), getHtmlWords("<b>snow</b><!-- x --><A HREF=\"http://x/\">fall</A> today"));
    ASSERT_EQ(std::string("<font back=\"red\">rain</font> <b><font back=\"green\">snow</font></b><font back=\"green\">fall</font> today"),
              changes("rain today", "<b>snow</b>fall today"));
    ASSERT_EQ(std::string("<b>snow</b>fall <font back=\"red\">today</font> <font back=\"green\">again</font>"),
              changes("snowfall today", "<b>snow</b>fall again"));
    // Hidden as a spoiler, words added are not marked, for the mark not to show them
    ASSERT_EQ(std::string("<font back=\"red\">I</font> <font color=\"#808080\" back=\"#808080\">Bob</font> did"),
              changes("I did", "<font color=\"#808080\" back=\"#808080\">Bob</font> did"));
    // ...but not with a line's end, or a picture, in it
    ASSERT_EQ(std::string("a b c"), getHtmlWords("a<br>b<img id=\"3\">c"));
    // Against the earlier version's HTML, a link compares by its text alone
    const std::string quoted = "&gt; <b>Ann wrote:</b>\n&gt; <a href=\"tdlib-message://%2B1/-5/7\">hi there</a>\n";
    ASSERT_EQ(std::string("> Ann wrote: > hi there Fine"), getHtmlWords(quoted + "Fine"));
    ASSERT_EQ(quoted + "<font back=\"red\">Fine</font> <font back=\"green\">Great</font>",
              changes(getHtmlWords(quoted + "Fine").c_str(), (quoted + "Great").c_str()));
}

TEST_F(MessageLinkTest, SentMessageRenamed)
{
    loginWithOneContact();
    const int64_t sentId = 1000;

    // Shown while being sent, its link names the id it went by then
    tgl.update(makeUpdateMessageSendSucceeded(makeDocumentMessage(10000, "/path/video.mp4", true), sentId));
    tgl.verifyNoRequests();

    std::string sentLink = "tdlib://%2B" + selfPhoneNumber + "/" + std::to_string(chatIds[0]) + "/" +
                           std::to_string(sentId);
    tgprpl_open_message_link(sentLink.c_str());
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeDocumentMessage(10000, "/path/video.mp4", true));
    prpl.verifyEvents(NotifyUriEvent("file:///path/video.mp4"));
}

TEST_F(MessageLinkTest, SentMessageFetchedEarlier)
{
    loginWithOneContact();
    const int64_t sentId = 1000;
    tgl.update(makeUpdateMessageSendSucceeded(makeDocumentMessage(10000, "/path/video.mp4", true), sentId));
    tgl.verifyNoRequests();

    // Its copy fetched before it was sent, as a tab redrawn meanwhile gets it, goes by its new id
    object_ptr<message> early = makeDocumentMessage(10000, "/path/video.mp4", true);
    early->id_            = sentId;
    early->sending_state_ = make_object<messageSendingStatePending>();
    tgl.update(make_object<updateNewMessage>(std::move(early)));
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
    prpl.verifyEvents(ServGotImEvent(
        connection, purpleUserName(0),
        "<a href=\"" + link() + "\">video.mp4 [video/mp4]</a>\ncaption",
        PURPLE_MESSAGE_RECV, date
    ));
}

TEST_F(MessageLinkTest, ForwardWithinTelegram)
{
    loginWithOneContact();
    PurpleTdClient *client = PurpleTdClient::findConnected(("+" + selfPhoneNumber).c_str());
    ASSERT_NE(nullptr, client);
    const ChatId    chat    = ChatId::fromString(std::to_string(chatIds[0]).c_str());
    const MessageId message = MessageId::fromString("1");

    // To a buddy of this account: Telegram forwards it, and nothing is said unless that fails
    PurpleTdClient::ForwardDestination to;
    to.accountName = "+" + selfPhoneNumber;
    to.protocolId  = config::pluginId;
    to.name        = purpleUserName(0);
    to.label       = "Gottfried Leibniz (+" + selfPhoneNumber + ")";
    client->forwardMessage(chat, message, to);
    tgl.verifyRequest(*makeForwardMessages(chatIds[0], chatIds[0], messageId));
    {
        std::vector<object_ptr<td::td_api::message>> sent;
        sent.push_back(makeMessage(2, selfId, chatIds[0], true, date, makeTextMessage("text")));
        tgl.reply(makeMessages(std::move(sent)));
    }
    prpl.verifyNoEvents();

    // To a group chat, by its name; Telegram's refusal is told in the message's chat, the
    // destination's name as it is
    to.isChat = true;
    to.name   = "chat" + std::to_string(chatIds[1]);
    to.label  = "<Group> (+" + selfPhoneNumber + ")";
    client->forwardMessage(chat, message, to);
    tgl.verifyRequest(*makeForwardMessages(chatIds[1], chatIds[0], messageId));
    tgl.reply(makeError(400, "CHAT_FORWARDS_RESTRICTED"));
    prpl.verifyEvents(
        NewConversationEvent(PURPLE_CONV_TYPE_IM, account, purpleUserName(0)),
        ConversationWriteEvent(
            purpleUserName(0), purpleUserName(0),
            "The message was not forwarded to &lt;Group&gt; (+" + selfPhoneNumber + "): code 400 (CHAT_FORWARDS_RESTRICTED)",
            PURPLE_MESSAGE_ERROR, 0
        )
    );

    // Nor is a message Telegram answers for with none
    to.label = "Group (+" + selfPhoneNumber + ")";
    client->forwardMessage(chat, message, to);
    tgl.verifyRequest(*makeForwardMessages(chatIds[1], chatIds[0], messageId));
    {
        std::vector<object_ptr<td::td_api::message>> sent;
        sent.push_back(nullptr);
        tgl.reply(makeMessages(std::move(sent)));
    }
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), purpleUserName(0),
        "The message was not forwarded to Group (+" + selfPhoneNumber + "): Telegram did not forward it",
        PURPLE_MESSAGE_ERROR, 0
    ));

    // To a buddy unknown to Telegram
    to.isChat = false;
    to.name   = "id999";
    to.label  = "Nobody (+" + selfPhoneNumber + ")";
    client->forwardMessage(chat, message, to);
    tgl.verifyNoRequests();
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), purpleUserName(0), "The message was not forwarded to Nobody (+" + selfPhoneNumber + "): no such user",
        PURPLE_MESSAGE_ERROR, 0
    ));
}

TEST_F(MessageLinkTest, ForwardLabelsUnique)
{
    auto destination = [](const char *account, const char *protocol, const char *name, const char *label) {
        PurpleTdClient::ForwardDestination to;
        to.accountName = account;
        to.protocolId  = protocol;
        to.name        = name;
        to.label       = label;
        return to;
    };
    // Two buddies of the same alias are told apart by their names; two accounts of the same name,
    // by their protocols
    std::vector<PurpleTdClient::ForwardDestination> destinations = {
        destination("a", "prpl-a", "id1", "Ann (a)"),
        destination("a", "prpl-a", "id2", "Ann (a)"),
        destination("a", "prpl-a", "id3", "Bob (a)"),
        destination("b", "prpl-b", "x", "Cid (b)"),
        destination("b", "prpl-c", "x", "Cid (b)"),
        // A buddy and a chat of the same name, by their numbers
        destination("c", "prpl-c", "#x", "X (c)"),
        destination("c", "prpl-c", "#x", "X (c)"),
    };
    destinations.back().isChat = true;
    // Nor is a number given that is another's label already
    std::vector<PurpleTdClient::ForwardDestination> lookalikes = {
        destination("d", "prpl-d", "room", "Shared (d)"),
        destination("d", "prpl-d", "room", "Shared (d)"),
        destination("d", "prpl-d", "room] [prpl-d] [1", "Shared (d)"),
    };
    PurpleTdClient::makeForwardLabelsUnique(lookalikes);
    ASSERT_EQ(std::string("Shared (d) [room] [prpl-d] [2]"), lookalikes[0].label);
    ASSERT_EQ(std::string("Shared (d) [room] [prpl-d] [3]"), lookalikes[1].label);
    ASSERT_EQ(std::string("Shared (d) [room] [prpl-d] [1]"), lookalikes[2].label);
    PurpleTdClient::makeForwardLabelsUnique(destinations);
    ASSERT_EQ(std::string("Ann (a) [id1]"), destinations[0].label);
    ASSERT_EQ(std::string("Ann (a) [id2]"), destinations[1].label);
    ASSERT_EQ(std::string("Bob (a)"), destinations[2].label);
    ASSERT_EQ(std::string("Cid (b) [x] [prpl-b]"), destinations[3].label);
    ASSERT_EQ(std::string("Cid (b) [x] [prpl-c]"), destinations[4].label);
    ASSERT_EQ(std::string("X (c) [#x] [prpl-c] [1]"), destinations[5].label);
    ASSERT_EQ(std::string("X (c) [#x] [prpl-c] [2]"), destinations[6].label);
}

TEST_F(MessageLinkTest, ForwardChosenInDialog)
{
    loginWithOneContact();
    PurpleTdClient *client = PurpleTdClient::findConnected(("+" + selfPhoneNumber).c_str());
    ASSERT_NE(nullptr, client);
    const ChatId    chat    = ChatId::fromString(std::to_string(chatIds[0]).c_str());
    const MessageId message = MessageId::fromString("1");
    auto destination = [this](const std::string &name, const std::string &label) {
        PurpleTdClient::ForwardDestination to;
        to.accountName = "+" + selfPhoneNumber;
        to.protocolId  = config::pluginId;
        to.isChat      = true;
        to.name        = name;
        to.label       = label;
        return to;
    };

    // Without Pidgin's dialog, libpurple's: the one chosen there, the second, is forwarded to
    setRequestListChoice(1);
    client->askForwardMessage(chat, message, {destination("chat1", "First (+" + selfPhoneNumber + ")"),
                                              destination("chat" + std::to_string(chatIds[1]),
                                                          "Second (+" + selfPhoneNumber + ")")});
    tgl.verifyRequest(*makeForwardMessages(chatIds[1], chatIds[0], messageId));
    tgl.reply(makeError(400, "CHAT_FORWARDS_RESTRICTED"));
    prpl.verifyEvents(
        NewConversationEvent(PURPLE_CONV_TYPE_IM, account, purpleUserName(0)),
        ConversationWriteEvent(
            purpleUserName(0), purpleUserName(0),
            "The message was not forwarded to Second (+" + selfPhoneNumber + "): code 400 (CHAT_FORWARDS_RESTRICTED)",
            PURPLE_MESSAGE_ERROR, 0
        )
    );
}

TEST_F(MessageLinkTest, ForwardChosenToSeveral)
{
    loginWithOneContact();
    PurpleTdClient *client = PurpleTdClient::findConnected(("+" + selfPhoneNumber).c_str());
    ASSERT_NE(nullptr, client);
    const ChatId    chat    = ChatId::fromString(std::to_string(chatIds[0]).c_str());
    const MessageId message = MessageId::fromString("1");
    auto destination = [this](int64_t chatId, const std::string &label) {
        PurpleTdClient::ForwardDestination to;
        to.accountName = "+" + selfPhoneNumber;
        to.protocolId  = config::pluginId;
        to.isChat      = true;
        to.name        = "chat" + std::to_string(chatId);
        to.label       = label;
        return to;
    };

    // Each chosen is forwarded to, in turn; not the one left out, which need not be known
    setRequestListChoices({0, 2});
    client->askForwardMessage(chat, message, {destination(chatIds[1], "First"), destination(2000, "Second"),
                                              destination(chatIds[0], "Third")});
    tgl.verifyRequests({
        makeForwardMessages(chatIds[1], chatIds[0], messageId),
        makeForwardMessages(chatIds[0], chatIds[0], messageId)
    });
}

TEST_F(MessageLinkTest, ForwardToAnotherAccount)
{
    loginWithOneContact();
    PurpleTdClient *client = PurpleTdClient::findConnected(("+" + selfPhoneNumber).c_str());
    ASSERT_NE(nullptr, client);
    const ChatId    chat    = ChatId::fromString(std::to_string(chatIds[0]).c_str());
    const MessageId message = MessageId::fromString("1");

    // A buddy of another, connected, account
    PurpleAccount   *other = purple_account_new("other", "prpl-other");
    PurpleConnection otherConnection = {};
    otherConnection.state   = PURPLE_CONNECTED;
    otherConnection.account = other;
    other->gc = &otherConnection;
    PurpleTdClient::ForwardDestination to;
    to.accountName = "other";
    to.protocolId  = "prpl-other";
    to.name        = "friend";
    to.label       = "Friend (other)";

    // The message's text is told again, through that account, headed by whom it came from
    client->forwardMessage(chat, message, to);
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeMessage(messageId, userIds[0], chatIds[0], false, date, makeTextMessage("hello")));
    prpl.verifyEvents(
        NewConversationEvent(PURPLE_CONV_TYPE_IM, other, "friend"),
        ConversationSendEvent(PURPLE_CONV_TYPE_IM, other, "friend",
                              "<b>Forwarded from Gottfried Leibniz:</b>\nhello")
    );

    // A file cannot go where files cannot be sent, nor its caption without it: said so, in the
    // message's chat
    client->forwardMessage(chat, message, to);
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeDocumentMessage(10000, "", false));
    prpl.verifyEvents(
        NewConversationEvent(PURPLE_CONV_TYPE_IM, account, purpleUserName(0)),
        ConversationWriteEvent(purpleUserName(0), purpleUserName(0),
                               "The message was not forwarded to Friend (other): files cannot be sent there",
                               PURPLE_MESSAGE_ERROR, 0)
    );

    // Nor what has neither text nor a file, such as a location
    client->forwardMessage(chat, message, to);
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    {
        auto location = make_object<messageLocation>();
        location->location_ = make_object<td::td_api::location>();
        tgl.reply(makeMessage(messageId, userIds[0], chatIds[0], false, date, std::move(location)));
    }
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), purpleUserName(0), "The message was not forwarded to Friend (other): it has neither text nor a file",
        PURPLE_MESSAGE_ERROR, 0
    ));

    // An account of another protocol, of the same name as this one, is another account
    PurpleTdClient::ForwardDestination sameName = to;
    sameName.accountName = "+" + selfPhoneNumber;
    client->forwardMessage(chat, message, sameName);
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeMessage(messageId, userIds[0], chatIds[0], false, date, makeTextMessage("hello")));
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), purpleUserName(0), "The message was not forwarded to Friend (other): the account is not connected",
        PURPLE_MESSAGE_ERROR, 0
    ));

    // Not while that account is off
    otherConnection.state = PURPLE_DISCONNECTED;
    client->forwardMessage(chat, message, to);
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeMessage(messageId, userIds[0], chatIds[0], false, date, makeTextMessage("hello")));
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), purpleUserName(0), "The message was not forwarded to Friend (other): the account is not connected",
        PURPLE_MESSAGE_ERROR, 0
    ));
    other->gc = nullptr;
}

// An animated sticker goes to another account's buddy as it is, not as the picture it is opened by
TEST_F(MessageLinkTest, ForwardAnimatedStickerElsewhere)
{
    loginWithOneContact();
    PurpleTdClient *client = PurpleTdClient::findConnected(("+" + selfPhoneNumber).c_str());
    ASSERT_NE(nullptr, client);

    PurpleAccount           *other = otherAccount = purple_account_new("elsewhere", "prpl-other");
    PurpleConnection         otherConnection = {};
    PurplePlugin             otherPrpl       = {};
    PurplePluginInfo         otherInfo       = {};
    PurplePluginProtocolInfo otherProtocol   = {};
    otherProtocol.send_file = [](PurpleConnection *, const char *, const char *) {};
    otherInfo.extra_info    = &otherProtocol;
    otherPrpl.info          = &otherInfo;
    otherConnection.state   = PURPLE_CONNECTED;
    otherConnection.account = other;
    otherConnection.prpl    = &otherPrpl;
    other->gc = &otherConnection;
    PurpleTdClient::ForwardDestination to;
    to.accountName = "elsewhere";
    to.protocolId  = "prpl-other";
    to.name        = "friend";
    to.label       = "Friend (other)";

    client->forwardMessage(ChatId::fromString(std::to_string(chatIds[0]).c_str()), MessageId::fromString("1"), to);
    // Asked for once to know what it is, and once for its file
    for (int i = 0; i < 2; i++) {
        auto sticker = makeSticker(512, 512, "", ::makeFile(fileId, 10000, "/path/sticker.tgs"),
                                   makeThumbnail(make_object<thumbnailFormatWebp>(), 128, 128,
                                                 ::makeFile(fileId + 1, 1000, "/path/thumb.webp")));
        sticker->format_ = make_object<stickerFormatTgs>();
        tgl.verifyRequest(getMessage(chatIds[0], messageId));
        tgl.reply(makeMessage(messageId, userIds[0], chatIds[0], false, date, makeMessageSticker(std::move(sticker))));
    }
    prpl.verifyEvents(
        NewConversationEvent(PURPLE_CONV_TYPE_IM, other, "friend"),
        ConversationSendEvent(PURPLE_CONV_TYPE_IM, other, "friend", "<b>Forwarded from Gottfried Leibniz:</b>"),
        SendFileEvent(other, "friend", "/path/sticker.tgs")
    );
    other->gc = nullptr;
}

TEST_F(MessageLinkTest, ForwardToClosedChat)
{
    loginWithOneContact();
    PurpleTdClient *client = PurpleTdClient::findConnected(("+" + selfPhoneNumber).c_str());
    ASSERT_NE(nullptr, client);
    const ChatId    chat    = ChatId::fromString(std::to_string(chatIds[0]).c_str());
    const MessageId message = MessageId::fromString("1");

    PurpleAccount   *other = otherAccount = purple_account_new("elsewhere", "prpl-other");
    PurpleConnection otherConnection = {};
    otherConnection.state   = PURPLE_CONNECTED;
    otherConnection.account = other;
    other->gc = &otherConnection;
    PurpleTdClient::ForwardDestination to;
    to.accountName = "elsewhere";
    to.protocolId  = "prpl-other";
    to.isChat      = true;
    to.name        = "room";
    to.label       = "Room (other)";
    to.components  = {{"channel", "room"}};

    // A closed chat is entered first, and sent to as it is told entered
    client->forwardMessage(chat, message, to);
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeMessage(messageId, userIds[0], chatIds[0], false, date, makeTextMessage("hello")));
    prpl.verifyNoEvents();
    std::vector<std::map<std::string, std::string>> joins = takeJoinChatRequests();
    ASSERT_EQ(1u, joins.size());
    EXPECT_EQ(to.components, joins[0]);
    PurpleConversation *room = purple_conversation_new(PURPLE_CONV_TYPE_CHAT, other, "room");
    prpl.discardEvents();
    emitChatJoined(room);
    // Sent only once the protocol is done with the conversation, not from within "chat-joined"
    prpl.verifyNoEvents();
    while (g_main_context_iteration(nullptr, FALSE)) {}
    prpl.verifyEvents(ConversationSendEvent(PURPLE_CONV_TYPE_CHAT, other, "room",
                                            "<b>Forwarded from Gottfried Leibniz:</b>\nhello"));

    // Another room entered meanwhile is not taken for it; the same, in another case, is
    purple_conversation_destroy(room);
    prpl.discardEvents();
    client->forwardMessage(chat, message, to);
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeMessage(messageId, userIds[0], chatIds[0], false, date, makeTextMessage("again")));
    ASSERT_EQ(1u, takeJoinChatRequests().size());
    PurpleConversation *elsewhere = purple_conversation_new(PURPLE_CONV_TYPE_CHAT, other, "#other");
    prpl.discardEvents();
    emitChatJoined(elsewhere);
    while (g_main_context_iteration(nullptr, FALSE)) {}
    prpl.verifyNoEvents();
    room = purple_conversation_new(PURPLE_CONV_TYPE_CHAT, other, "Room");
    prpl.discardEvents();
    emitChatJoined(room);
    while (g_main_context_iteration(nullptr, FALSE)) {}
    prpl.verifyEvents(ConversationSendEvent(PURPLE_CONV_TYPE_CHAT, other, "Room",
                                            "<b>Forwarded from Gottfried Leibniz:</b>\nagain"));
    purple_conversation_destroy(elsewhere);
    purple_conversation_destroy(room);
    prpl.discardEvents();
    other->gc = nullptr;
}

// Only told, by serv_send_file's mock
static void otherSendFile(PurpleConnection *, const char *, const char *)
{
}

// A buddy's file goes by the protocol's buddy files, its conversation open or not, though its chats
// take none
TEST_F(MessageLinkTest, ForwardFileToBuddy)
{
    loginWithOneContact();
    PurpleTdClient *client = PurpleTdClient::findConnected(("+" + selfPhoneNumber).c_str());
    ASSERT_NE(nullptr, client);
    const ChatId    chat    = ChatId::fromString(std::to_string(chatIds[0]).c_str());
    const MessageId message = MessageId::fromString("1");

    PurplePluginProtocolInfo otherInfo = {};
    otherInfo.struct_size = sizeof(otherInfo);
    otherInfo.send_file   = otherSendFile;
    PurplePluginInfo otherPluginInfo = {};
    otherPluginInfo.extra_info       = &otherInfo;
    PurplePlugin otherPrpl = {};
    otherPrpl.info         = &otherPluginInfo;
    PurpleAccount   *other = otherAccount = purple_account_new("elsewhere", "prpl-other");
    PurpleConnection otherConnection = {};
    otherConnection.state   = PURPLE_CONNECTED;
    otherConnection.account = other;
    otherConnection.prpl    = &otherPrpl;
    other->gc = &otherConnection;
    PurpleTdClient::ForwardDestination to;
    to.accountName = "elsewhere";
    to.protocolId  = "prpl-other";
    to.name        = "friend";
    to.label       = "Friend (other)";

    for (bool open: {false, true}) {
        client->forwardMessage(chat, message, to);
        tgl.verifyRequest(getMessage(chatIds[0], messageId));
        tgl.reply(makeDocumentMessage(10000, "/path/video.mp4", true));
        prpl.verifyNoEvents();
        tgl.verifyRequest(getMessage(chatIds[0], messageId));
        tgl.reply(makeDocumentMessage(10000, "/path/video.mp4", true));
        if (!open)
            prpl.verifyEvents(
                NewConversationEvent(PURPLE_CONV_TYPE_IM, other, "friend"),
                ConversationSendEvent(PURPLE_CONV_TYPE_IM, other, "friend",
                                      "<b>Forwarded from Gottfried Leibniz:</b>\ncaption"),
                SendFileEvent(other, "friend", "/path/video.mp4")
            );
        else
            prpl.verifyEvents(
                ConversationSendEvent(PURPLE_CONV_TYPE_IM, other, "friend",
                                      "<b>Forwarded from Gottfried Leibniz:</b>\ncaption"),
                SendFileEvent(other, "friend", "/path/video.mp4")
            );
    }
    other->gc = nullptr;
}

#if PURPLE_VERSION_CHECK(2,14,0)
// Whether the other protocol's chats take files, as its prpl tells
static gboolean g_otherChatTakesFiles = TRUE;
static gboolean otherChatCanReceiveFile(PurpleConnection *, int)
{
    return g_otherChatTakesFiles;
}
// Only told, by serv_chat_send_file's mock
static void otherChatSendFile(PurpleConnection *, int, const char *)
{
}

TEST_F(MessageLinkTest, ForwardFileToChat)
{
    loginWithOneContact();
    PurpleTdClient *client = PurpleTdClient::findConnected(("+" + selfPhoneNumber).c_str());
    ASSERT_NE(nullptr, client);
    const ChatId    chat    = ChatId::fromString(std::to_string(chatIds[0]).c_str());
    const MessageId message = MessageId::fromString("1");

    // A protocol whose chats take files
    PurplePluginProtocolInfo otherInfo = {};
    otherInfo.struct_size           = sizeof(otherInfo);
    otherInfo.chat_send_file        = otherChatSendFile;
    otherInfo.chat_can_receive_file = otherChatCanReceiveFile;
    PurplePluginInfo otherPluginInfo = {};
    otherPluginInfo.extra_info       = &otherInfo;
    PurplePlugin otherPrpl = {};
    otherPrpl.info         = &otherPluginInfo;
    PurpleAccount   *other = otherAccount = purple_account_new("elsewhere", "prpl-other");
    PurpleConnection otherConnection = {};
    otherConnection.state   = PURPLE_CONNECTED;
    otherConnection.account = other;
    otherConnection.prpl    = &otherPrpl;
    other->gc = &otherConnection;
    PurpleTdClient::ForwardDestination to;
    to.accountName = "elsewhere";
    to.protocolId  = "prpl-other";
    to.isChat      = true;
    to.name        = "room";
    to.label       = "Room (other)";
    to.components  = {{"channel", "room"}};
    PurpleConversation *room = purple_conversation_new(PURPLE_CONV_TYPE_CHAT, other, "room");
    purple_conversation_get_chat_data(room)->id = 7;
    prpl.discardEvents();

    // Nothing until the file is fetched; then the caption, and the file into the chat by its id
    client->forwardMessage(chat, message, to);
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeDocumentMessage(10000, "/path/video.mp4", true));
    prpl.verifyNoEvents();
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeDocumentMessage(10000, "/path/video.mp4", true));
    prpl.verifyEvents(
        ConversationSendEvent(PURPLE_CONV_TYPE_CHAT, other, "room", "<b>Forwarded from Gottfried Leibniz:</b>\ncaption"),
        ChatSendFileEvent(other, 7, "/path/video.mp4")
    );

    // Left while the file is fetched: neither goes, it is said so, and the chat is not entered again
    client->forwardMessage(chat, message, to);
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeDocumentMessage(10000, "/path/video.mp4", true));
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    purple_conv_chat_left(purple_conversation_get_chat_data(room));
    tgl.reply(makeDocumentMessage(10000, "/path/video.mp4", true));
    prpl.verifyEvents(
        NewConversationEvent(PURPLE_CONV_TYPE_IM, account, purpleUserName(0)),
        ConversationWriteEvent(purpleUserName(0), purpleUserName(0),
                               "The message was not forwarded to Room (other): the chat is no longer open",
                               PURPLE_MESSAGE_ERROR, 0)
    );
    EXPECT_TRUE(takeJoinChatRequests().empty());
    purple_conversation_destroy(room);

    // A chat that takes no files gets neither, and it is said so
    room = purple_conversation_new(PURPLE_CONV_TYPE_CHAT, other, "room");
    prpl.discardEvents();
    g_otherChatTakesFiles = FALSE;
    client->forwardMessage(chat, message, to);
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeDocumentMessage(10000, "/path/video.mp4", true));
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), purpleUserName(0), "The message was not forwarded to Room (other): files cannot be sent there",
        PURPLE_MESSAGE_ERROR, 0
    ));
    tgl.verifyNoRequests();
    g_otherChatTakesFiles = TRUE;
    purple_conversation_destroy(room);
    prpl.discardEvents();
    other->gc = nullptr;
}
#endif

// Telegram's own links, handed to libpurple as by a web browser's handler for tg: links
class TelegramLinkTest: public CommTest {
protected:
    const int64_t messageId = 12 << 20;

    // As libpurple splits it
    static GHashTable *makeParams(std::initializer_list<std::pair<const char *, const char *>> pairs)
    {
        GHashTable *params = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
        for (const auto &pair: pairs)
            g_hash_table_insert(params, g_strdup(pair.first), g_strdup(pair.second));
        return params;
    }
    bool follow(const char *proto, const char *cmd, GHashTable *params)
    {
        bool taken = emitUriHandler(proto, cmd, params);
        if (params)
            g_hash_table_destroy(params);
        return taken;
    }
    object_ptr<messageLinkInfo> makeLinkInfo(int64_t chatId, object_ptr<message> message)
    {
        auto info = make_object<messageLinkInfo>();
        info->is_public_ = true;
        info->chat_id_   = chatId;
        info->message_   = std::move(message);
        return info;
    }
};

TEST_F(TelegramLinkTest, Post)
{
    loginWithOneContact();
    ASSERT_TRUE(follow("tg", "//resolve", makeParams({{"post", "12"}, {"domain", "contact"}})));
    const char *link = "tg://resolve?domain=contact&post=12";
    tgl.verifyRequest(getInternalLinkType(link));
    auto linkType  = make_object<internalLinkTypeMessage>();
    linkType->url_ = link;
    tgl.reply(std::move(linkType));
    tgl.verifyRequest(getMessageLinkInfo(link));
    tgl.reply(makeLinkInfo(chatIds[0], makeMessage(messageId, userIds[0], chatIds[0], false, 12345,
                                                   makeTextMessage("text"))));
    prpl.verifyEvents(NewConversationEvent(PURPLE_CONV_TYPE_IM, account, purpleUserName(0)),
                      PresentConversationEvent(purpleUserName(0)));
    tgl.verifyNoRequests();
}

TEST_F(TelegramLinkTest, Chat)
{
    loginWithOneContact();
    // The account named, which is not passed to TDLib
    ASSERT_TRUE(follow("tg", "//resolve",
                       makeParams({{"domain", "contact"}, {"account", ("%2B" + selfPhoneNumber).c_str()}})));
    tgl.verifyRequest(getInternalLinkType("tg://resolve?domain=contact"));
    auto linkType            = make_object<internalLinkTypePublicChat>();
    linkType->chat_username_ = "contact";
    tgl.reply(std::move(linkType));
    tgl.verifyRequest(searchPublicChat("contact"));
    tgl.reply(std::move(standardPrivateChat(0)->chat_));
    prpl.verifyEvents(NewConversationEvent(PURPLE_CONV_TYPE_IM, account, purpleUserName(0)),
                      PresentConversationEvent(purpleUserName(0)));
}

// A link inviting to a chat: the chat shown, if Telegram gives it, else joining it offered
TEST_F(TelegramLinkTest, Invitation)
{
    const std::string invite = "https://t.me/+AbCdEf_12";
    loginWithOneContact();
    auto followInvite = [&](int64_t chatId, bool joinRequest) {
        tgprpl_open_message_link(makeInviteActionLink(account, false, invite).c_str());
        tgl.verifyRequest(getInternalLinkType(invite));
        tgl.reply(make_object<internalLinkTypeChatInvite>(invite));
        tgl.verifyRequest(checkChatInviteLink(invite));
        auto info                   = make_object<chatInviteLinkInfo>();
        info->chat_id_              = chatId;
        info->title_                = "Group";
        info->creates_join_request_ = joinRequest;
        tgl.reply(std::move(info));
    };

    // One Telegram gives before joining is shown
    followInvite(chatIds[0], false);
    prpl.verifyEvents(NewConversationEvent(PURPLE_CONV_TYPE_IM, account, purpleUserName(0)),
                      PresentConversationEvent(purpleUserName(0)));

    // Else asked first: not joined on Cancel
    followInvite(0, false);
    prpl.verifyEvents(RequestActionEvent(connection, account, nullptr, nullptr, 2));
    prpl.requestedAction("_Cancel");
    tgl.verifyNoRequests();

    // Joined, or asked to, as the button says
    followInvite(0, false);
    prpl.verifyEvents(RequestActionEvent(connection, account, nullptr, nullptr, 2));
    prpl.requestedAction("_Join");
    tgl.verifyRequest(joinChatByInviteLink(invite));
    tgl.reply(makeError(400, "INVITE_HASH_EXPIRED"));
    prpl.discardEvents();
    followInvite(0, true);
    prpl.verifyEvents(RequestActionEvent(connection, account, nullptr, nullptr, 2));
    prpl.requestedAction("_Ask to join");
    tgl.verifyRequest(joinChatByInviteLink(invite));
    tgl.reply(makeError(400, "INVITE_HASH_EXPIRED"));
    prpl.discardEvents();

    // The notice's own link joins at once
    tgprpl_open_message_link(makeInviteActionLink(account, true, invite).c_str());
    tgl.verifyRequest(joinChatByInviteLink(invite));
    tgl.reply(makeError(400, "INVITE_HASH_EXPIRED"));
    prpl.discardEvents();
    tgl.verifyNoRequests();
}

TEST_F(TelegramLinkTest, NotFollowed)
{
    loginWithOneContact();
    // Not ours
    ASSERT_FALSE(follow("xmpp", "romeo@example.net", nullptr));
    // The account named is not connected
    ASSERT_TRUE(follow("tg", "//resolve", makeParams({{"domain", "contact"}, {"account", "%2B999"}})));
    tgl.verifyNoRequests();

    // Not a Telegram link, as TDLib has it; nor one that leads to a chat
    ASSERT_TRUE(follow("tg", "//nonsense", nullptr));
    tgl.verifyRequest(getInternalLinkType("tg://nonsense"));
    tgl.reply(makeError(404, "Not Found"));
    ASSERT_TRUE(follow("tg", "//settings", nullptr));
    tgl.verifyRequest(getInternalLinkType("tg://settings"));
    tgl.reply(make_object<internalLinkTypeSettings>());
    tgl.verifyNoRequests();
    prpl.verifyNoEvents();
}

TEST_F(TelegramLinkTest, LaterLinkWins)
{
    loginWithOneContact();
    // The first link's answer comes after the second was handed over: given up for that
    ASSERT_TRUE(follow("tg", "//resolve", makeParams({{"domain", "first"}})));
    uint64_t first = tgl.verifyRequest(getInternalLinkType("tg://resolve?domain=first"));
    ASSERT_TRUE(follow("tg", "//resolve", makeParams({{"domain", "contact"}})));
    uint64_t second = tgl.verifyRequest(getInternalLinkType("tg://resolve?domain=contact"));
    auto linkType            = make_object<internalLinkTypePublicChat>();
    linkType->chat_username_ = "first";
    tgl.reply(first, std::move(linkType));
    tgl.verifyNoRequests();
    linkType                 = make_object<internalLinkTypePublicChat>();
    linkType->chat_username_ = "contact";
    tgl.reply(second, std::move(linkType));
    tgl.verifyRequest(searchPublicChat("contact"));
}

#if TDLIB_API_RICH_MESSAGE
// A rich message's pictures, each linked to; clicked, the picture is fetched in the size the
// conversation shows a picture in, here the narrowest at least a thumbnail wide
TEST_F(MessageLinkTest, RichMessageMedia)
{
    purple_account_set_string(account, "media-size-threshold", "0.5");
    loginWithOneContact();
    auto makeRichMessage = [this]() {
        auto collage = make_object<pageBlockCollage>();
        for (int32_t base: {100, 200}) {
            auto photoBlock = make_object<pageBlockPhoto>();
            photoBlock->photo_ = make_object<photo>();
            for (int32_t width: {160, 800, 1254})
                photoBlock->photo_->sizes_.push_back(makePhotoSize(::makeFile(base + width / 400, 1000 * width),
                                                                   width, width));
            collage->blocks_.push_back(std::move(photoBlock));
        }
        auto rich = make_object<richMessage>();
        rich->blocks_.push_back(std::move(collage));
        auto content = make_object<messageRichMessage>();
        content->message_ = std::move(rich);
        return makeMessage(messageId, userIds[0], chatIds[0], false, date, std::move(content));
    };

    // Shown in the size within the limit, which is fetched; the bigger ones only when clicked
    tgl.update(make_object<updateNewMessage>(makeRichMessage()));
    prpl.verifyEvents(ServGotImEvent(
        connection, purpleUserName(0),
        "<a href=\"" + link() + "/r0\">[photo]</a> <a href=\"" + link() + "/r1\">[photo]</a>",
        PURPLE_MESSAGE_RECV, date
    ));
    tgl.verifyRequests({
        make_object<viewMessages>(chatIds[0], std::vector<int64_t>(1, messageId), nullptr, true),
        make_object<downloadFile>(100, 1, 0, 0, true),
        make_object<downloadFile>(200, 1, 0, 0, true)
    });

    tgprpl_open_message_link((link() + "/r1").c_str());
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeRichMessage());
    // Opened in its biggest size, 1254 wide, file 203, whatever the limit
    tgl.verifyRequest(downloadFile(203, 32, 0, 0, true));
    prpl.verifyEvents(ConversationWriteEvent(purpleUserName(0), purpleUserName(0), "Downloading photo",
                                             PURPLE_MESSAGE_SYSTEM, 0));
    tgl.reply(::makeFile(203, 1254000, "/path/photo.jpg"));
    prpl.verifyEvents(NotifyUriEvent("file:///path/photo.jpg"));
}
#endif

#if TDLIB_API_RICH_MESSAGE
// formatRichMessage numbers a rich message's media as it lays them out, and findRichMessageMedia
// finds one by that number, each by a walk of its own over the nested blocks: they must agree, or a
// click opens another file. Media numbered in the order they are written, in a list, a quote, a
// collage and details, nested.
TEST(RichMessageMediaTest, NumberedAlikeBothWays)
{
    int32_t nextId = 1;
    // Each medium captioned with its file's id, to tell which a link is on
    auto captionOf = [](int32_t fileId) {
        auto text    = make_object<richTextPlain>();
        text->text_  = "file" + std::to_string(fileId) + ".";
        auto caption = make_object<pageBlockCaption>();
        caption->text_ = std::move(text);
        return caption;
    };
    auto photoBlock = [&nextId, &captionOf]() {
        auto block = make_object<pageBlockPhoto>();
        block->photo_ = make_object<photo>();
        block->photo_->sizes_.push_back(makePhotoSize(makeFile(nextId, 1000), 320, 320));
        block->caption_ = captionOf(nextId++);
        return block;
    };
    auto videoBlock = [&nextId, &captionOf]() {
        auto block = make_object<pageBlockVideo>();
        block->video_ = make_object<video>();
        block->video_->video_ = makeFile(nextId, 1000);
        block->caption_ = captionOf(nextId++);
        return block;
    };

    auto rich = make_object<richMessage>();
    rich->blocks_.push_back(photoBlock());
    auto list = make_object<pageBlockList>();
    for (int i = 0; i < 2; i++) {
        auto item = make_object<pageBlockListItem>();
        item->label_ = std::to_string(i + 1);
        item->blocks_.push_back(photoBlock());
        item->blocks_.push_back(videoBlock());
        list->items_.push_back(std::move(item));
    }
    rich->blocks_.push_back(std::move(list));
    auto quote = make_object<pageBlockBlockQuote>();
    quote->blocks_.push_back(videoBlock());
    auto collage = make_object<pageBlockCollage>();
    collage->blocks_.push_back(photoBlock());
    collage->blocks_.push_back(videoBlock());
    quote->blocks_.push_back(std::move(collage));
    rich->blocks_.push_back(std::move(quote));
    auto details = make_object<pageBlockDetails>();
    details->blocks_.push_back(photoBlock());
    auto inner = make_object<pageBlockList>();
    auto item  = make_object<pageBlockListItem>();
    item->blocks_.push_back(videoBlock());
    inner->items_.push_back(std::move(item));
    details->blocks_.push_back(std::move(inner));
    rich->blocks_.push_back(std::move(details));
    rich->blocks_.push_back(videoBlock());
    const size_t count = nextId - 1;

    // Each medium linked as #n, n counting from 0 in the order the layout gives, the n+1st file's
    // caption after it
    std::string html = formatRichMessage(*rich, [](size_t index) { return "#" + std::to_string(index); });
    size_t at = 0;
    for (size_t n = 0; n < count; n++) {
        size_t found = html.find("\"#" + std::to_string(n) + "\"", at);
        ASSERT_NE(std::string::npos, found) << "Medium " << n << " not linked in order in " << html;
        size_t end = html.find("</a>", found);
        ASSERT_NE(std::string::npos, end);
        EXPECT_EQ(" file" + std::to_string(n + 1) + ".", html.substr(end + 4, 6 + std::to_string(n + 1).size()))
            << "Medium " << n << " in " << html;
        at = found;
    }
    EXPECT_EQ(std::string::npos, html.find("\"#" + std::to_string(count) + "\""));

    // ...and found by the same number, as the n+1st written
    for (size_t n = 0; n < count; n++) {
        std::string              description;
        const td::td_api::photo *photo = nullptr;
        const td::td_api::file  *file  = findRichMessageMedia(*rich, n, description, &photo, 0);
        ASSERT_NE(nullptr, file) << "Medium " << n << " not found";
        EXPECT_EQ(int32_t(n + 1), file->id_) << "Medium " << n;
    }
    std::string description;
    EXPECT_EQ(nullptr, findRichMessageMedia(*rich, count, description, nullptr, 0));
}
#endif

// A file of the content given, where the tests run, to be found what it is; removed with the test
class CheckedFileTest: public MessageLinkTest {
protected:
    std::string path;
    bool        marked = false; // the file system takes the marks of a file downloaded

    void TearDown() override
    {
        if (!path.empty())
            g_remove(path.c_str());
        MessageLinkTest::TearDown();
    }
    void writeFile(const std::string &name, const std::string &content)
    {
        gchar *directory = g_get_current_dir();
        path = std::string(directory) + "/" + name;
        g_free(directory);
        ASSERT_TRUE(g_file_set_contents(path.c_str(), content.data(), content.size(), nullptr));
        std::string error;
        marked = markDownload(path, "", error);
        // Written anew, for the marks to be only those of its opening
        ASSERT_EQ(0, g_remove(path.c_str()));
        ASSERT_TRUE(g_file_set_contents(path.c_str(), content.data(), content.size(), nullptr));
    }
    object_ptr<message> makeFileMessage(const std::string &name, const std::string &mimeType, int32_t size)
    {
        return makeMessage(messageId, userIds[0], chatIds[0], false, date,
                           makeMessageDocument(name, mimeType, ::makeFile(fileId, size, path), ""));
    }
    void showFileMessage(const std::string &name, const std::string &mimeType, int32_t size)
    {
        loginWithOneContact();
        tgl.update(make_object<updateNewMessage>(makeFileMessage(name, mimeType, size)));
        tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
        prpl.verifyEvents(ServGotImEvent(
            connection, purpleUserName(0),
            "<a href=\"" + link() + "\">" + name + " [" + mimeType + "]</a>",
            PURPLE_MESSAGE_RECV, date
        ));
    }
};

static const char PNG_START[] = "\x89PNG\r\n\x1a\n\0\0\0\rIHDR\0\0\0\1\0\0\0\1\x08\x06\0\0\0";

TEST_F(CheckedFileTest, OpenedOnSecondClick)
{
    writeFile("report.pdf", std::string(PNG_START, sizeof(PNG_START) - 1));
    if (!marked)
        GTEST_SKIP() << "The file system here takes no attributes of the user's";
    showFileMessage("report.pdf", "application/pdf", sizeof(PNG_START) - 1);

    // Not what it is said to be: not opened, but told why
    tgprpl_open_message_link(link().c_str());
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeFileMessage("report.pdf", "application/pdf", sizeof(PNG_START) - 1));
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), purpleUserName(0),
        "Not opening report.pdf [application/pdf]: seems to be image/png. "
        "Click its link again to open it anyway.",
        PURPLE_MESSAGE_NO_LOG, 0
    ));

    // Clicked again, opened after all
    tgprpl_open_message_link(link().c_str());
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeFileMessage("report.pdf", "application/pdf", sizeof(PNG_START) - 1));
    prpl.verifyEvents(NotifyUriEvent(makeFileUri(path)));
}

TEST_F(CheckedFileTest, SizeDiffers)
{
    writeFile("notes.txt", "Some text\n");
    if (!marked)
        GTEST_SKIP() << "The file system here takes no attributes of the user's";
    showFileMessage("notes.txt", "text/plain", 100);

    tgprpl_open_message_link(link().c_str());
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeFileMessage("notes.txt", "text/plain", 100));
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), purpleUserName(0),
        "Not opening notes.txt [text/plain]: said to be 100 bytes, but 10. Click its link again to open it anyway.",
        PURPLE_MESSAGE_NO_LOG, 0
    ));
}

TEST_F(CheckedFileTest, ProgramNeverOpened)
{
    const std::string script = "#!/bin/sh\necho hello\n";
    writeFile("invoice.pdf", script);
    if (!marked)
        GTEST_SKIP() << "The file system here takes no attributes of the user's";
    showFileMessage("invoice.pdf", "application/pdf", script.size());

    // A program said to be something else is not opened from its link, however often it is clicked
    for (int i = 0; i < 2; i++) {
        tgprpl_open_message_link(link().c_str());
        tgl.verifyRequest(getMessage(chatIds[0], messageId));
        tgl.reply(makeFileMessage("invoice.pdf", "application/pdf", script.size()));
        prpl.verifyEvents(ConversationWriteEvent(
            purpleUserName(0), purpleUserName(0),
            "Not opening invoice.pdf [application/pdf]: really a program (application/x-shellscript). "
            "It is at " + path,
            PURPLE_MESSAGE_NO_LOG, 0
        ));
    }
}

// Nor where the type it is said to be of is none the system knows, as most are on Windows
TEST_F(CheckedFileTest, ProgramOfUnknownTypeNeverOpened)
{
    const std::string program("MZ\x90\0\3\0\0\0\4\0\0\0\xff\xff\0\0", 16);
    writeFile("invoice.doc", program);
    FileFinding finding = inspectDownload(path, "application/x-no-such-document", program.size());
    EXPECT_TRUE(finding.disguised);
    EXPECT_EQ(0u, finding.note.find("really a program ("));
    // Said to be a program, or nothing in particular, it is only warned about
    for (const char *stated: {"application/x-msdownload", "application/vnd.microsoft.portable-executable",
                              "application/octet-stream", ""}) {
        finding = inspectDownload(path, stated, program.size());
        EXPECT_FALSE(finding.disguised) << stated;
        EXPECT_EQ(0u, finding.note.find("a program (")) << stated;
    }

    // A script, of whichever language the system tells it to be, is not taken for disguised
    const std::string script("#!/usr/bin/env python3\nprint(1)\n");
    writeFile("invoice.doc", script);
    finding = inspectDownload(path, "application/x-no-such-document", script.size());
    EXPECT_FALSE(finding.disguised);
    EXPECT_EQ(0u, finding.note.find("a program ("));
}

TEST_F(CheckedFileTest, MatchingOpenedAndMarked)
{
    writeFile("picture.png", std::string(PNG_START, sizeof(PNG_START) - 1));
    if (!marked)
        GTEST_SKIP() << "The file system here takes no attributes of the user's";
    showFileMessage("picture.png", "image/png", sizeof(PNG_START) - 1);

    tgprpl_open_message_link(link().c_str());
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeFileMessage("picture.png", "image/png", sizeof(PNG_START) - 1));
    prpl.verifyEvents(NotifyUriEvent(makeFileUri(path)));

    // Marked as come from elsewhere, where the system has attributes for that; the sender has no
    // public link to say
#if defined(HAVE_EXTATTR_SET_FILE)
    char    value[64];
    ssize_t length = extattr_get_file(path.c_str(), EXTATTR_NAMESPACE_USER, "xdg.publisher", value, sizeof(value));
    ASSERT_EQ("tdlib-purple", std::string(value, std::max<ssize_t>(length, 0)));
    EXPECT_GT(0, extattr_get_file(path.c_str(), EXTATTR_NAMESPACE_USER, "xdg.origin.url", value, sizeof(value)));
#elif defined(HAVE_SETXATTR) && !defined(__APPLE__)
    char    value[64];
    ssize_t length = getxattr(path.c_str(), "user.xdg.publisher", value, sizeof(value));
    ASSERT_EQ("tdlib-purple", std::string(value, std::max<ssize_t>(length, 0)));
    EXPECT_GT(0, getxattr(path.c_str(), "user.xdg.origin.url", value, sizeof(value)));
#endif
}

TEST_F(CheckedFileTest, NamedAsProgram)
{
    loginWithOneContact();

    // Told before it is downloaded
    tgl.update(make_object<updateNewMessage>(makeFileMessage("invoice.exe", "application/pdf", 10000)));
    tgl.verifyRequests({
        make_object<viewMessages>(chatIds[0], std::vector<int64_t>(1, messageId), nullptr, true),
        make_object<downloadFile>(fileId, 1, 0, 0, false)
    });
    prpl.verifyEvents(ServGotImEvent(
        connection, purpleUserName(0),
        "<a href=\"" + link() + "\">invoice.exe [application/pdf]</a> "
        "<i>(named .exe, as programs are)</i>",
        PURPLE_MESSAGE_RECV, date
    ));
}

#if defined(HAVE_EXTATTR_SET_FILE) || (defined(HAVE_SETXATTR) && !defined(__APPLE__))
TEST_F(CheckedFileTest, NotMarked)
{
    // A device takes no attributes of the user's; told once in the chat
    std::string error;
    ASSERT_FALSE(markDownload("/dev/null", "", error));
    loginWithOneContact();
    for (int64_t id = 1; id <= 2; id++) {
        tgprpl_open_message_link(("tdlib://%2B" + selfPhoneNumber + "/" + std::to_string(chatIds[0]) + "/" +
                                  std::to_string(id)).c_str());
        tgl.verifyRequest(getMessage(chatIds[0], id));
        tgl.reply(makeMessage(id, userIds[0], chatIds[0], false, date,
                              makeMessageDocument("null", "", ::makeFile(fileId, 0, "/dev/null"), "")));
        if (id == 1)
            prpl.verifyEvents(
                NewConversationEvent(PURPLE_CONV_TYPE_IM, account, purpleUserName(0)),
                ConversationWriteEvent(
                    purpleUserName(0), purpleUserName(0),
                    "Could not mark /dev/null as downloaded from elsewhere: " + error,
                    PURPLE_MESSAGE_SYSTEM, 0
                ),
                NotifyUriEvent("file:///dev/null")
            );
        else
            prpl.verifyEvents(NotifyUriEvent("file:///dev/null"));
    }
}
#endif

TEST_F(MessageLinkTest, ReplacedWhileFetched)
{
    purple_account_set_string(account, "media-size-threshold", "0.5");
    loginWithOneContact();
    tgl.update(make_object<updateNewMessage>(makeDocumentMessage(655360, "", false)));
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
    prpl.discardEvents();

    tgprpl_open_message_link(link().c_str());
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeDocumentMessage(655360, "", false));
    tgl.verifyRequest(downloadFile(fileId, 32, 0, 0, true));
    prpl.discardEvents();

    // Replaced by another file while the first comes: that one is not opened
    tgl.update(makeUpdateMessageContent(chatIds[0], messageId,
        makeMessageDocument("other.mp4", "video/mp4", ::makeFile(fileId + 1, 655360, "", "other"), "caption")));
    prpl.discardEvents();
    tgl.reply(makeFile(655360, "/path/video.mp4", true));
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), purpleUserName(0), "Could not open video.mp4 [video/mp4]: the file was replaced meanwhile",
        PURPLE_MESSAGE_SYSTEM, 0
    ));
    // The edit's own
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
}

// A picture is told by its content, and that all of it is there
TEST_F(MessageLinkTest, PictureWhole)
{
    // A start, a quantization table, a frame, and a scan with a zero after a 0xFF of its own, a restart
    // marker after one more 0xFF, and then the end
    const std::string jpeg("\xFF\xD8" "\xFF\xDB\x00\x03\x01" "\xFF\xFF\xC0\x00\x04\x08\x00"
                           "\xFF\xDA\x00\x03\x01" "\x12\xFF\x00\x34\xFF\xFF\xD0\x56" "\xFF\xD9", 29);
    EXPECT_TRUE(isWholePicture(jpeg));
    EXPECT_TRUE(isWholePicture(jpeg + "more"));
    for (size_t length = 0; length < jpeg.size(); length++)
        EXPECT_FALSE(isWholePicture(jpeg.substr(0, length))) << length;
    // The end right after the start, and a part said to be shorter than its own length
    EXPECT_FALSE(isWholePicture(std::string("\xFF\xD8\xFF\xD9", 4)));
    EXPECT_FALSE(isWholePicture(std::string("\xFF\xD8\xFF\xDB\x00\x01\xFF\xD9", 8)));

    gchar *data = nullptr;
    gsize  size = 0;
    ASSERT_TRUE(g_file_get_contents((std::string(TEST_SOURCE_DIR) + "/test.webp").c_str(), &data, &size, nullptr));
    const std::string webp(data, size);
    g_free(data);
    EXPECT_TRUE(isWholePicture(webp));
    EXPECT_FALSE(isWholePicture(webp.substr(0, size / 2)));
    EXPECT_FALSE(isWholePicture(webp.substr(0, size - 1)));
    // Only said to be one; with no picture in it; and with a part longer than the whole
    EXPECT_FALSE(isWholePicture(std::string("RIFF\0\0\0\0WEBP<html></html>", 25)));
    EXPECT_FALSE(isWholePicture(std::string("RIFF\4\0\0\0WEBP", 12)));
    EXPECT_FALSE(isWholePicture(std::string("RIFF\xE\0\0\0WEBPEXIF\2\0\0\0ab", 22)));
    EXPECT_FALSE(isWholePicture(std::string("RIFF\xE\0\0\0WEBPVP8 \4\0\0\0ab", 22)));
    EXPECT_TRUE(isWholePicture(std::string("RIFF\xE\0\0\0WEBPVP8 \2\0\0\0ab", 22)));
    EXPECT_FALSE(isWholePicture("<html><body>Not found</body></html>"));

    // A header, a picture in two parts, and the end, each with a checksum
    const std::string signature("\x89PNG\r\n\x1A\n");
    const std::string header("\0\0\0\2IHDRabCRC1", 14);
    const std::string picture("\0\0\0\1IDATaCRC2\0\0\0\1IDATbCRC3", 26);
    const std::string end("\0\0\0\0IENDCRC4", 12);
    const std::string png = signature + header + picture + end;
    EXPECT_TRUE(isWholePicture(png));
    EXPECT_TRUE(isWholePicture(png + "more"));
    for (size_t length = 0; length < png.size(); length++)
        EXPECT_FALSE(isWholePicture(png.substr(0, length))) << length;
    // With no picture, with no header, and with a part longer than the whole
    EXPECT_FALSE(isWholePicture(signature + header + end));
    EXPECT_FALSE(isWholePicture(signature + picture + end));
    EXPECT_FALSE(isWholePicture(signature + header + std::string("\xFF\xFF\xFF\xFFIDATa", 9) + end));
}

// A contact's picture that is none is not given to Pidgin, and one that comes later is
TEST_F(MessageLinkTest, ProfilePhotoNotPicture)
{
    const std::string iconPath = std::string(TEST_SOURCE_DIR) + "/test.webp";
    loginWithOneContact();
    auto update = standardUpdateUser(0);
    update->user_->profile_photo_ = makeProfilePhoto(700, ::makeFile(41, 1000, __FILE__), ::makeFile(42, 100000));
    tgl.update(std::move(update));
    prpl.verifyNoEvents();

    update = standardUpdateUser(0);
    update->user_->profile_photo_ = makeProfilePhoto(701, ::makeFile(43, 1000, iconPath), ::makeFile(44, 100000));
    tgl.update(std::move(update));
    gchar *data = nullptr;
    gsize  size = 0;
    ASSERT_TRUE(g_file_get_contents(iconPath.c_str(), &data, &size, nullptr));
    prpl.verifyEvents(SetUserPhotoEvent(account, purpleUserName(0), data, size));
    g_free(data);
}

// A contact's information shows their picture, small, linked to it at its full size, and links to
// their earlier ones; each is fetched when clicked, unless TDLib has it
TEST_F(MessageLinkTest, ProfilePhotos)
{
    const std::string iconPath  = std::string(TEST_SOURCE_DIR) + "/test.webp";
    const int64_t     currentId = 700;
    const int64_t     earlierId = 600;
    const int32_t     smallId   = 41;
    const int32_t     bigId     = 42;
    const int32_t     oldId     = 43;
    const int32_t     added     = 1000000000;
    loginWithOneContact();

    auto update = standardUpdateUser(0);
    update->user_->profile_photo_ = makeProfilePhoto(currentId, ::makeFile(smallId, 1000, iconPath),
                                                     ::makeFile(bigId, 100000));
    tgl.update(std::move(update));
    gchar *data = nullptr;
    gsize  size = 0;
    ASSERT_TRUE(g_file_get_contents(iconPath.c_str(), &data, &size, nullptr));
    prpl.verifyEvents(SetUserPhotoEvent(account, purpleUserName(0), data, size));
    g_free(data);

    auto makePhotos = [&]() {
        std::vector<object_ptr<chatPhoto>> photos;
        for (int64_t id: {currentId, earlierId}) {
            std::vector<object_ptr<photoSize>> sizes;
            sizes.push_back(makePhotoSize(::makeFile(id == currentId ? smallId : oldId - 10, 1000), 160, 160));
            sizes.push_back(makePhotoSize(::makeFile(id == currentId ? bigId : oldId, 80000), 640, 640));
            photos.push_back(makeChatPhoto(id, added, std::move(sizes)));
        }
        return makeChatPhotos(std::move(photos));
    };
    pluginInfo().get_info(connection, purpleUserName(0).c_str());
    tgl.verifyRequest(*makeGetUserProfilePhotos(userIds[0], 0, 100));
    tgl.reply(makePhotos());

    const std::string userLink    = "tdlib://%2B" + selfPhoneNumber + "/user/" + std::to_string(userIds[0]);
    const std::string photoLink   = userLink + "/" + std::to_string(currentId);
    const std::string earlierLink = userLink + "/" + std::to_string(earlierId);
    time_t    addedTime = added;
    struct tm local;
    ASSERT_NE(nullptr, localtime_r(&addedTime, &local));
    std::string date = purple_date_format_long(&local);
    // Offline since the epoch, as the standard user is
    time_t    epoch = 0;
    ASSERT_NE(nullptr, localtime_r(&epoch, &local));
    std::string lastOnline = purple_date_format_long(&local);
    prpl.verifyEvents(NotifyUserInfoEvent(
        purpleUserName(0),
        "<a href=\"" + photoLink + "\"><img id=\"" + std::to_string(getLastImgstoreId()) + "\"><br>"
        "Full size, purple_str_size_to_units</a>\n"
        "Earlier pictures: <a href=\"" + earlierLink + "\">" + date + ", purple_str_size_to_units</a>\n"
        "First name: " + userFirstNames[0] + "\n"
        "Last name: " + userLastNames[0] + "\n"
        "Phone number: " + userPhones[0] + "\n"
        "Last online: " + lastOnline + "\n"
        "Internal id: " + purpleUserName(0) + "\n"
    ));

    // The current one, not here yet: downloaded, then opened
    tgprpl_open_message_link(photoLink.c_str());
    tgl.verifyRequest(downloadFile(bigId, 32, 0, 0, true));
    tgl.reply(::makeFile(bigId, 100000, "/path/big.jpg"));
    prpl.verifyEvents(NotifyUriEvent("file:///path/big.jpg"));

    // The same said next to its link; with no opener to tell how it ended, nothing at the end
    auto said = std::make_shared<Said>();
    tgprpl_open_message_link(photoLink.c_str(), std::make_shared<RecordedProgress>(said));
    tgl.verifyRequest(downloadFile(bigId, 32, 0, 0, true));
    EXPECT_EQ(Said({"Downloading…"}), *said);
    tgl.reply(::makeFile(bigId, 100000, "/path/big.jpg"));
    EXPECT_EQ(Said({"Downloading…", "Launching the viewer…", "gone"}), *said);
    prpl.verifyEvents(NotifyUriEvent("file:///path/big.jpg"));

    // An earlier one, found in the list as it is now; TDLib has it already
    tgprpl_open_message_link(earlierLink.c_str());
    tgl.verifyRequest(*makeGetUserProfilePhotos(userIds[0], 0, 100));
    auto photos = makePhotos();
    photos->photos_[1]->sizes_[1]->photo_ = ::makeFile(oldId, 80000, "/path/old.jpg");
    tgl.reply(std::move(photos));
    prpl.verifyEvents(NotifyUriEvent("file:///path/old.jpg"));

    // One they no longer have: nothing opened, nor downloaded
    tgprpl_open_message_link((userLink + "/599").c_str());
    tgl.verifyRequest(*makeGetUserProfilePhotos(userIds[0], 0, 100));
    tgl.reply(makePhotos());
    tgl.verifyNoRequests();
    prpl.verifyNoEvents();

    // Telegram not answering in time: nothing opened either, and the late answer let be
    tgprpl_open_message_link(earlierLink.c_str());
    tgl.verifyRequest(*makeGetUserProfilePhotos(userIds[0], 0, 100));
    runTimeouts();
    tgl.reply(makePhotos());
    tgl.verifyNoRequests();
    prpl.verifyNoEvents();
}

// From our own name in a chat, which is our alias, as from the account's in the list of its members
TEST_F(MessageLinkTest, OwnInfoByAlias)
{
    loginWithOneContact();
    // Offline since the epoch, as the standard user is
    time_t    epoch = 0;
    struct tm local;
    ASSERT_NE(nullptr, localtime_r(&epoch, &local));
    std::string lastOnline = purple_date_format_long(&local);
    for (const std::string &name: {selfFirstName + " " + selfLastName, "+" + selfPhoneNumber}) {
        pluginInfo().get_info(connection, name.c_str());
        tgl.verifyRequest(*makeGetUserProfilePhotos(selfId, 0, 100));
        tgl.reply(makeChatPhotos({}));
        prpl.verifyEvents(NotifyUserInfoEvent(name, "First name: " + selfFirstName + "\nLast name: " + selfLastName +
                                                    "\nPhone number: " + selfPhoneNumber + "\nLast online: " + lastOnline +
                                                    "\nInternal id: id" + std::to_string(selfId) + "\n"));
    }
    // Asked about while someone else takes the name for a username: about us all the same
    const std::string alias = "Alice";
    purple_account_set_alias(account, alias.c_str());
    prpl.discardEvents();
    pluginInfo().get_info(connection, alias.c_str());
    tgl.verifyRequest(*makeGetUserProfilePhotos(selfId, 0, 100));
    auto alice = makeUser(1001, "Another", "", "", make_object<userStatusOffline>());
    alice->usernames_                     = make_object<usernames>();
    alice->usernames_->editable_username_ = alias;
    alice->usernames_->active_usernames_.push_back(alias);
    tgl.update(make_object<updateUser>(std::move(alice)));
    prpl.discardEvents();
    tgl.reply(makeChatPhotos({}));
    prpl.verifyEvents(NotifyUserInfoEvent(alias, "First name: " + selfFirstName + "\nLast name: " + selfLastName +
                                                 "\nPhone number: " + selfPhoneNumber + "\nLast online: " + lastOnline +
                                                 "\nInternal id: id" + std::to_string(selfId) + "\n"));
    // An alias that reads as an id is not one of ours: it may be a buddy's not known yet
    purple_account_set_alias(account, "id102");
    prpl.discardEvents();
    pluginInfo().get_info(connection, "id102");
    tgl.verifyNoRequests();
    prpl.verifyEvents(NotifyUserInfoEvent("id102", "User not found: \n"));
    // Another's is no one's
    pluginInfo().get_info(connection, "No One");
    tgl.verifyNoRequests();
    prpl.verifyEvents(NotifyUserInfoEvent("No One", "User not found: \n"));
}

// Their current picture, not here yet, as it is not for one who is not a buddy, or still coming in
// the background: downloaded small for the window, while the earlier ones are asked for; a contact's
// icon with it. One they have replaced meanwhile is not shown.
TEST_F(MessageLinkTest, ProfilePhotoDownloadedForInfo)
{
    const std::string iconPath  = std::string(TEST_SOURCE_DIR) + "/test.webp";
    const int64_t     currentId = 700;
    const int64_t     newId     = 800;
    const int32_t     smallId   = 41;
    const int32_t     bigId     = 42;
    const int32_t     newSmallId = 51;
    const int32_t     newBigId   = 52;
    loginWithOneContact();

    // Being downloaded already, so not asked for again in the background
    auto small = ::makeFile(smallId, 1000);
    small->local_->is_downloading_active_ = true;
    auto update = standardUpdateUser(0);
    update->user_->profile_photo_ = makeProfilePhoto(currentId, std::move(small), ::makeFile(bigId, 100000));
    tgl.update(std::move(update));
    tgl.verifyNoRequests();
    prpl.discardEvents();

    pluginInfo().get_info(connection, purpleUserName(0).c_str());
    std::vector<uint64_t> requestIds = tgl.verifyRequests({
        makeDownloadFileRequest(smallId, 32, true),
        makeGetUserProfilePhotos(userIds[0], 0, 100)
    });
    tgl.reply(requestIds[1], makeChatPhotos({}));
    // Not shown until the picture is here
    prpl.verifyNoEvents();
    tgl.reply(requestIds[0], ::makeFile(smallId, 1000, iconPath));

    const std::string userLink = "tdlib://%2B" + selfPhoneNumber + "/user/" + std::to_string(userIds[0]) + "/";
    time_t    epoch = 0;
    struct tm local;
    ASSERT_NE(nullptr, localtime_r(&epoch, &local));
    std::string lastOnline = purple_date_format_long(&local);
    std::string rest = "First name: " + userFirstNames[0] + "\n"
                       "Last name: " + userLastNames[0] + "\n"
                       "Phone number: " + userPhones[0] + "\n"
                       "Last online: " + lastOnline + "\n"
                       "Internal id: " + purpleUserName(0) + "\n";
    gchar *data = nullptr;
    gsize  size = 0;
    ASSERT_TRUE(g_file_get_contents(iconPath.c_str(), &data, &size, nullptr));
    prpl.verifyEvents(
        SetUserPhotoEvent(account, purpleUserName(0), data, size),
        NotifyUserInfoEvent(
            purpleUserName(0),
            "<a href=\"" + userLink + std::to_string(currentId) + "\"><img id=\"" +
            std::to_string(getLastImgstoreId()) + "\"><br>Full size, purple_str_size_to_units</a>\n" + rest
        )
    );
    g_free(data);

    // Replaced while its download is under way: the old one is not taken for the new
    update = standardUpdateUser(0);
    update->user_->profile_photo_ = makeProfilePhoto(currentId, ::makeFile(smallId, 1000), ::makeFile(bigId, 100000));
    update->user_->profile_photo_->small_->local_->is_downloading_active_ = true;
    tgl.update(std::move(update));
    prpl.discardEvents();
    pluginInfo().get_info(connection, purpleUserName(0).c_str());
    requestIds = tgl.verifyRequests({
        makeDownloadFileRequest(smallId, 32, true),
        makeGetUserProfilePhotos(userIds[0], 0, 100)
    });
    tgl.reply(requestIds[1], makeChatPhotos({}));
    update = standardUpdateUser(0);
    update->user_->profile_photo_ = makeProfilePhoto(newId, ::makeFile(newSmallId, 1000), ::makeFile(newBigId, 100000));
    update->user_->profile_photo_->small_->local_->is_downloading_active_ = true;
    tgl.update(std::move(update));
    prpl.discardEvents();
    tgl.reply(requestIds[0], ::makeFile(smallId, 1000, iconPath));
    prpl.verifyEvents(NotifyUserInfoEvent(
        purpleUserName(0),
        "<a href=\"" + userLink + std::to_string(newId) + "\">Full size, purple_str_size_to_units</a>\n" + rest
    ));
}

// The window of what is known of a conversation and of its messages of each kind, as Pidgin shows it
class ConversationInfoTest: public MessageLinkTest {
protected:
    void SetUp() override
    {
        MessageLinkTest::SetUp();
        setInfoWindowsUnseen(true);
    }
    void TearDown() override
    {
        closeInfoWindow(windowKey());
        setInfoWindowsUnseen(false);
        MessageLinkTest::TearDown();
    }
    std::string windowKey() { return "+" + selfPhoneNumber + "/" + std::to_string(chatIds[0]); }
};

TEST_F(ConversationInfoTest, FromMenu)
{
    if (!canShowInfoWindows())
        GTEST_SKIP() << "Built without Pidgin, which has the window";
    loginWithOneContact();
    PurpleBuddy *buddy = purple_find_buddy(account, purpleUserName(0).c_str());
    ASSERT_NE(nullptr, buddy);
    GList *actions = pluginInfo().blist_node_menu(&buddy->node);
    nodeMenuAction(&buddy->node, actions, "Media, files and links…");
    g_list_free_full(actions, (GDestroyNotify)purple_menu_action_free);

    // The first tab at once, with their earlier pictures; how many there are of each kind
    std::vector<uint64_t> requestIds = tgl.verifyRequests({
        makeGetUserProfilePhotos(userIds[0], 0, 100),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterPhotoAndVideo>()),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterDocument>()),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterUrl>()),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterAudio>()),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterVoiceAndVideoNote>()),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterAnimation>())
    });
    InfoWindowRef window = findInfoWindow(windowKey());
    ASSERT_NE(nullptr, window);
    EXPECT_EQ("Asking Telegram…", getInfoTabText(window, 0));
    tgl.reply(requestIds[0], makeChatPhotos({}));
    time_t    epoch = 0;
    struct tm local;
    ASSERT_NE(nullptr, localtime_r(&epoch, &local));
    EXPECT_EQ("First name: " + userFirstNames[0] + "<br>Last name: " + userLastNames[0] + "<br>"
              "Phone number: " + userPhones[0] + "<br>Last online: " + purple_date_format_long(&local) + "<br>"
              "Internal id: " + purpleUserName(0) + "<br>",
              getInfoTabText(window, 0));
    tgl.reply(requestIds[2], make_object<count>(2));
    EXPECT_EQ("Files (2)", getInfoTabTitle(window, 2));
    EXPECT_EQ("Photos and videos", getInfoTabTitle(window, 1));

    // A tab filled when chosen: the newest of its kind, linked to as in the conversation
    chooseInfoTab(window, 2);
    tgl.verifyRequest(*makeSearchChatMessages(chatIds[0], 100, make_object<searchMessagesFilterDocument>()));
    std::vector<object_ptr<message>> found;
    found.push_back(makeMessage(messageId, userIds[0], chatIds[0], false, date,
                                makeMessageDocument("notes.txt", "text/plain", ::makeFile(fileId, 10), "1<2")));
    tgl.reply(makeFoundChatMessages(2, std::move(found)));
    time_t sent = date;
    ASSERT_NE(nullptr, localtime_r(&sent, &local));
    EXPECT_EQ("<b>" + std::string(purple_date_format_long(&local)) + "</b> " + userFirstNames[0] + " " +
              userLastNames[0] + ": <a href=\"" + link() + "\">notes.txt [text/plain]</a> 1&lt;2<br>"
              "<br><i>The newest 1 of 2.</i>",
              getInfoTabText(window, 2));

    // The links in its messages
    chooseInfoTab(window, 3);
    tgl.verifyRequest(*makeSearchChatMessages(chatIds[0], 100, make_object<searchMessagesFilterUrl>()));
    auto text = makeTextMessage("see https://example.org");
    text->text_->entities_.push_back(makeTextEntity(4, 19, make_object<textEntityTypeUrl>()));
    found.clear();
    found.push_back(makeMessage(messageId, userIds[0], chatIds[0], false, date, std::move(text)));
    tgl.reply(makeFoundChatMessages(1, std::move(found)));
    EXPECT_EQ("<b>" + std::string(purple_date_format_long(&local)) + "</b> " + userFirstNames[0] + " " +
              userLastNames[0] + ": <a href=\"https://example.org\">https://example.org</a><br>",
              getInfoTabText(window, 3));

    // Telegram failing, the tab says so, and chosen again, it asks again
    chooseInfoTab(window, 4);
    tgl.verifyRequest(*makeSearchChatMessages(chatIds[0], 100, make_object<searchMessagesFilterAudio>()));
    tgl.reply(makeError(500, "Internal error"));
    EXPECT_NE("Asking Telegram…", getInfoTabText(window, 4));
    chooseInfoTab(window, 4);
    tgl.verifyRequest(*makeSearchChatMessages(chatIds[0], 100, make_object<searchMessagesFilterAudio>()));
    tgl.reply(makeFoundChatMessages(0, {}));
    EXPECT_EQ("None.", getInfoTabText(window, 4));

    // Asked for again, as by "Get Info", the window is brought up rather than opened anew, and
    // Pidgin's own, saying "Retrieving...", is closed
    pluginInfo().get_info(connection, purpleUserName(0).c_str());
    tgl.verifyNoRequests();
    prpl.verifyEvents(NotifyUserInfoEvent(purpleUserName(0), ""), NotifyCloseEvent(PURPLE_NOTIFY_USERINFO));
}

// Libpurple does away with the pictures the window shows before it unloads plugins
TEST_F(ConversationInfoTest, ClosedOnQuitting)
{
    if (!canShowInfoWindows())
        GTEST_SKIP() << "Built without Pidgin, which has the window";
    loginWithOneContact();
    PurpleBuddy *buddy = purple_find_buddy(account, purpleUserName(0).c_str());
    ASSERT_NE(nullptr, buddy);
    GList *actions = pluginInfo().blist_node_menu(&buddy->node);
    nodeMenuAction(&buddy->node, actions, "Media, files and links…");
    g_list_free_full(actions, (GDestroyNotify)purple_menu_action_free);
    tgl.verifyRequests({
        makeGetUserProfilePhotos(userIds[0], 0, 100),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterPhotoAndVideo>()),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterDocument>()),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterUrl>()),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterAudio>()),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterVoiceAndVideoNote>()),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterAnimation>())
    });
    ASSERT_NE(nullptr, findInfoWindow(windowKey()));

    emitSignal("quitting");
    EXPECT_EQ(nullptr, findInfoWindow(windowKey()));
}

// Each photo over its line, in the size TDLib has as big as a preview; one it has not fetched, as
// the conversation fetches it, and shown once here
TEST_F(ConversationInfoTest, PhotoPreviews)
{
    if (!canShowInfoWindows())
        GTEST_SKIP() << "Built without Pidgin, which has the window";
    loginWithOneContact();
    pluginInfo().get_info(connection, purpleUserName(0).c_str());
    tgl.verifyRequests({
        makeGetUserProfilePhotos(userIds[0], 0, 100),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterPhotoAndVideo>()),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterDocument>()),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterUrl>()),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterAudio>()),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterVoiceAndVideoNote>()),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterAnimation>())
    });
    InfoWindowRef window = findInfoWindow(windowKey());
    ASSERT_NE(nullptr, window);
    prpl.discardEvents();

    const std::string picture   = TEST_SOURCE_DIR "/test.webp";
    const int64_t     otherId   = messageId + (1 << 20);
    const int32_t     otherFile = fileId + 1;
    const int64_t     smallId   = messageId + (2 << 20);
    chooseInfoTab(window, 1);
    tgl.verifyRequest(*makeSearchChatMessages(chatIds[0], 100, make_object<searchMessagesFilterPhotoAndVideo>()));
    std::vector<object_ptr<photoSize>> sizes;
    sizes.push_back(makePhotoSize(::makeFile(fileId, 1000, picture), 320, 240));
    sizes.push_back(makePhotoSize(::makeFile(fileId + 2, 100000), 1280, 960));
    std::vector<object_ptr<message>> found;
    found.push_back(makeMessage(messageId, userIds[0], chatIds[0], false, date,
                                makeMessagePhoto(makePhotoWithSizes(std::move(sizes)), makeFormattedText(""),
                                                 false, false, false)));
    sizes.clear();
    sizes.push_back(makePhotoSize(::makeFile(otherFile, 1000), 320, 240));
    found.push_back(makeMessage(otherId, userIds[0], chatIds[0], false, date,
                                makeMessagePhoto(makePhotoWithSizes(std::move(sizes)), makeFormattedText(""),
                                                 false, false, false)));
    // Only a smaller size here, which is shown at once rather than a bigger fetched
    sizes.clear();
    sizes.push_back(makePhotoSize(::makeFile(fileId + 3, 100, picture), 90, 68));
    sizes.push_back(makePhotoSize(::makeFile(fileId + 4, 100000), 1280, 960));
    found.push_back(makeMessage(smallId, userIds[0], chatIds[0], false, date,
                                makeMessagePhoto(makePhotoWithSizes(std::move(sizes)), makeFormattedText(""),
                                                 false, false, false)));
    tgl.reply(makeFoundChatMessages(3, std::move(found)));
    tgl.verifyRequest(downloadFile(otherFile, 1, 0, 0, true));

    time_t    sent = date;
    struct tm local;
    ASSERT_NE(nullptr, localtime_r(&sent, &local));
    std::string otherLink = "tdlib://%2B" + selfPhoneNumber + "/" + std::to_string(chatIds[0]) + "/" +
                            std::to_string(otherId);
    // A photo in several sizes, a link to each, as under it in the conversation; in one, that
    auto line = [&](const std::string &link, const std::vector<std::string> &sizes) {
        std::string text;
        if (sizes.size() == 1)
            text = "<a href=\"" + link + "\">photo [" + sizes[0] + ", purple_str_size_to_units]</a>";
        else {
            text = "photo: ";
            for (size_t i = 0; i < sizes.size(); i++)
                text += std::string(i ? " · " : "") + "<a href=\"" + link + "/pwhatever\">" + sizes[i] +
                        ", purple_str_size_to_units</a>";
        }
        return "<b>" + std::string(purple_date_format_long(&local)) + "</b> " + userFirstNames[0] + " " +
               userLastNames[0] + ": " + text + "<br>";
    };
    auto image = [](const std::string &link, int id) {
        return "<a href=\"" + link + "\"><img id=\"" + std::to_string(id) + "\"></a><br>";
    };
    std::string smallLink = "tdlib://%2B" + selfPhoneNumber + "/" + std::to_string(chatIds[0]) + "/" +
                            std::to_string(smallId);
    int first = getLastImgstoreId() - 1;
    const std::string first1 = line(link(), {"320×240", "1280×960"});
    const std::string other  = line(otherLink, {"320×240"});
    const std::string small  = line(smallLink, {"90×68", "1280×960"});
    EXPECT_EQ(image(link(), first) + first1 + other + image(smallLink, first + 1) + small, getInfoTabText(window, 1));

    tgl.reply(::makeFile(otherFile, 1000, picture));
    EXPECT_EQ(image(link(), first + 2) + first1 + image(otherLink, first + 3) + other + image(smallLink, first + 4) +
              small, getInfoTabText(window, 1));
    tgl.verifyNoRequests();
}

// A document has a picture only once downloaded: the thumbnail that came with it, if here, or else
// one the desktop's thumbnailers make; nothing is fetched for it
TEST_F(ConversationInfoTest, DocumentPreviews)
{
    if (!canShowInfoWindows())
        GTEST_SKIP() << "Built without Pidgin, which has the window";
    gchar *dir = g_dir_make_tmp("info-preview-XXXXXX", nullptr);
    ASSERT_NE(nullptr, dir);
    const std::string directory    = dir;
    const std::string thumbnailers = directory + "/thumbnailers";
    const std::string notes        = directory + "/notes.txt";
    const std::string thumbnailer  = thumbnailers + "/copying.thumbnailer";
    const std::string downloaded   = directory + "/picture.png";
    g_free(dir);
    g_mkdir(thumbnailers.c_str(), 0755);
    ASSERT_TRUE(g_file_set_contents(notes.c_str(), "Notes\n", -1, nullptr));
    ASSERT_TRUE(g_file_set_contents(downloaded.c_str(), "PNG", -1, nullptr));
    ASSERT_TRUE(g_file_set_contents(thumbnailer.c_str(),
                                    "[Thumbnailer Entry]\nExec=cp %i %o\nMimeType=text/plain;application/octet-stream;\n",
                                    -1, nullptr));
    setThumbnailerDirectories({thumbnailers});

    loginWithOneContact();
    pluginInfo().get_info(connection, purpleUserName(0).c_str());
    tgl.verifyRequests({
        makeGetUserProfilePhotos(userIds[0], 0, 100),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterPhotoAndVideo>()),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterDocument>()),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterUrl>()),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterAudio>()),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterVoiceAndVideoNote>()),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterAnimation>())
    });
    InfoWindowRef window = findInfoWindow(windowKey());
    ASSERT_NE(nullptr, window);
    prpl.discardEvents();

    const std::string picture = TEST_SOURCE_DIR "/test.webp";
    std::vector<int64_t> ids;
    std::vector<std::string> links;
    for (int64_t i = 0; i < 3; i++) {
        ids.push_back(messageId + (i << 20));
        links.push_back("tdlib://%2B" + selfPhoneNumber + "/" + std::to_string(chatIds[0]) + "/" +
                        std::to_string(ids.back()));
    }
    chooseInfoTab(window, 2);
    tgl.verifyRequest(*makeSearchChatMessages(chatIds[0], 100, make_object<searchMessagesFilterDocument>()));
    std::vector<object_ptr<message>> found;
    auto withThumbnail = makeMessageDocument("picture.png", "image/png", ::makeFile(fileId, 3, downloaded), "");
    withThumbnail->document_->thumbnail_ = makeThumbnail(make_object<thumbnailFormatJpeg>(), 90, 60,
                                                         ::makeFile(fileId + 1, 100, picture));
    found.push_back(makeMessage(ids[0], userIds[0], chatIds[0], false, date, std::move(withThumbnail)));
    found.push_back(makeMessage(ids[1], userIds[0], chatIds[0], false, date,
                                makeMessageDocument("notes.txt", "text/plain", ::makeFile(fileId + 2, 6, notes), "")));
    found.push_back(makeMessage(ids[2], userIds[0], chatIds[0], false, date,
                                makeMessageDocument("other.pdf", "application/pdf", ::makeFile(fileId + 3, 6), "")));
    tgl.reply(makeFoundChatMessages(3, std::move(found)));
    tgl.verifyNoRequests();

    time_t    sent = date;
    struct tm local;
    ASSERT_NE(nullptr, localtime_r(&sent, &local));
    auto line = [&](size_t i, const std::string &name) {
        return "<b>" + std::string(purple_date_format_long(&local)) + "</b> " + userFirstNames[0] + " " +
               userLastNames[0] + ": <a href=\"" + links[i] + "\">" + name + "</a><br>";
    };
    auto image = [&](size_t i, int id) {
        return "<a href=\"" + links[i] + "\"><img id=\"" + std::to_string(id) + "\"></a><br>";
    };
    int first = getLastImgstoreId();
    EXPECT_EQ(image(0, first) + line(0, "picture.png [image/png]") + line(1, "notes.txt [text/plain]") +
              line(2, "other.pdf [application/pdf]"), getInfoTabText(window, 2));

    // Deleted meanwhile, the first has none as the tab is filled again
    g_unlink(downloaded.c_str());
    std::string shown = getInfoTabText(window, 2);
    for (int i = 0; (i < 1000) && (getInfoTabText(window, 2) == shown); i++)
        g_main_context_iteration(nullptr, TRUE);
    EXPECT_EQ(line(0, "picture.png [image/png]") + image(1, first + 1) + line(1, "notes.txt [text/plain]") +
              line(2, "other.pdf [application/pdf]"),
              getInfoTabText(window, 2));
    PurpleStoredImage *made = purple_imgstore_find_by_id(first + 1);
    ASSERT_NE(nullptr, made);
    EXPECT_EQ("Notes\n", std::string(static_cast<const char *>(purple_imgstore_get_data(made)),
                                     purple_imgstore_get_size(made)));
    tgl.verifyNoRequests();

    setThumbnailerDirectories({});
    g_unlink(thumbnailer.c_str());
    g_rmdir(thumbnailers.c_str());
    g_unlink(notes.c_str());
    g_rmdir(directory.c_str());
}

// Pictures still coming as the account goes, as a document's thumbnail, the tab says so, and
// chosen again, asks again; the thumbnail, given up on later, is not put over that
TEST_F(ConversationInfoTest, PreviewsComingWhenDisconnected)
{
    if (!canShowInfoWindows())
        GTEST_SKIP() << "Built without Pidgin, which has the window";
    gchar *dir = g_dir_make_tmp("info-preview-XXXXXX", nullptr);
    ASSERT_NE(nullptr, dir);
    const std::string thumbnailers = dir;
    const std::string thumbnailer  = thumbnailers + "/slow.thumbnailer";
    g_free(dir);
    ASSERT_TRUE(g_file_set_contents(thumbnailer.c_str(),
                                    "[Thumbnailer Entry]\nExec=sleep 30\nMimeType=image/webp;text/plain;\n", -1,
                                    nullptr));
    setThumbnailerDirectories({thumbnailers});
    setThumbnailerTimeout(100);
    loginWithOneContact();
    pluginInfo().get_info(connection, purpleUserName(0).c_str());
    tgl.verifyRequests({
        makeGetUserProfilePhotos(userIds[0], 0, 100),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterPhotoAndVideo>()),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterDocument>()),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterUrl>()),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterAudio>()),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterVoiceAndVideoNote>()),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterAnimation>())
    });
    InfoWindowRef window = findInfoWindow(windowKey());
    ASSERT_NE(nullptr, window);
    chooseInfoTab(window, 1);
    tgl.verifyRequest(*makeSearchChatMessages(chatIds[0], 100, make_object<searchMessagesFilterPhotoAndVideo>()));
    std::vector<object_ptr<photoSize>> sizes;
    sizes.push_back(makePhotoSize(::makeFile(fileId, 1000, TEST_SOURCE_DIR "/test.webp"), 320, 240));
    std::vector<object_ptr<message>> found;
    found.push_back(makeMessage(messageId, userIds[0], chatIds[0], false, date,
                                makeMessagePhoto(makePhotoWithSizes(std::move(sizes)), makeFormattedText(""),
                                                 false, false, false)));
    found.push_back(makeMessage(messageId + (1 << 20), userIds[0], chatIds[0], false, date,
                                makeMessageDocument("test.webp", "image/webp",
                                                    ::makeFile(fileId + 1, 6, TEST_SOURCE_DIR "/test.webp"), "")));
    tgl.reply(makeFoundChatMessages(2, std::move(found)));
    tgl.verifyNoRequests();

    pluginInfo().close(connection);
    prpl.discardEvents();
    const std::string notConnected = "The account is not connected. Choose this tab again once it is.";
    EXPECT_EQ(notConnected, getInfoTabText(window, 1));
    chooseInfoTab(window, 1);
    tgl.verifyNoRequests();
    EXPECT_EQ(notConnected, getInfoTabText(window, 1));

    // The thumbnailer given up on, the tab says what it did
    gint64 until = g_get_monotonic_time() + G_USEC_PER_SEC / 2;
    while (g_get_monotonic_time() < until)
        g_main_context_iteration(nullptr, FALSE);
    EXPECT_EQ(notConnected, getInfoTabText(window, 1));
    setThumbnailerTimeout(0);
    setThumbnailerDirectories({});
    g_unlink(thumbnailer.c_str());
    g_rmdir(thumbnailers.c_str());
}

// A thumbnail given up on for a request the account going left behind is too late for the tab asked
// for again since, though that shows the same: the tab is waiting still, and the account going
// again says so
TEST_F(ConversationInfoTest, PreviewsOfEarlierRequest)
{
    if (!canShowInfoWindows())
        GTEST_SKIP() << "Built without Pidgin, which has the window";
    gchar *dir = g_dir_make_tmp("info-preview-XXXXXX", nullptr);
    ASSERT_NE(nullptr, dir);
    const std::string thumbnailers = dir;
    const std::string thumbnailer  = thumbnailers + "/slow.thumbnailer";
    g_free(dir);
    ASSERT_TRUE(g_file_set_contents(thumbnailer.c_str(),
                                    "[Thumbnailer Entry]\nExec=sleep 30\nMimeType=image/webp;text/plain;\n", -1,
                                    nullptr));
    setThumbnailerDirectories({thumbnailers});
    enum { TIMEOUT_MS = 1000 };
    setThumbnailerTimeout(TIMEOUT_MS);
    auto runFor = [](int ms) {
        gint64 until = g_get_monotonic_time() + ms * 1000;
        while (g_get_monotonic_time() < until)
            g_main_context_iteration(nullptr, FALSE);
    };
    auto reply = [this]() {
        std::vector<object_ptr<message>> found;
        found.push_back(makeMessage(messageId, userIds[0], chatIds[0], false, date,
                                    makeMessageDocument("test.webp", "image/webp",
                                                        ::makeFile(fileId, 6, TEST_SOURCE_DIR "/test.webp"), "")));
        tgl.reply(makeFoundChatMessages(1, std::move(found)));
    };

    loginWithOneContact();
    pluginInfo().get_info(connection, purpleUserName(0).c_str());
    tgl.verifyRequests({
        makeGetUserProfilePhotos(userIds[0], 0, 100),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterPhotoAndVideo>()),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterDocument>()),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterUrl>()),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterAudio>()),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterVoiceAndVideoNote>()),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterAnimation>())
    });
    InfoWindowRef window = findInfoWindow(windowKey());
    ASSERT_NE(nullptr, window);
    chooseInfoTab(window, 2);
    tgl.verifyRequest(*makeSearchChatMessages(chatIds[0], 100, make_object<searchMessagesFilterDocument>()));
    reply();
    const std::string listed = getInfoTabText(window, 2);
    pluginInfo().close(connection);
    prpl.discardEvents();
    const std::string notConnected = "The account is not connected. Choose this tab again once it is.";
    EXPECT_EQ(notConnected, getInfoTabText(window, 2));

    // Asked for again, its thumbnail coming, the first given up on meanwhile
    runFor(TIMEOUT_MS / 2);
    tgl.restartRequestIds();
    login(
        {standardUpdateUser(0), standardPrivateChat(0), makeUpdateChatListMain(chatIds[0])},
        make_object<users>(1, std::vector<int64_t>(1, userIds[0])),
        make_object<chats>(1, std::vector<int64_t>(1, chatIds[0])),
        {}, {},
        {
            std::make_unique<UserStatusEvent>(account, purpleUserName(0), PURPLE_STATUS_AWAY),
            std::make_unique<AccountSetAliasEvent>(account, selfFirstName + " " + selfLastName),
            std::make_unique<ShowAccountEvent>(account)
        }
    );
    chooseInfoTab(window, 2);
    tgl.verifyRequest(*makeSearchChatMessages(chatIds[0], 100, make_object<searchMessagesFilterDocument>()));
    reply();
    EXPECT_EQ(listed, getInfoTabText(window, 2));
    runFor(TIMEOUT_MS * 3 / 4);

    pluginInfo().close(connection);
    prpl.discardEvents();
    EXPECT_EQ(notConnected, getInfoTabText(window, 2));
    setThumbnailerTimeout(0);
    setThumbnailerDirectories({});
    runFor(TIMEOUT_MS);
    g_unlink(thumbnailer.c_str());
    g_rmdir(thumbnailers.c_str());
}

TEST_F(ConversationInfoTest, ChosenWhileDisconnected)
{
    if (!canShowInfoWindows())
        GTEST_SKIP() << "Built without Pidgin, which has the window";
    loginWithOneContact();
    pluginInfo().get_info(connection, purpleUserName(0).c_str());
    tgl.verifyRequests({
        makeGetUserProfilePhotos(userIds[0], 0, 100),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterPhotoAndVideo>()),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterDocument>()),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterUrl>()),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterAudio>()),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterVoiceAndVideoNote>()),
        makeGetChatMessageCount(chatIds[0], make_object<searchMessagesFilterAnimation>())
    });
    InfoWindowRef window = findInfoWindow(windowKey());
    ASSERT_NE(nullptr, window);
    pluginInfo().close(connection);
    prpl.discardEvents();

    // Nothing to ask with, the tab says so, and is not taken for filled: chosen again, it tries again
    chooseInfoTab(window, 2);
    tgl.verifyNoRequests();
    EXPECT_EQ("The account is not connected. Choose this tab again once it is.", getInfoTabText(window, 2));
    setInfoTabText(window, 2, "");
    chooseInfoTab(window, 2);
    EXPECT_EQ("The account is not connected. Choose this tab again once it is.", getInfoTabText(window, 2));

    // Connected again, choosing it asks Telegram
    tgl.restartRequestIds();
    login(
        {standardUpdateUser(0), standardPrivateChat(0), makeUpdateChatListMain(chatIds[0])},
        make_object<users>(1, std::vector<int64_t>(1, userIds[0])),
        make_object<chats>(1, std::vector<int64_t>(1, chatIds[0])),
        {}, {}, // the contact is in the list still
        {
            std::make_unique<UserStatusEvent>(account, purpleUserName(0), PURPLE_STATUS_AWAY),
            std::make_unique<AccountSetAliasEvent>(account, selfFirstName + " " + selfLastName),
            std::make_unique<ShowAccountEvent>(account)
        }
    );
    chooseInfoTab(window, 2);
    tgl.verifyRequest(*makeSearchChatMessages(chatIds[0], 100, make_object<searchMessagesFilterDocument>()));
    tgl.reply(makeFoundChatMessages(0, {}));
    EXPECT_EQ("None.", getInfoTabText(window, 2));
}

TEST(TelegramLink, Recognized)
{
    EXPECT_TRUE(isTelegramLink("https://t.me/+AbCdEf_12"));
    EXPECT_TRUE(isTelegramLink("t.me/joinchat/AbCdEf"));
    EXPECT_TRUE(isTelegramLink("HTTPS://www.Telegram.Me/addlist/abc"));
    EXPECT_TRUE(isTelegramLink("https://telegram.dog/somechannel"));
    EXPECT_TRUE(isTelegramLink("tg://join?invite=AbCdEf"));
    EXPECT_TRUE(isTelegramLink("TG:addlist?slug=abc"));
    // Telegram's site itself, and others
    EXPECT_FALSE(isTelegramLink("https://t.me/"));
    EXPECT_FALSE(isTelegramLink("tg:"));
    EXPECT_FALSE(isTelegramLink("https://example.com/t.me/+AbCdEf"));
    EXPECT_FALSE(isTelegramLink("https://telegram.org/apps"));
}
