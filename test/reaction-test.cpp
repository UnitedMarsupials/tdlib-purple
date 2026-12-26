#include "fixture.h"
#include "libpurple-mock.h"
#include "buildopt.h"
#include "sticker.h"
#include "td-client.h"
#include <ctime>
#include <unistd.h>

// A reaction, the number of those who gave it, whether we did, and the latest of them
struct Given {
    std::string          emoji;
    int32_t              totalCount;
    bool                 chosen;
    std::vector<int64_t> senders;
};

class ReactionTest: public CommTest {
protected:
    const int64_t messageId = 1;
    const int32_t date      = 10001;

    void receive(object_ptr<MessageContent> content, const std::string &expectedText,
                 PurpleMessageFlags flags = PURPLE_MESSAGE_RECV);
    void react(std::initializer_list<Given> reactions, int64_t id = 0);
    std::string messageTime(time_t timestamp);
};

void ReactionTest::receive(object_ptr<MessageContent> content, const std::string &expectedText,
                           PurpleMessageFlags flags)
{
    tgl.update(make_object<updateNewMessage>(makeMessage(
        messageId, userIds[0], chatIds[0], false, date, std::move(content)
    )));
    prpl.verifyEvents(ServGotImEvent(connection, purpleUserName(0), expectedText, flags, date));
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
    prpl.verifyNoEvents();
    tgl.verifyNoRequests();
}

static std::vector<object_ptr<messageReaction>> makeReactions(int32_t selfId,
                                                               std::initializer_list<Given> reactions)
{
    std::vector<object_ptr<messageReaction>> list;
    for (const Given &given: reactions) {
        std::vector<object_ptr<MessageSender>> senders;
        for (int64_t sender: given.senders)
            senders.push_back(make_object<messageSenderUser>(sender));
        list.push_back(makeMessageReaction(make_object<reactionTypeEmoji>(given.emoji), given.totalCount,
                                           given.chosen,
                                           given.chosen ? make_object<messageSenderUser>(selfId) : nullptr,
                                           std::move(senders)));
    }
    return list;
}

void ReactionTest::react(std::initializer_list<Given> reactions, int64_t id)
{
    tgl.update(makeUpdateReactions(chatIds[0], id ? id : messageId, makeReactions(selfId, reactions)));
}

std::string ReactionTest::messageTime(time_t timestamp)
{
    char buf[80];
    strftime(buf, sizeof(buf), "%x %X", localtime(&timestamp));
    return buf;
}

TEST_F(ReactionTest, AddedChangedRemoved)
{
    loginWithOneContact();
    receive(makeTextMessage("Did you ask already?"), "Did you ask already?");

    react({{"\U0001F63F", 1, false, {userIds[0]}}});
    prpl.verifyEvents(ServGotImEvent(connection, purpleUserName(0),
                                     "reacted with \U0001F63F to message „Did you ask already?“.",
                                     PURPLE_MESSAGE_RECV, 0));

    // Nothing new, as with a view count going up
    react({{"\U0001F63F", 1, false, {userIds[0]}}});
    prpl.verifyNoEvents();

    // One reaction for another
    react({{"❤", 1, false, {userIds[0]}}});
    prpl.verifyEvents(ServGotImEvent(connection, purpleUserName(0),
                                     "reacted with ❤ to message „Did you ask already?“.",
                                     PURPLE_MESSAGE_RECV, 0));

    react({});
    prpl.verifyEvents(ServGotImEvent(connection, purpleUserName(0),
                                     "removed their reaction to message „Did you ask already?“.",
                                     PURPLE_MESSAGE_RECV, 0));
    tgl.verifyNoRequests();
}

TEST_F(ReactionTest, KeptAcrossEdit)
{
    loginWithOneContact();
    receive(makeTextMessage("old"), "old");
    react({{"\U0001F44D", 1, false, {userIds[0]}}});
    prpl.verifyEvents(ServGotImEvent(connection, purpleUserName(0), "reacted with \U0001F44D to message „old“.",
                                     PURPLE_MESSAGE_RECV, 0));

    tgl.update(makeUpdateMessageContent(chatIds[0], messageId, makeTextMessage("new")));
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    object_ptr<message> edited = makeMessage(messageId, userIds[0], chatIds[0], false, date, makeTextMessage("new"));
    edited->edit_date_ = date + 1;
    tgl.reply(std::move(edited));
    prpl.verifyEvents(ConversationWriteEvent(purpleUserName(0), purpleUserName(0),
                                             userFirstNames[0] + " " + userLastNames[0] +
                                             " edited the message from " + messageTime(date) + ": new",
                                             PURPLE_MESSAGE_SYSTEM, date + 1));

    // The same reaction, after the edit, is still no news
    react({{"\U0001F44D", 1, false, {userIds[0]}}});
    prpl.verifyNoEvents();
    tgl.verifyNoRequests();
}

#ifndef NoPidgin
TEST_F(ReactionTest, WhileEditDownloads)
{
    loginWithOneContact();
    receive(makeTextMessage("text"), "text");

    // Edited into a photo still to be fetched: shown at once, as its stand-in
    tgl.update(makeUpdateMessageContent(chatIds[0], messageId, makeTextMessage("photo")));
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    auto makeEdited = [this](const std::string &path) {
        std::vector<object_ptr<photoSize>> sizes;
        sizes.push_back(makePhotoSize(makeFile(1234, 10000, path), 640, 480));
        object_ptr<message> edited = makeMessage(messageId, userIds[0], chatIds[0], false, date,
            makeMessagePhoto(makePhotoWithSizes(std::move(sizes)), makeFormattedText("photo"), false, false, false));
        edited->edit_date_ = date + 1;
        return edited;
    };
    tgl.reply(makeEdited(""));
    prpl.verifyEvents(
        ConversationWriteEvent(purpleUserName(0), purpleUserName(0),
                               userFirstNames[0] + " " + userLastNames[0] + " edited the message from " +
                               messageTime(date) + ":",
                               PURPLE_MESSAGE_SYSTEM, date + 1),
        ServGotImEvent(connection, purpleUserName(0), "[photo]\nphoto", PURPLE_MESSAGE_RECV, date + 1)
    );
    uint64_t download = tgl.verifyRequest(downloadFile(1234, 1, 0, 0, true));

    // Its reactions are news while the picture comes
    react({{"\U0001F44D", 1, false, {userIds[0]}}});
    prpl.verifyEvents(ServGotImEvent(connection, purpleUserName(0), "reacted with \U0001F44D to message „photo“.",
                                     PURPLE_MESSAGE_RECV, 0));

    // Here, the picture is to be written over its stand-in, which only Pidgin's tab can take
    tgl.reply(download, makeFile(1234, 10000, "/path"));
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(makeEdited("/path"));
    prpl.verifyNoEvents();
    tgl.verifyNoRequests();
}
#endif

TEST_F(ReactionTest, OwnFromElsewhere)
{
    loginWithOneContact();
    receive(makeTextMessage("hi"), "hi");

    // From the phone, say; our own counts among the recent ones as well
    react({{"\U0001F44D", 1, true, {selfId}}});
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), selfFirstName + " " + selfLastName,
        "reacted with \U0001F44D to message „hi“.",
        (PurpleMessageFlags)(PURPLE_MESSAGE_SEND | PURPLE_MESSAGE_REMOTE_SEND), 0
    ));

    react({});
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), selfFirstName + " " + selfLastName,
        "removed their reaction to message „hi“.",
        (PurpleMessageFlags)(PURPLE_MESSAGE_SEND | PURPLE_MESSAGE_REMOTE_SEND), 0
    ));
}

TEST_F(ReactionTest, LongTextWithMarkup)
{
    loginWithOneContact();
    const std::string text = "<b>Ще не вмерла</b> України і слава, і воля,\nЩе нам, браття молодії, усміхнеться доля";
    receive(makeTextMessage(text),
            "&lt;b&gt;Ще не вмерла&lt;/b&gt; України і слава, і воля,\nЩе нам, браття молодії, усміхнеться доля");

    react({{"\U0001F44D", 1, false, {userIds[0]}}});
    prpl.verifyEvents(ServGotImEvent(
        connection, purpleUserName(0),
        // 50 characters as written, on one line
        "reacted with \U0001F44D to message „&lt;b&gt;Ще не вмерла&lt;/b&gt; України і слава, і воля, Ще на…“.",
        PURPLE_MESSAGE_RECV, 0
    ));
}

TEST_F(ReactionTest, NoText)
{
    // Without a map, which LocationTest is about
    purple_account_set_bool(account, "download-media", FALSE);
    loginWithOneContact();
    receive(makeMessageLocation(50.4501, 30.5234, 0),
            "Location: <a href=\"file://geo:50.450100,30.523400\">50.450100, 30.523400</a>");

    react({{"\U0001F44D", 1, false, {userIds[0]}}});
    prpl.verifyEvents(ServGotImEvent(connection, purpleUserName(0),
                                     "reacted with \U0001F44D to location from " + messageTime(date) + ".",
                                     PURPLE_MESSAGE_RECV, 0));
}

TEST_F(ReactionTest, Venue)
{
    // Without a map, which LocationTest is about
    purple_account_set_bool(account, "download-media", FALSE);
    loginWithOneContact();
    receive(makeMessageVenue(50.4501, 30.5234, "Mriya", "Khreshchatyk 1"),
            "<b>Mriya</b>\nKhreshchatyk 1\n"
            "Location: <a href=\"file://geo:50.450100,30.523400\">50.450100, 30.523400</a>");

    react({{"\U0001F44D", 1, false, {userIds[0]}}});
    prpl.verifyEvents(ServGotImEvent(connection, purpleUserName(0),
                                     "reacted with \U0001F44D to location from " + messageTime(date) + ".",
                                     PURPLE_MESSAGE_RECV, 0));
    tgl.verifyNoRequests();
}

TEST_F(ReactionTest, NotAllNamed)
{
    loginWithOneContact();
    receive(makeTextMessage("hi"), "hi");

    // Channels name nobody
    react({{"\U0001F44D", 40, false, {}}});
    prpl.verifyNoEvents();

    react({{"\U0001F44D", 41, false, {userIds[0]}}});
    prpl.verifyEvents(ServGotImEvent(connection, purpleUserName(0),
                                     "reacted with \U0001F44D to message „hi“.", PURPLE_MESSAGE_RECV, 0));

    // No longer among those named, which is no taking it back
    react({{"\U0001F44D", 42, false, {}}});
    prpl.verifyNoEvents();
}

TEST_F(ReactionTest, NotShownInThisSession)
{
    loginWithOneContact();
    react({{"\U0001F44D", 1, false, {userIds[0]}}});
    prpl.verifyNoEvents();
    tgl.verifyNoRequests();
}

TEST_F(ReactionTest, UnreadToEarlierMessage)
{
    loginWithOneContact();

    std::vector<object_ptr<unreadReaction>> unread;
    unread.push_back(makeUnreadReaction(make_object<reactionTypeEmoji>("\U0001F525"),
                                        make_object<messageSenderUser>(userIds[0])));
    tgl.update(makeUpdateUnreadReactions(chatIds[0], messageId, std::move(unread), 1));
    tgl.verifyRequest(getMessage(chatIds[0], messageId));

    // The other reaction is old news
    object_ptr<message> reacted = makeMessage(messageId, selfId, chatIds[0], true, date, makeTextMessage("my news"));
    reacted->sending_state_    = nullptr;
    reacted->interaction_info_ = makeInteractionInfo(makeReactions(selfId, {
        {"\U0001F525", 1, false, {userIds[0]}},
        {"\U0001F44D", 1, true, {selfId}}
    }));
    tgl.reply(std::move(reacted));
    prpl.verifyEvents(ServGotImEvent(connection, purpleUserName(0),
                                     "reacted with \U0001F525 to message „my news“.", PURPLE_MESSAGE_RECV, 0));

    // And now it is known
    react({{"\U0001F525", 1, false, {userIds[0]}}, {"\U0001F44D", 1, true, {selfId}}});
    prpl.verifyNoEvents();
    tgl.verifyNoRequests();
}

class CustomEmojiReactionTest: public ReactionTest {
protected:
    const int64_t customEmojiId = 5000;
    const int32_t fileId        = 1234;

    void reactWithCustomEmoji();
    void replyWithSticker(object_ptr<StickerFormat> format, const std::string &path, bool downloaded = true);
    void verifyReaction(const std::string &reaction, bool image);
    std::string lastImage() { return "<img id=\"" + std::to_string(getLastImgstoreId()) + "\">"; }
    // Leading to the file, behind Pidgin's extra "file://"
    std::string linked(const std::string &path, const std::string &inner)
    {
        return "<a href=\"file://file://" + path + "\">" + inner + "</a>";
    }
    size_t      lastImageSize() { return purple_imgstore_get_size(purple_imgstore_find_by_id(getLastImgstoreId())); }
    std::string makeWebmFile();
};

// Nothing that would play, but it starts the way WebM does
std::string CustomEmojiReactionTest::makeWebmFile()
{
    char *path = nullptr;
    int   fd   = g_file_open_tmp("tdlib_test_XXXXXX", &path, nullptr);
    EXPECT_TRUE(fd >= 0);
    EXPECT_EQ(8, write(fd, "\x1A\x45\xDF\xA3webm", 8));
    ::close(fd);
    std::string result = path;
    g_free(path);
    return result;
}

void CustomEmojiReactionTest::reactWithCustomEmoji()
{
    std::vector<object_ptr<messageReaction>> list;
    std::vector<object_ptr<MessageSender>>   senders;
    senders.push_back(make_object<messageSenderUser>(userIds[0]));
    list.push_back(makeMessageReaction(make_object<reactionTypeCustomEmoji>(customEmojiId), 1,
                                       false, nullptr, std::move(senders)));
    tgl.update(makeUpdateReactions(chatIds[0], messageId, std::move(list)));
    tgl.verifyRequest(getCustomEmojiStickers({customEmojiId}));
}

void CustomEmojiReactionTest::replyWithSticker(object_ptr<StickerFormat> format, const std::string &path,
                                               bool downloaded)
{
    object_ptr<sticker> emoji = makeSticker(100, 100, "\U0001F63A",
                                            makeFile(fileId, 10000, downloaded ? path : ""), nullptr);
    emoji->format_ = std::move(format);
    std::vector<object_ptr<sticker>> list;
    list.push_back(std::move(emoji));
    tgl.reply(make_object<stickers>(std::move(list)));
}

void CustomEmojiReactionTest::verifyReaction(const std::string &reaction, bool image)
{
    prpl.verifyEvents(ServGotImEvent(
        connection, purpleUserName(0), "reacted with " + reaction + " to message „hi“.",
        image ? (PurpleMessageFlags)(PURPLE_MESSAGE_RECV | PURPLE_MESSAGE_IMAGES) : PURPLE_MESSAGE_RECV, 0
    ));
    tgl.verifyNoRequests();
}

TEST_F(CustomEmojiReactionTest, Webp)
{
    // Pictures in the log too, as they are written
    purple_account_set_bool(account, "log-media", TRUE);
    setImageLoaders({"webp"});
    loginWithOneContact();
    receive(makeTextMessage("hi"), "hi");

    // Given to the front-end as it is
    reactWithCustomEmoji();
    replyWithSticker(make_object<stickerFormatWebp>(), TEST_SOURCE_DIR "/test.webp");
    verifyReaction(linked(TEST_SOURCE_DIR "/test.webp", lastImage()), true);
    gchar *data = nullptr;
    gsize  size = 0;
    ASSERT_TRUE(g_file_get_contents(TEST_SOURCE_DIR "/test.webp", &data, &size, nullptr));
    g_free(data);
    ASSERT_EQ(size, lastImageSize());
}

TEST_F(CustomEmojiReactionTest, Webp_NoLoader)
{
    setImageLoaders({});
    loginWithOneContact();
    receive(makeTextMessage("hi"), "hi");

    reactWithCustomEmoji();
    replyWithSticker(make_object<stickerFormatWebp>(), TEST_SOURCE_DIR "/test.webp");
    verifyReaction(linked(TEST_SOURCE_DIR "/test.webp", "\U0001F63A"), false);
}

TEST_F(CustomEmojiReactionTest, NotDownloadedYet)
{
    // Pictures in the log too, as they are written
    purple_account_set_bool(account, "log-media", TRUE);
    loginWithOneContact();
    receive(makeTextMessage("hi"), "hi");

    reactWithCustomEmoji();
    replyWithSticker(make_object<stickerFormatWebp>(), TEST_SOURCE_DIR "/test.webp", false);
    // As a custom emoji in a message is: wanted now, to be shown
    tgl.verifyRequest(downloadFile(fileId, 32, 0, 0, true));
    prpl.verifyNoEvents();
    tgl.reply(makeFile(fileId, 10000, TEST_SOURCE_DIR "/test.webp"));
    verifyReaction(linked(TEST_SOURCE_DIR "/test.webp", lastImage()), true);
}

TEST_F(CustomEmojiReactionTest, Animated)
{
    // Pictures in the log too, as they are written
    purple_account_set_bool(account, "log-media", TRUE);
    loginWithOneContact();
    receive(makeTextMessage("hi"), "hi");

    reactWithCustomEmoji();
    replyWithSticker(make_object<stickerFormatTgs>(), TEST_SOURCE_DIR "/test.tgs");
    // No GdkPixbuf loader for Lottie is known, so the plugin converts it, as it does stickers
#ifndef NoLottie
    verifyReaction(linked(TEST_SOURCE_DIR "/test.tgs", lastImage()), true);
    // ...as a GIF whose frames are transparent where the animation is, not on a white background:
    // each one, so that it does not show through the next, is cleared to the background, which
    // the transparent colour is
    PurpleStoredImage *image = purple_imgstore_find_by_id(getLastImgstoreId());
    ASSERT_NE(nullptr, image);
    std::string gif(static_cast<const char *>(purple_imgstore_get_data(image)), purple_imgstore_get_size(image));
    ASSERT_EQ("GIF89a", gif.substr(0, 6));
    size_t control = gif.find("\x21\xF9\x04");
    ASSERT_NE(std::string::npos, control);
    ASSERT_EQ(0x09, (unsigned char)gif[control + 3]);
#else
    verifyReaction(linked(TEST_SOURCE_DIR "/test.tgs", "\U0001F63A"), false);
#endif
}

TEST_F(CustomEmojiReactionTest, Webm)
{
    const std::string path = makeWebmFile();
    loginWithOneContact();
    receive(makeTextMessage("hi"), "hi");

    // Nothing to play it with: the emoji it stands for instead
    reactWithCustomEmoji();
    replyWithSticker(make_object<stickerFormatWebm>(), path);
    verifyReaction(linked(path, "\U0001F63A"), false);
    remove(path.c_str());
}

TEST_F(CustomEmojiReactionTest, Webm_Loader)
{
    // Pictures in the log too, as they are written
    purple_account_set_bool(account, "log-media", TRUE);
    const std::string path = makeWebmFile();
    setImageLoaders({"webp", "webm"});
    loginWithOneContact();
    receive(makeTextMessage("hi"), "hi");

    // Some day
    reactWithCustomEmoji();
    replyWithSticker(make_object<stickerFormatWebm>(), path);
    verifyReaction(linked(path, lastImage()), true);
    ASSERT_EQ(8U, lastImageSize());
    remove(path.c_str());
}

TEST_F(CustomEmojiReactionTest, Webm_AnimationsOff)
{
    setImageLoaders({"webm"});
    purple_account_set_bool(account, "animated-stickers", FALSE);
    loginWithOneContact();
    receive(makeTextMessage("hi"), "hi");

    reactWithCustomEmoji();
    replyWithSticker(make_object<stickerFormatWebm>(), "/path.webm", false);
    verifyReaction("\U0001F63A", false);
}

TEST_F(CustomEmojiReactionTest, Folded)
{
    purple_account_set_bool(account, "fold-custom-emoji", TRUE);
    loginWithOneContact();
    receive(makeTextMessage("hi"), "hi");

    reactWithCustomEmoji();
    replyWithSticker(make_object<stickerFormatWebp>(), TEST_SOURCE_DIR "/test.webp");
    verifyReaction("\U0001F63A", false);
}

TEST_F(CustomEmojiReactionTest, NotFound)
{
    loginWithOneContact();
    receive(makeTextMessage("hi"), "hi");

    reactWithCustomEmoji();
    tgl.reply(makeError(400, "Bad Request"));
    verifyReaction("[custom emoji]", false);
}

TEST_F(CustomEmojiReactionTest, NoGdkPixbuf)
{
    // Like BitlBee
    gdkPixbufGetFileInfoName = "no_such_function";
    loginWithOneContact();
    receive(makeTextMessage("hi"), "hi");

    reactWithCustomEmoji();
    replyWithSticker(make_object<stickerFormatTgs>(), TEST_SOURCE_DIR "/test.tgs");
    verifyReaction(linked(TEST_SOURCE_DIR "/test.tgs", "\U0001F63A"), false);
}

TEST_F(ReactionTest, UnreadMarked)
{
    loginWithOneContact();
    receive(makeTextMessage("Did you ask already?"), "Did you ask already?");
    PurpleConversation *conv = purple_find_conversation_with_account(PURPLE_CONV_TYPE_IM, purpleUserName(0).c_str(),
                                                                     account);
    ASSERT_NE(nullptr, conv);
    // The mock sets none: the name stands for it
    const char *convTitle = purple_conversation_get_title(conv);
    std::string title     = convTitle ? convTitle : purple_conversation_get_name(conv);

    // Marked while there are any, as the phone app marks the chat
    tgl.update(make_object<updateChatUnreadReactionCount>(chatIds[0], 2));
    prpl.verifyEvents(ConvSetTitleEvent(purpleUserName(0), "\xe2\x9d\xa4\xef\xb8\x8f " + title));
    tgl.update(make_object<updateChatUnreadReactionCount>(chatIds[0], 1));
    prpl.verifyNoEvents();

    // Seen once the conversation is
    PurpleTdClient *client = PurpleTdClient::findConnected(("+" + selfPhoneNumber).c_str());
    ASSERT_NE(nullptr, client);
    client->sendReadReceipts(conv);
    tgl.verifyRequest(readAllChatReactions(chatIds[0]));
    tgl.update(make_object<updateChatUnreadReactionCount>(chatIds[0], 0));
    prpl.verifyEvents(ConvSetTitleEvent(purpleUserName(0), title));
}

TEST_F(ReactionTest, GiversInTooltip)
{
    loginWithOneContact();
    receive(makeTextMessage("hi"), "hi");
    PurpleConversation *conv = purple_find_conversation_with_account(PURPLE_CONV_TYPE_IM, purpleUserName(0).c_str(),
                                                                     account);
    ASSERT_NE(nullptr, conv);
    PurpleTdClient *client = PurpleTdClient::findConnected(("+" + selfPhoneNumber).c_str());
    ASSERT_NE(nullptr, client);
    const std::string user = userFirstNames[0] + " " + userLastNames[0];
    const std::string self = selfFirstName + " " + selfLastName;

    react({{"\U0001F44D", 2, false, {userIds[0]}}});
    prpl.verifyEvents(ServGotImEvent(connection, purpleUserName(0),
                                     "reacted with \U0001F44D to message „hi“.", PURPLE_MESSAGE_RECV, 0));
    std::string tip;
    ASSERT_FALSE(client->getReactionTip(conv, MessageId::fromString("1"), "e\U0001F600", tip));

    // Not all named: the rest are fetched, once
    ASSERT_TRUE(client->getReactionTip(conv, MessageId::fromString("1"), "e\U0001F44D", tip));
    ASSERT_EQ(user + "\nand 1 more", tip);
    ASSERT_TRUE(client->getReactionTip(conv, MessageId::fromString("1"), "e\U0001F44D", tip));
    uint64_t requestId = tgl.verifyRequest(getMessageAddedReactions(chatIds[0], messageId,
                                                                    make_object<reactionTypeEmoji>("\U0001F44D"), "",
                                                                    100));
    tgl.verifyNoRequests();

    std::vector<object_ptr<addedReaction>> added;
    added.push_back(make_object<addedReaction>(make_object<reactionTypeEmoji>("\U0001F44D"),
                                               make_object<messageSenderUser>(userIds[0]), false, date));
    added.push_back(make_object<addedReaction>(make_object<reactionTypeEmoji>("\U0001F44D"),
                                               make_object<messageSenderUser>(selfId), true, date));
    tgl.reply(requestId, make_object<addedReactions>(2, std::move(added), ""));
    ASSERT_TRUE(client->getReactionTip(conv, MessageId::fromString("1"), "e\U0001F44D", tip));
    ASSERT_EQ(user + "\n" + self, tip);
    tgl.verifyNoRequests();

    // One of the givers unknown here, with no name to show, is counted with the others
    react({{"\U0001F44D", 3, false, {userIds[0], 987654}}});
    prpl.discardEvents();
    ASSERT_TRUE(client->getReactionTip(conv, MessageId::fromString("1"), "e\U0001F44D", tip));
    ASSERT_EQ(user + "\nand 2 more", tip);
    tgl.verifyRequest(getMessageAddedReactions(chatIds[0], messageId, make_object<reactionTypeEmoji>("\U0001F44D"), "",
                                               100));

    // Channels name nobody, and the count says how many
    react({{"\U0001F44D", 40, false, {}}});
    ASSERT_FALSE(client->getReactionTip(conv, MessageId::fromString("1"), "e\U0001F44D", tip));
    tgl.verifyNoRequests();
}

TEST_F(ReactionTest, GiversInTooltip_OursAdded)
{
    loginWithOneContact();
    receive(makeTextMessage("hi"), "hi");
    PurpleConversation *conv = purple_find_conversation_with_account(PURPLE_CONV_TYPE_IM, purpleUserName(0).c_str(),
                                                                     account);
    PurpleTdClient *client = PurpleTdClient::findConnected(("+" + selfPhoneNumber).c_str());
    react({{"\U0001F44D", 1, false, {userIds[0]}}});
    prpl.discardEvents();
    react({{"\U0001F44D", 2, true, {selfId, userIds[0]}}});
    prpl.discardEvents();
    std::string tip;
    ASSERT_TRUE(client->getReactionTip(conv, MessageId::fromString("1"), "e\U0001F44D", tip));
    ASSERT_EQ(selfFirstName + " " + selfLastName + "\n" + userFirstNames[0] + " " + userLastNames[0], tip);
}

TEST_F(ReactionTest, ClickedOnLine)
{
    loginWithOneContact();
    receive(makeTextMessage("Did you ask already?"), "Did you ask already?");
    PurpleTdClient     *client = PurpleTdClient::findConnected(("+" + selfPhoneNumber).c_str());
    PurpleConversation *conv   = purple_find_conversation_with_account(PURPLE_CONV_TYPE_IM, purpleUserName(0).c_str(),
                                                                       account);
    ASSERT_NE(nullptr, client);
    ASSERT_NE(nullptr, conv);
    const MessageId clicked = MessageId::fromString(std::to_string(messageId).c_str());
    auto withReactions = [this](bool chosen) {
        object_ptr<message> reacted = makeMessage(messageId, userIds[0], chatIds[0], false, date,
                                                  makeTextMessage("Did you ask already?"));
        reacted->interaction_info_ = makeInteractionInfo(makeReactions(selfId, {
            {"\U0001F63F", chosen ? 2 : 1, chosen, {userIds[0]}},
            {"❤", 1, false, {userIds[0]}}
        }));
        return reacted;
    };

    // Given by someone else only: ours too, then
    client->reactionClicked(conv, clicked, "e\U0001F63F");
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(withReactions(false));
    tgl.verifyRequest(addMessageReaction(chatIds[0], messageId, make_object<reactionTypeEmoji>("\U0001F63F"),
                                         false, true));

    // Ours: taken back
    client->reactionClicked(conv, clicked, "e\U0001F63F");
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(withReactions(true));
    tgl.verifyRequest(removeMessageReaction(chatIds[0], messageId, make_object<reactionTypeEmoji>("\U0001F63F")));

    // The paid one is asked for, as from the menu, with nothing sent unless it is
    client->reactionClicked(conv, clicked, "p");
    prpl.verifyEvents(RequestInputEvent(nullptr, account, nullptr, nullptr));
    prpl.inputCancel();
    tgl.verifyNoRequests();
}
