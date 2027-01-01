#include "buildopt.h"
#include "fixture.h"
#include "libpurple-mock.h"
#include "client-utils.h"
#include "td-client.h"
#include "pidgin-ui.h"
#include "message-versions.h"
#include "log-history.h"
#include "account-data.h"
#include "receiving.h"
#include <fmt/format.h>
#include <glib/gstdio.h>
#include <ctime>
#include <utime.h>
#ifndef _WIN32
#include <unistd.h>
#endif

// After the notice of an edited message's deletion, where links to messages are off
static const std::string EDITED_NOTE = " <font size=\"2\"><i>(edited)</i></font>";

static ChatId chatIdOf(int64_t id)
{
    return ChatId::fromString(std::to_string(id).c_str());
}

static MessageId messageIdOf(int64_t id)
{
    return MessageId::fromString(std::to_string(id).c_str());
}

class MessageEditTest: public CommTest {
protected:
    const int64_t messageId = 1;
    const int32_t date      = 10001;
    const int32_t editDate  = 10100;
    const int32_t fileId    = 1234;

    // As the conversation window shows the time of a message: date and time but on its day
    std::string messageTime(time_t timestamp);
    void        receiveText(const std::string &text);
    object_ptr<messagePhoto> makePhoto(const std::string &uniqueId, const std::string &caption);
    void        receivePhoto(const std::string &caption);
};

std::string MessageEditTest::messageTime(time_t timestamp)
{
    char buf[80];
    strftime(buf, sizeof(buf), "%x %X", localtime(&timestamp));
    return buf;
}

void MessageEditTest::receiveText(const std::string &text)
{
    tgl.update(make_object<updateNewMessage>(makeMessage(
        messageId, userIds[0], chatIds[0], false, date, makeTextMessage(text)
    )));
    prpl.verifyEvents(ServGotImEvent(connection, purpleUserName(0), text, PURPLE_MESSAGE_RECV, date));
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
}

object_ptr<messagePhoto> MessageEditTest::makePhoto(const std::string &uniqueId, const std::string &caption)
{
    std::vector<object_ptr<photoSize>> sizes;
    sizes.push_back(makePhotoSize(makeFile(fileId, 10000, "/path", uniqueId), 640, 480));
    return makeMessagePhoto(makePhotoWithSizes(std::move(sizes)), makeFormattedText(caption), false, false, false);
}

void MessageEditTest::receivePhoto(const std::string &caption)
{
    tgl.update(make_object<updateNewMessage>(makeMessage(
        messageId, userIds[0], chatIds[0], false, date, makePhoto("bleh", caption)
    )));
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
    prpl.verifyEvents(ServGotImEvent(
        connection, purpleUserName(0), "<a href=\"file://file:///path\">photo</a>\n" + caption,
        PURPLE_MESSAGE_RECV, date
    ));
}

TEST_F(MessageEditTest, TextEdited)
{
    loginWithOneContact();
    receiveText("old");

    tgl.update(makeUpdateMessageContent(chatIds[0], messageId, makeTextMessage("new")));
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    prpl.verifyNoEvents();

    object_ptr<message> edited = makeMessage(messageId, userIds[0], chatIds[0], false, date,
                                             makeTextMessage("new"));
    edited->edit_date_ = editDate;
    tgl.reply(std::move(edited));
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), purpleUserName(0),
        userFirstNames[0] + " " + userLastNames[0] + " edited the message from " +
        messageTime(date) + ": new",
        PURPLE_MESSAGE_SYSTEM, editDate
    ));
    tgl.verifyNoRequests();
}

TEST_F(MessageEditTest, EditNotFetched)
{
    loginWithOneContact();
    receiveText("old");

    tgl.update(makeUpdateMessageContent(chatIds[0], messageId, makeTextMessage("new")));
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    prpl.verifyNoEvents();
    tgl.reply(makeError(500, "Internal Server Error"));
    prpl.verifyNoEvents();

    tgl.verifyNoRequests();

    // Never shown, so the same edit is fetched again when it comes again
    tgl.update(makeUpdateMessageContent(chatIds[0], messageId, makeTextMessage("new")));
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    prpl.verifyNoEvents();
}

// An edit shown is not forgotten as the next cannot be fetched
TEST_F(MessageEditTest, SecondEditNotFetched)
{
    loginWithOneContact();
    receiveText("old");
    tgl.update(makeUpdateMessageContent(chatIds[0], messageId, makeTextMessage("new")));
    uint64_t first = tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.update(makeUpdateMessageContent(chatIds[0], messageId, makeTextMessage("newer")));
    uint64_t second = tgl.verifyRequest(getMessage(chatIds[0], messageId));
    object_ptr<message> edited = makeMessage(messageId, userIds[0], chatIds[0], false, date, makeTextMessage("new"));
    edited->edit_date_ = editDate;
    tgl.reply(first, std::move(edited));
    prpl.discardEvents();
    tgl.reply(second, makeError(500, "Internal"));

    tgl.update(makeUpdateDeleteMessages(chatIds[0], messageId, true, false));
    prpl.verifyEvents(ConversationWriteEvent(purpleUserName(0), purpleUserName(0),
                                             "The message " + userFirstNames[0] + " " + userLastNames[0] + " sent at " +
                                             messageTime(date) + " has been deleted" + EDITED_NOTE,
                                             PURPLE_MESSAGE_SYSTEM, 0));
}

TEST_F(MessageEditTest, DeletedFromHere)
{
    loginWithOneContact();
    receiveText("text");
    PurpleTdClient *client = PurpleTdClient::findConnected(("+" + selfPhoneNumber).c_str());
    ASSERT_NE(nullptr, client);

    // Not deleted when Telegram refuses, it is not by us when it is later
    client->deleteMessage(ChatId::fromString(std::to_string(chatIds[0]).c_str()),
                          MessageId::fromString(std::to_string(messageId).c_str()), true);
    tgl.verifyRequest(*makeDeleteMessages(chatIds[0], {messageId}, true));
    tgl.reply(makeError(400, "MESSAGE_DELETE_FORBIDDEN"));
    prpl.verifyEvents(ConversationWriteEvent(purpleUserName(0), purpleUserName(0),
                                             "Cannot delete the message: code 400 (MESSAGE_DELETE_FORBIDDEN)",
                                             PURPLE_MESSAGE_ERROR, 0));
    tgl.update(makeUpdateDeleteMessages(chatIds[0], messageId, true, false));
    prpl.verifyEvents(ConversationWriteEvent(purpleUserName(0), purpleUserName(0),
                                             "The message " + userFirstNames[0] + " " + userLastNames[0] +
                                             " sent at " + messageTime(date) + " has been deleted",
                                             PURPLE_MESSAGE_SYSTEM, 0));

    // Telegram does not say who deleted a message, but one deleted from its menu here was by us
    receiveText("text");
    client->deleteMessage(ChatId::fromString(std::to_string(chatIds[0]).c_str()),
                          MessageId::fromString(std::to_string(messageId).c_str()), true);
    tgl.verifyRequest(*makeDeleteMessages(chatIds[0], {messageId}, true));
    tgl.reply(make_object<ok>());
    tgl.update(makeUpdateDeleteMessages(chatIds[0], messageId, true, false));
    prpl.verifyEvents(ConversationWriteEvent(purpleUserName(0), purpleUserName(0),
                                             selfFirstName + " " + selfLastName + " deleted the message " + userFirstNames[0] + " " +
                                             userLastNames[0] + " sent at " + messageTime(date),
                                             PURPLE_MESSAGE_SYSTEM, 0));
}

TEST_F(MessageEditTest, OwnEditedDeletedFromHere)
{
    loginWithOneContact();
    tgl.update(make_object<updateNewMessage>(makeMessage(
        messageId, userIds[0], chatIds[0], true, date, makeTextMessage("old")
    )));
    prpl.verifyEvents(NewConversationEvent(PURPLE_CONV_TYPE_IM, account, purpleUserName(0)),
                      ConversationWriteEvent(purpleUserName(0), selfFirstName + " " + selfLastName, "old",
                                             PURPLE_MESSAGE_SEND, date));
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));

    tgl.update(makeUpdateMessageContent(chatIds[0], messageId, makeTextMessage("new")));
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    object_ptr<message> edited = makeMessage(messageId, userIds[0], chatIds[0], true, date,
                                             makeTextMessage("new"));
    edited->edit_date_ = editDate;
    tgl.reply(std::move(edited));
    prpl.discardEvents();

    // Edited, it is still ours
    PurpleTdClient *client = PurpleTdClient::findConnected(("+" + selfPhoneNumber).c_str());
    ASSERT_NE(nullptr, client);
    client->deleteMessage(ChatId::fromString(std::to_string(chatIds[0]).c_str()),
                          MessageId::fromString(std::to_string(messageId).c_str()), true);
    tgl.verifyRequest(*makeDeleteMessages(chatIds[0], {messageId}, true));
    tgl.reply(make_object<ok>());
    tgl.update(makeUpdateDeleteMessages(chatIds[0], messageId, true, false));
    prpl.verifyEvents(ConversationWriteEvent(purpleUserName(0), purpleUserName(0),
                                             selfFirstName + " " + selfLastName + " deleted their message sent at " +
                                             messageTime(date) + EDITED_NOTE,
                                             PURPLE_MESSAGE_SYSTEM, 0));
}

// Deleted, our own message is wiped from the log's file unless chosen otherwise as it is deleted, and
// another's only if it is chosen
TEST_F(MessageEditTest, DeletedWipedFromLog)
{
    loginWithOneContact();
    gchar      *path   = g_build_filename(purple_user_dir(), "wiped.html", nullptr);
    std::string header = "<span style=\"color: #16569E\"><span style=\"font-size: smaller\">(" + messageTime(date) +
                         ")</span> <b>Ann:</b></span> ";
    auto        logged = [&header](int64_t id, const std::string &text) {
        return header + text + "<!--tdlib-message " + std::to_string(id) + "--><br>\n";
    };
    PurpleTdClient *client = PurpleTdClient::findConnected(("+" + selfPhoneNumber).c_str());
    ASSERT_NE(nullptr, client);
    PurpleBuddy *buddy = purple_find_buddy(account, purpleUserName(0).c_str());
    ASSERT_NE(nullptr, buddy);
    PurpleBlistNode *node = PURPLE_BLIST_NODE(buddy);

    struct Case {
        bool        outgoing;
        WipeChoice  choice;
        bool        wiped;
        bool        elsewhere = true; // the setting for ours not deleted from here
        bool        here      = false;
        const char *chat      = "";   // the chat's own choice of it
    };
    int64_t id = messageId;
    for (const Case &test: {Case{true, WipeChoice::AsSet, true}, Case{false, WipeChoice::AsSet, false},
                            Case{true, WipeChoice::Keep, false}, Case{false, WipeChoice::Wipe, true},
                            Case{true, WipeChoice::AsSet, false, false, false},
                            Case{true, WipeChoice::AsSet, true, false, true},
                            Case{true, WipeChoice::Wipe, true, false, true},
                            Case{true, WipeChoice::AsSet, true, false, false, "wipe"},
                            Case{true, WipeChoice::AsSet, false, true, false, "keep"},
                            Case{true, WipeChoice::AsSet, true, true, true, "keep"}}) {
        purple_blist_node_set_string(node, "tdlib-wipe-deleted-elsewhere", test.chat);
        purple_account_set_bool(account, "wipe-deleted-elsewhere", test.elsewhere);
        tgl.update(makeUpdateNewMessage(makeMessage(id, userIds[0], chatIds[0], test.outgoing, date,
                                                    makeTextMessage("secret"))));
        tgl.verifyRequest(viewMessages(chatIds[0], {id}, nullptr, true));
        std::string content = logged(id + 100, "another") + logged(id, "secret") + logged(id + 101, "one more");
        ASSERT_TRUE(g_file_set_contents(path, content.data(), content.size(), nullptr));
        setLogFile(path);
        if (test.here || (test.choice != WipeChoice::AsSet)) {
            client->deleteMessage(chatIdOf(chatIds[0]), messageIdOf(id), true, test.choice);
            tgl.verifyRequest(*makeDeleteMessages(chatIds[0], {id}, true));
            tgl.reply(make_object<ok>());
        }
        tgl.update(makeUpdateDeleteMessages(chatIds[0], id, true, false));
        prpl.discardEvents();

        gchar *data = nullptr;
        gsize  size = 0;
        ASSERT_TRUE(g_file_get_contents(path, &data, &size, nullptr));
        EXPECT_EQ(logged(id + 100, "another") + logged(id, test.wiped ? "      " : "secret") +
                  logged(id + 101, "one more"), std::string(data, size));
        g_free(data);
        id++;
    }
    setLogFile("");
    remove(path);
    g_free(path);
}

// Where deleted messages are kept, struck out, they are kept in the log too, and the menu has nothing
// to choose of it; removed, they are wiped from it or not as chosen, for the chat or its account
TEST_F(MessageEditTest, KeptDeletedNotWiped)
{
    loginWithOneContact();
    PurpleBuddy *buddy = purple_find_buddy(account, purpleUserName(0).c_str());
    ASSERT_NE(nullptr, buddy);
    PurpleBlistNode *node = PURPLE_BLIST_NODE(buddy);

    auto pick = [this, node](const std::string &label) {
        GList *actions = pluginInfo().blist_node_menu(node);
        bool   found   = false;
        for (GList *entry = actions; entry; entry = entry->next) {
            auto *action = static_cast<PurpleMenuAction *>(entry->data);
            if (action && (label == action->label)) {
                found = true;
                reinterpret_cast<void (*)(PurpleBlistNode *, gpointer)>(action->callback)(node, action->data);
            }
        }
        g_list_free_full(actions, (GDestroyNotify)purple_menu_action_free);
        return found;
    };
    auto hasWipeItems = [this, node]() {
        GList *actions = pluginInfo().blist_node_menu(node);
        bool   found   = false;
        for (GList *entry = actions; entry; entry = entry->next) {
            auto *action = static_cast<PurpleMenuAction *>(entry->data);
            found = found || (action && strstr(action->label, "Wipe "));
        }
        g_list_free_full(actions, (GDestroyNotify)purple_menu_action_free);
        return found;
    };

    EXPECT_TRUE(wipesDeletedMessages(account, node, true));
    EXPECT_FALSE(wipesDeletedMessages(account, node, false));
    EXPECT_TRUE(pick("[ ] Wipe others' deleted messages from the log"));
    EXPECT_TRUE(wipesDeletedMessages(account, node, false));

    // Kept: whatever is chosen of the log waits
    EXPECT_TRUE(pick("[x] Remove deleted messages"));
    EXPECT_STREQ("keep", purple_blist_node_get_string(node, "tdlib-deleted-messages"));
    EXPECT_FALSE(hasWipeItems());
    EXPECT_FALSE(wipesDeletedMessages(account, node, true));
    EXPECT_FALSE(wipesDeletedMessages(account, node, false));
    EXPECT_FALSE(wipesDeletedMessage(account, node, true, true));

    EXPECT_TRUE(pick("[ ] Remove deleted messages"));
    EXPECT_TRUE(wipesDeletedMessages(account, node, true));
    EXPECT_TRUE(wipesDeletedMessages(account, node, false));

    // What picking an item would do goes by whether it is checked
    GList *actions = pluginInfo().blist_node_menu(node);
    for (GList *entry = actions; entry; entry = entry->next) {
        auto            *action = static_cast<PurpleMenuAction *>(entry->data);
        const CheckItem *item   = action ? findCheckItem(action->data) : nullptr;
        if (!action || (action->label[0] != '['))
            EXPECT_EQ(nullptr, item);
        else {
            ASSERT_NE(nullptr, item) << action->label;
            EXPECT_EQ(action->label[1] == 'x', item->checked) << action->label;
            EXPECT_EQ(0u, item->tooltip.find(item->checked ? "Uncheck to " : "Check to ")) << item->tooltip;
        }
    }
    g_list_free_full(actions, (GDestroyNotify)purple_menu_action_free);

    // Our own not wiped, where else they are deleted does not matter
    EXPECT_TRUE(pick("[x] Wipe mine also when deleted on another device"));
    EXPECT_TRUE(pick("[x] Wipe my deleted messages from the log"));
    EXPECT_FALSE(wipesDeletedMessages(account, node, true));
    EXPECT_FALSE(pick("[ ] Wipe mine also when deleted on another device"));

    // What was shown is what counts, should the setting change while the menu is open
    actions = pluginInfo().blist_node_menu(node);
    for (const char *setting: {"keep", "remove"}) {
        purple_blist_node_set_string(node, "tdlib-deleted-messages", setting);
        for (GList *entry = actions; entry; entry = entry->next) {
            auto *action = static_cast<PurpleMenuAction *>(entry->data);
            if (action && !strcmp(action->label, "[x] Remove deleted messages"))
                reinterpret_cast<void (*)(PurpleBlistNode *, gpointer)>(action->callback)(node, action->data);
        }
        EXPECT_STREQ("keep", purple_blist_node_get_string(node, "tdlib-deleted-messages")) << setting;
    }
    g_list_free_full(actions, (GDestroyNotify)purple_menu_action_free);
    purple_blist_node_set_string(node, "tdlib-deleted-messages", "remove");

    // So for the account
    purple_account_set_bool(account, "strike-out-deleted", TRUE);
    EXPECT_FALSE(wipesDeletedMessages(account, nullptr, true));
    purple_account_set_bool(account, "strike-out-deleted", FALSE);
    EXPECT_TRUE(wipesDeletedMessages(account, nullptr, true));
}

// Older ones deleted, not shown in this session, are wiped as whose they were in the log says; not where
// messages go by themselves in time, nor as a whole history is cleared
TEST_F(MessageEditTest, OlderDeletedWipedFromLog)
{
    loginWithOneContact();
    gchar *path   = g_build_filename(purple_user_dir(), "wiped-older.html", nullptr);
    auto   logged = [](int64_t id, bool own, const std::string &text) {
        return "<span style=\"color: " + std::string(own ? "#16569E" : "#A82F2F") + "\"><span style=\"font-size: smaller"
               "\">(11:39:12)</span> <b>Ann:</b></span> " + text + "<!--tdlib-message " + std::to_string(id) + "--><br>\n";
    };
    const std::string content = logged(1, true, "ours") + logged(2, false, "theirs") + logged(3, true, "kept");
    time_t written = 0;
    auto deleteThem = [this, path, &content, &written](std::vector<std::int64_t> &&ids) {
        g_file_set_contents(path, content.data(), content.size(), nullptr);
        if (written) {
            struct utimbuf times = {written, written};
            g_utime(path, &times);
        }
        auto deleted           = make_object<updateDeleteMessages>();
        deleted->chat_id_      = chatIds[0];
        deleted->message_ids_  = std::move(ids);
        deleted->is_permanent_ = true;
        tgl.update(std::move(deleted));
        prpl.verifyNoEvents();
        gchar *data = nullptr;
        gsize  size = 0;
        g_file_get_contents(path, &data, &size, nullptr);
        std::string left(data ? data : "", size);
        g_free(data);
        return left;
    };
    // Not looked for in logs from before they said which message is which
    const std::string oursWiped = logged(1, true, "    ") + logged(2, false, "theirs") + logged(3, true, "kept");
    setLogContent("", 1793000000);
    setLogFile(path);
    written = 1793100000;
    EXPECT_EQ(content, deleteThem({1, 2}));
    // ...unless written to since
    written = 1793200000;
    EXPECT_EQ(oursWiped, deleteThem({1, 2}));
    written = 0;
    setLogContent("", 1797400000);
    EXPECT_EQ(oursWiped, deleteThem({1, 2}));

    // Deleted elsewhere, as they were, ours are kept if so set, and others' go by their own setting
    purple_account_set_bool(account, "wipe-deleted-elsewhere", FALSE);
    EXPECT_EQ(content, deleteThem({1, 2}));
    purple_account_set_bool(account, "wipe-others-deleted", TRUE);
    EXPECT_EQ(logged(1, true, "ours") + logged(2, false, "      ") + logged(3, true, "kept"), deleteThem({1, 2}));
    purple_account_set_bool(account, "wipe-others-deleted", FALSE);

    // Deleted from here, though not shown, one goes by what was chosen then, or by the setting for ours
    PurpleTdClient *client = PurpleTdClient::findConnected(("+" + selfPhoneNumber).c_str());
    ASSERT_NE(nullptr, client);
    auto deleteHere = [this, client, &deleteThem](int64_t id, WipeChoice choice) {
        client->deleteMessage(chatIdOf(chatIds[0]), messageIdOf(id), true, choice);
        tgl.verifyRequest(*makeDeleteMessages(chatIds[0], {id}, true));
        tgl.reply(make_object<ok>());
        return deleteThem({id});
    };
    EXPECT_EQ(oursWiped, deleteHere(1, WipeChoice::AsSet));
    EXPECT_EQ(content, deleteHere(2, WipeChoice::AsSet));
    EXPECT_EQ(logged(1, true, "ours") + logged(2, false, "      ") + logged(3, true, "kept"),
              deleteHere(2, WipeChoice::Wipe));
    purple_account_set_bool(account, "wipe-deleted-elsewhere", TRUE);
    EXPECT_EQ(content, deleteHere(1, WipeChoice::Keep));
    // Refused, it is not by us
    client->deleteMessage(chatIdOf(chatIds[0]), messageIdOf(1), true, WipeChoice::Keep);
    tgl.verifyRequest(*makeDeleteMessages(chatIds[0], {1}, true));
    tgl.reply(makeError(400, "MESSAGE_DELETE_FORBIDDEN"));
    prpl.discardEvents();
    EXPECT_EQ(oursWiped, deleteThem({1}));

    std::vector<std::int64_t> all;
    for (std::int64_t id = 1; id <= 101; id++)
        all.push_back(id);
    EXPECT_EQ(content, deleteThem(std::move(all)));

    auto timer                       = make_object<updateChatMessageAutoDeleteTime>();
    timer->chat_id_                  = chatIds[0];
    timer->message_auto_delete_time_ = 86400;
    tgl.update(std::move(timer));
    EXPECT_EQ(content, deleteThem({1, 2}));
    setLogFile("");
    setLogContent("", 0);
    remove(path);
    g_free(path);
}

// One forgotten since, while its pictures were awaited to log it with, is not logged once they come, if it
// is to be wiped; nor is a live location's way kept, though the log does not tell of the message
TEST_F(MessageEditTest, OlderWaitingWiped)
{
    TestTransceiver backend;
    TdTransceiver   transceiver(nullptr, nullptr, &backend);
    TdAccountData   data(account, transceiver);
    data.updateUser(std::move(standardUpdateUser(0)->user_));
    data.addChat(std::move(standardPrivateChat(0)->chat_));
    const ChatId             chatId = chatIdOf(chatIds[0]);
    const td::td_api::chat  *chat   = data.getChat(chatId);
    ASSERT_NE(nullptr, chat);
    gchar *dir   = g_build_filename(purple_user_dir(), "tdlib", purple_account_get_username(account),
                                    "live-locations", nullptr);
    std::string track = std::string(dir) + "/" + std::to_string(chatIds[0]) + "-1.gpx";
    ASSERT_EQ(0, g_mkdir_with_parents(dir, 0700));

    for (WipeChoice choice: {WipeChoice::AsSet, WipeChoice::Keep, WipeChoice::Wipe})
        for (int64_t id: {1, 2, 3}) {
            // Not logged, ours, someone else's
            if (id != 1) {
                UnloggedSent waiting;
                waiting.flags = (id == 2) ? PURPLE_MESSAGE_SEND : PURPLE_MESSAGE_RECV;
                data.addUnloggedSent(chatId, messageIdOf(id), std::move(waiting));
            }
            EXPECT_EQ(id != 3, isOwnMessage(data, *chat, messageIdOf(id)));
            ASSERT_TRUE(g_file_set_contents(track.c_str(), "way", 3, nullptr));
            data.addDeletionHere(chatId, messageIdOf(id), choice);
            ::deleteMessages(data, *makeUpdateDeleteMessages(chatIds[0], id, true, false));
            bool wiped = (choice == WipeChoice::Wipe) || ((choice == WipeChoice::AsSet) && (id == 2));
            EXPECT_EQ((id != 1) && !wiped, data.hasUnloggedSent(chatId, messageIdOf(id))) << id;
            EXPECT_EQ((id != 1) || !wiped, g_file_test(track.c_str(), G_FILE_TEST_EXISTS)) << id;
            UnloggedSent left;
            data.extractUnloggedSent(chatId, messageIdOf(id), left);
        }
    remove(track.c_str());
    g_free(dir);
    prpl.discardEvents();
}

// The choice made as a message is deleted is for that deletion alone, and lasts till it is done: an edit
// coming meanwhile leaves it be, a refusal ends it
TEST_F(MessageEditTest, WipeChoiceKept)
{
    loginWithOneContact();
    gchar      *path   = g_build_filename(purple_user_dir(), "choice.html", nullptr);
    std::string header = "<span style=\"color: #16569E\"><span style=\"font-size: smaller\">(" + messageTime(date) +
                         ")</span> <b>Ann:</b></span> ";
    auto        logged = [&header](int64_t id, const std::string &text) {
        return header + text + "<!--tdlib-message " + std::to_string(id) + "--><br>\n";
    };
    PurpleTdClient *client = PurpleTdClient::findConnected(("+" + selfPhoneNumber).c_str());
    ASSERT_NE(nullptr, client);

    enum { REFUSED, EDITED, EDIT_FAILED, CHOSEN_BEFORE_EDIT_FAILED, FIRST_OF_TWO_REFUSED, CASES };
    for (int test = REFUSED; test < CASES; test++) {
        int64_t id = messageId + test;
        tgl.update(makeUpdateNewMessage(makeMessage(id, userIds[0], chatIds[0], false, date,
                                                    makeTextMessage("secret"))));
        tgl.verifyRequest(viewMessages(chatIds[0], {id}, nullptr, true));
        std::string content = logged(id, "secret");
        ASSERT_TRUE(g_file_set_contents(path, content.data(), content.size(), nullptr));
        setLogFile(path);
        uint64_t edit = 0, refused = 0;
        if (test == CHOSEN_BEFORE_EDIT_FAILED) {
            tgl.update(makeUpdateMessageContent(chatIds[0], id, makeTextMessage("new")));
            edit = tgl.verifyRequest(getMessage(chatIds[0], id));
        } else if (test == FIRST_OF_TWO_REFUSED) {
            client->deleteMessage(chatIdOf(chatIds[0]), messageIdOf(id), true, WipeChoice::Keep);
            refused = tgl.verifyRequest(*makeDeleteMessages(chatIds[0], {id}, true));
        }
        client->deleteMessage(chatIdOf(chatIds[0]), messageIdOf(id), true, WipeChoice::Wipe);
        tgl.verifyRequest(*makeDeleteMessages(chatIds[0], {id}, true));
        if (test == REFUSED)
            tgl.reply(makeError(400, "MESSAGE_DELETE_FORBIDDEN"));
        else if (test == CHOSEN_BEFORE_EDIT_FAILED)
            tgl.reply(edit, makeError(404, "Not Found"));
        else if (test == FIRST_OF_TWO_REFUSED)
            tgl.reply(refused, makeError(400, "MESSAGE_DELETE_FORBIDDEN"));
        else {
            tgl.reply(make_object<ok>());
            tgl.update(makeUpdateMessageContent(chatIds[0], id, makeTextMessage("new")));
            tgl.verifyRequest(getMessage(chatIds[0], id));
            if (test == EDIT_FAILED)
                tgl.reply(makeError(404, "Not Found"));
        }
        tgl.update(makeUpdateDeleteMessages(chatIds[0], id, true, false));
        prpl.discardEvents();

        gchar *data = nullptr;
        gsize  size = 0;
        ASSERT_TRUE(g_file_get_contents(path, &data, &size, nullptr));
        EXPECT_EQ(logged(id, (test == REFUSED) ? "secret" : "      "), std::string(data, size)) << test;
        g_free(data);
    }
    setLogFile("");
    remove(path);
    g_free(path);
}

// A picture of a message wiped is deleted with it, but not while another log shows it, or one that
// cannot be read may; and a log that cannot be written is not said to be wiped
TEST_F(MessageEditTest, WipedPictures)
{
    gchar      *dir     = g_build_filename(purple_user_dir(), "wiped-pictures", nullptr);
    gchar      *path    = g_build_filename(dir, "log.html", nullptr);
    gchar      *other   = g_build_filename(dir, "other.html", nullptr);
    gchar      *picture = g_build_filename(dir, "1.png", nullptr);
    std::string content = "<span style=\"color: #16569E\"><span style=\"font-size: smaller\">(11:39:12)</span> "
                          "<b>Ann:</b></span> <img src='1.png' alt='' /><!--tdlib-message 1--><br>\n";
    ASSERT_EQ(0, g_mkdir_with_parents(dir, 0700));
    auto wipe = [&]() {
        return g_file_set_contents(path, content.data(), content.size(), nullptr) &&
               g_file_set_contents(picture, "png", 3, nullptr) &&
               (wipeLoggedMessage(account, PURPLE_CONV_TYPE_IM, "1", 0, messageIdOf(1), "none") == LogWipe::Wiped);
    };
    setLogFile(path);
    ASSERT_TRUE(g_file_set_contents(other, "<img src='1.png'>", -1, nullptr));
    EXPECT_TRUE(wipe());
    EXPECT_EQ(0, g_access(picture, F_OK));
    // As unreadable to root as to others: a folder
    remove(other);
    ASSERT_EQ(0, g_mkdir(other, 0700));
    EXPECT_TRUE(wipe());
    EXPECT_EQ(0, g_access(picture, F_OK));
    g_rmdir(other);
    EXPECT_TRUE(wipe());
    EXPECT_NE(0, g_access(picture, F_OK));

#ifndef _WIN32
    if (geteuid() != 0) {
        ASSERT_TRUE(g_file_set_contents(path, content.data(), content.size(), nullptr));
        ASSERT_TRUE(g_file_set_contents(picture, "png", 3, nullptr));
        ASSERT_EQ(0, g_chmod(path, 0400));
        EXPECT_EQ(LogWipe::Failed, wipeLoggedMessage(account, PURPLE_CONV_TYPE_IM, "1", 0, messageIdOf(1), "none"));
        ASSERT_EQ(0, g_chmod(path, 0000));
        EXPECT_EQ(LogWipe::Failed, wipeLoggedMessage(account, PURPLE_CONV_TYPE_IM, "1", 0, messageIdOf(1), "none"));
        ASSERT_EQ(0, g_chmod(path, 0600));
        EXPECT_EQ(LogWipe::NotLogged, wipeLoggedMessage(account, PURPLE_CONV_TYPE_IM, "1", 0, messageIdOf(2), "none"));
        // Shown there still
        EXPECT_EQ(0, g_access(picture, F_OK));
    }
#endif
    setLogFile("");
    remove(picture);
    remove(path);
    g_rmdir(dir);
    for (gchar *name: {dir, path, other, picture})
        g_free(name);
}

#ifndef NoPidgin
// A message waiting for its pictures to be logged is not, if deleted and wiped meanwhile;
// in Pidgin, where they are shown as they come
TEST_F(MessageEditTest, WaitingForPicturesWiped)
{
    purple_account_set_bool(account, "wipe-others-deleted", TRUE);
    setLogMarkersEnabled(true);
    loginWithOneContact();
    for (int64_t id: {messageId, messageId + 1}) {
        std::vector<object_ptr<photoSize>> sizes;
        sizes.push_back(makePhotoSize(makeFile(fileId + id, 10000), 640, 480));
        tgl.update(makeUpdateNewMessage(makeMessage(id, userIds[0], chatIds[0], false, date,
            makeMessagePhoto(makePhotoWithSizes(std::move(sizes)),
                             makeFormattedText("caption " + std::to_string(id)), false, false, false))));
        auto viewed = make_object<viewMessages>();
        viewed->chat_id_     = chatIds[0];
        viewed->message_ids_ = {id};
        viewed->force_read_  = true;
        tgl.verifyRequests({std::move(viewed), makeDownloadFileRequest(fileId + id, 1, true)});
    }
    takeLoggedMessages();
    tgl.update(makeUpdateDeleteMessages(chatIds[0], messageId, true, false));
    takeLoggedMessages(); // of the deletion
    pluginInfo().close(connection);
    prpl.discardEvents();
    std::vector<std::string> logged = takeLoggedMessages();
    ASSERT_EQ(1u, logged.size());
    EXPECT_NE(std::string::npos, logged[0].find("caption 2"));
}
#endif

TEST_F(MessageEditTest, DeletedWhileFetchingEdit)
{
    loginWithOneContact();
    receiveText("old");

    tgl.update(makeUpdateMessageContent(chatIds[0], messageId, makeTextMessage("new")));
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.update(makeUpdateDeleteMessages(chatIds[0], messageId, true, false));
    prpl.verifyEvents(ConversationWriteEvent(purpleUserName(0), purpleUserName(0),
                                             "The message " + userFirstNames[0] + " " + userLastNames[0] + " sent at " + messageTime(date) +
                                             " has been deleted",
                                             PURPLE_MESSAGE_SYSTEM, 0));

    // The edit of a message reported deleted is no news
    object_ptr<message> edited = makeMessage(messageId, userIds[0], chatIds[0], false, date,
                                             makeTextMessage("new"));
    edited->edit_date_ = editDate;
    tgl.reply(std::move(edited));
    prpl.verifyNoEvents();
    tgl.verifyNoRequests();
}

TEST_F(MessageEditTest, ChangeOutOfSight)
{
    loginWithOneContact();
    receiveText("text");

    // How a link in it is previewed, which the conversation does not show
    object_ptr<messageText> content = makeTextMessage("text");
    content->link_preview_options_ = make_object<linkPreviewOptions>();
    content->link_preview_options_->is_disabled_ = true;
    tgl.update(makeUpdateMessageContent(chatIds[0], messageId, std::move(content)));
    tgl.verifyNoRequests();
    prpl.verifyNoEvents();

    // ...nor does the notice of its deletion call it edited
    tgl.update(makeUpdateDeleteMessages(chatIds[0], messageId, true, false));
    prpl.verifyEvents(ConversationWriteEvent(purpleUserName(0), purpleUserName(0),
                                             "The message " + userFirstNames[0] + " " + userLastNames[0] + " sent at " +
                                             messageTime(date) + " has been deleted",
                                             PURPLE_MESSAGE_SYSTEM, 0));
    receiveText("text");

    // Its formatting alone, which it does show
    content = makeTextMessage("text");
    content->text_->entities_.push_back(makeTextEntity(0, 4, make_object<textEntityTypeBold>()));
    tgl.update(makeUpdateMessageContent(chatIds[0], messageId, std::move(content)));
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    prpl.verifyNoEvents();
}

static object_ptr<messageDice> makeDice(int32_t value)
{
    auto dice = make_object<messageDice>();
    dice->emoji_ = "\U0001F3B2";
    dice->value_ = value;
    return dice;
}

TEST_F(MessageEditTest, DiceRolled)
{
    loginWithOneContact();
    tgl.update(make_object<updateNewMessage>(makeMessage(messageId, userIds[0], chatIds[0], false, date,
                                                         makeDice(0))));
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
    prpl.verifyEvents(
        NewConversationEvent(PURPLE_CONV_TYPE_IM, account, purpleUserName(0)),
        ConversationWriteEvent(purpleUserName(0), purpleUserName(0),
                               userFirstNames[0] + " " + userLastNames[0] + ": Unsupported message type messageDice",
                               PURPLE_MESSAGE_SYSTEM, date),
        // ...followed by what it holds, as TDLib describes it
        ServGotImEvent(connection, purpleUserName(0),
                       "\n<font face=\"monospace\">messageDice {\n  emoji = \"\U0001F3B2\"\n}</font>",
                       PURPLE_MESSAGE_RECV, date)
    );

    // Telegram's own news of a message not shown in full, which nobody edited
    tgl.update(makeUpdateMessageContent(chatIds[0], messageId, makeDice(4)));
    tgl.verifyNoRequests();
    prpl.verifyNoEvents();
}

TEST_F(MessageEditTest, NotShownInThisSession)
{
    loginWithOneContact();

    tgl.update(makeUpdateMessageContent(chatIds[0], messageId, makeTextMessage("new")));
    tgl.update(makeUpdateDeleteMessages(chatIds[0], messageId, true, false));
    tgl.verifyNoRequests();
    prpl.verifyNoEvents();
}

TEST_F(MessageEditTest, CaptionEdited)
{
    loginWithOneContact();
    receivePhoto("old");

    tgl.update(makeUpdateMessageContent(chatIds[0], messageId, makePhoto("bleh", "new")));
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    prpl.verifyNoEvents();

    object_ptr<message> edited = makeMessage(messageId, userIds[0], chatIds[0], false, date,
                                             makePhoto("bleh", "new"));
    edited->edit_date_ = editDate;
    tgl.reply(std::move(edited));
    // The picture is the same, so only the caption is shown again, on the same line
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), purpleUserName(0),
        userFirstNames[0] + " " + userLastNames[0] + " edited the message from " +
        messageTime(date) + ": new",
        PURPLE_MESSAGE_SYSTEM, editDate
    ));
    tgl.verifyNoRequests();
}

TEST_F(MessageEditTest, CaptionRemoved)
{
    loginWithOneContact();
    receivePhoto("old");

    tgl.update(makeUpdateMessageContent(chatIds[0], messageId, makePhoto("bleh", "")));
    tgl.verifyRequest(getMessage(chatIds[0], messageId));

    object_ptr<message> edited = makeMessage(messageId, userIds[0], chatIds[0], false, date,
                                             makePhoto("bleh", ""));
    edited->edit_date_ = editDate;
    tgl.reply(std::move(edited));
    prpl.verifyEvents(
        ConversationWriteEvent(
            purpleUserName(0), purpleUserName(0),
            userFirstNames[0] + " " + userLastNames[0] + " removed the caption of the message from " +
            messageTime(date),
            PURPLE_MESSAGE_SYSTEM, editDate
        )
    );
    tgl.verifyNoRequests();
}

TEST_F(MessageEditTest, PhotoReplaced)
{
    loginWithOneContact();
    receivePhoto("caption");

    tgl.update(makeUpdateMessageContent(chatIds[0], messageId, makePhoto("other", "caption")));
    tgl.verifyRequest(getMessage(chatIds[0], messageId));

    object_ptr<message> edited = makeMessage(messageId, userIds[0], chatIds[0], false, date,
                                             makePhoto("other", "caption"));
    edited->edit_date_ = editDate;
    tgl.reply(std::move(edited));
    // A new picture is shown in full
    prpl.verifyEvents(
        ConversationWriteEvent(
            purpleUserName(0), purpleUserName(0),
            userFirstNames[0] + " " + userLastNames[0] + " edited the message from " +
            messageTime(date) + ":",
            PURPLE_MESSAGE_SYSTEM, editDate
        ),
        ServGotImEvent(
            connection, purpleUserName(0), "<a href=\"file://file:///path\">photo</a>\ncaption",
            PURPLE_MESSAGE_RECV, editDate
        )
    );
    tgl.verifyNoRequests();
}

#ifndef NoPidgin
TEST_F(MessageEditTest, DeletedWhileEditDownloads)
{
    loginWithOneContact();
    receivePhoto("caption");

    tgl.update(makeUpdateMessageContent(chatIds[0], messageId, makePhoto("other", "caption")));
    tgl.verifyRequest(getMessage(chatIds[0], messageId));

    std::vector<object_ptr<photoSize>> sizes;
    sizes.push_back(makePhotoSize(makeFile(fileId + 1, 10000, "", "other"), 640, 480));
    object_ptr<message> edited = makeMessage(messageId, userIds[0], chatIds[0], false, date,
        makeMessagePhoto(makePhotoWithSizes(std::move(sizes)), makeFormattedText("caption"), false, false, false));
    edited->edit_date_ = editDate;
    tgl.reply(std::move(edited));
    // Shown at once, the new picture's stand-in to be written over once it is here
    prpl.verifyEvents(
        ConversationWriteEvent(purpleUserName(0), purpleUserName(0),
                               userFirstNames[0] + " " + userLastNames[0] + " edited the message from " +
                               messageTime(date) + ":",
                               PURPLE_MESSAGE_SYSTEM, editDate),
        ServGotImEvent(connection, purpleUserName(0), "[photo]\ncaption", PURPLE_MESSAGE_RECV, editDate)
    );
    uint64_t download = tgl.verifyRequest(downloadFile(fileId + 1, 1, 0, 0, true));

    tgl.update(makeUpdateDeleteMessages(chatIds[0], messageId, true, false));
    prpl.verifyEvents(ConversationWriteEvent(purpleUserName(0), purpleUserName(0),
                                             "The message " + userFirstNames[0] + " " + userLastNames[0] + " sent at " + messageTime(date) +
                                             " has been deleted" + EDITED_NOTE,
                                             PURPLE_MESSAGE_SYSTEM, 0));

    // ...and not shown again once the picture is here, TDLib having it no more
    tgl.reply(download, makeFile(fileId + 1, 10000, "/path2", "other"));
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    tgl.reply(make_object<error>(404, "Not Found"));
    prpl.verifyNoEvents();
    tgl.verifyNoRequests();
}
#endif

#ifndef NoPidgin
// A caption edited while the photo comes: the notice leaves the message, waiting to be logged with
// the photo, as it is
TEST_F(MessageEditTest, CaptionEditedWhilePictureComes)
{
    setLogMarkersEnabled(true);
    loginWithOneContact();
    auto makeComing = [this](const std::string &path, const std::string &caption) {
        std::vector<object_ptr<photoSize>> sizes;
        sizes.push_back(makePhotoSize(makeFile(fileId, 10000, path), 640, 480));
        return makeMessagePhoto(makePhotoWithSizes(std::move(sizes)), makeFormattedText(caption), false, false,
                                false);
    };
    tgl.update(make_object<updateNewMessage>(makeMessage(messageId, userIds[0], chatIds[0], false, date,
                                                         makeComing("", "old"))));
    prpl.verifyEvents(
        NewConversationEvent(PURPLE_CONV_TYPE_IM, account, purpleUserName(0)),
        ServGotImEvent(connection, purpleUserName(0), "[photo]\nold<!--tdlib-message 1-->", PURPLE_MESSAGE_RECV,
                       date)
    );
    auto viewed = make_object<viewMessages>();
    viewed->chat_id_     = chatIds[0];
    viewed->message_ids_ = {messageId};
    viewed->force_read_  = true;
    auto fetched = make_object<downloadFile>();
    fetched->file_id_     = fileId;
    fetched->priority_    = 1;
    fetched->synchronous_ = true;
    uint64_t download = tgl.verifyRequests({std::move(viewed), std::move(fetched)})[1];

    tgl.update(makeUpdateMessageContent(chatIds[0], messageId, makeComing("", "new")));
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    object_ptr<message> edited = makeMessage(messageId, userIds[0], chatIds[0], false, date, makeComing("", "new"));
    edited->edit_date_ = editDate;
    tgl.reply(std::move(edited));
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), purpleUserName(0),
        userFirstNames[0] + " " + userLastNames[0] + " edited the message from " + messageTime(date) + ": " +
        markEditVersion("new", true),
        PURPLE_MESSAGE_SYSTEM, editDate
    ));

    // The photo here, the message cannot be written over itself here: logged as it was shown
    tgl.reply(download, makeFile(fileId, 10000, "/path"));
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    edited = makeMessage(messageId, userIds[0], chatIds[0], false, date, makeComing("/path", "new"));
    edited->edit_date_ = editDate;
    tgl.reply(std::move(edited));
    std::string logged = "<!--tdlib-log-only-->[photo]\nold<!--tdlib-message 1 " + std::to_string(date) +
                         "--><!--/tdlib-log-only-->";
    prpl.verifyEvents(ConversationWriteEvent(purpleUserName(0), purpleUserName(0), logged, PURPLE_MESSAGE_RECV,
                                             date));
}
#endif

TEST_F(MessageEditTest, Deleted)
{
    loginWithOneContact();
    receiveText("text");

    // Merely dropped from TDLib's cache
    tgl.update(makeUpdateDeleteMessages(chatIds[0], messageId, false, true));
    prpl.verifyNoEvents();

    tgl.update(makeUpdateDeleteMessages(chatIds[0], messageId, true, false));
    prpl.verifyEvents(
        ConversationWriteEvent(
            purpleUserName(0), purpleUserName(0),
            "The message " + userFirstNames[0] + " " + userLastNames[0] + " sent at " + messageTime(date) +
            " has been deleted",
            PURPLE_MESSAGE_SYSTEM, 0
        )
    );

    // Gone, so a second deletion has nothing to report
    tgl.update(makeUpdateDeleteMessages(chatIds[0], messageId, true, false));
    prpl.verifyNoEvents();
    tgl.verifyNoRequests();
}

TEST_F(MessageEditTest, EditedAndDeletedWhilePending)
{
    const int64_t replyId   = 2;
    const int64_t repliedId = 1000;
    loginWithOneContact();

    // Waiting for the message it replies to
    object_ptr<message> reply = makeMessage(replyId, userIds[0], chatIds[0], false, date,
                                            makeTextMessage("old"));
    reply->reply_to_ = makeReplyTo(repliedId);
    tgl.update(make_object<updateNewMessage>(std::move(reply)));
    tgl.verifyRequest(getMessage(chatIds[0], repliedId));

    // Text takes the old one's place quietly
    tgl.update(makeUpdateMessageContent(chatIds[0], replyId, makeTextMessage("new")));
    tgl.verifyNoRequests();
    prpl.verifyNoEvents();

    tgl.update(makeUpdateDeleteMessages(chatIds[0], replyId, true, false));
    prpl.verifyNoEvents();

    // ...and when it could be shown, nobody missed it
    tgl.reply(makeMessage(repliedId, userIds[0], chatIds[0], false, date - 1, makeTextMessage("source")));
    prpl.verifyNoEvents();
    tgl.verifyNoRequests();
}

TEST_F(MessageEditTest, EditedWhilePending)
{
    const int64_t replyId   = 2;
    const int64_t repliedId = 1000;
    loginWithOneContact();

    object_ptr<message> reply = makeMessage(replyId, userIds[0], chatIds[0], false, date,
                                            makeTextMessage("old"));
    reply->reply_to_ = makeReplyTo(repliedId);
    tgl.update(make_object<updateNewMessage>(std::move(reply)));
    tgl.verifyRequest(getMessage(chatIds[0], repliedId));

    tgl.update(makeUpdateMessageContent(chatIds[0], replyId, makeTextMessage("new")));
    tgl.verifyNoRequests();
    prpl.verifyNoEvents();

    tgl.reply(makeMessage(repliedId, userIds[0], chatIds[0], false, date - 1, makeTextMessage("source")));
    prpl.verifyEvents(ServGotImEvent(
        connection, purpleUserName(0),
        fmt::format(replyPattern, userFirstNames[0] + " " + userLastNames[0], "source", "new"),
        PURPLE_MESSAGE_RECV, date
    ));
    tgl.verifyRequest(viewMessages(chatIds[0], {replyId}, nullptr, true));
    prpl.verifyNoEvents();
}

// A message a tab is filled with has what its latest edit changed; edited again before it is shown,
// as while what it replies to is fetched, that is no longer its latest edit
TEST_F(MessageEditTest, EditedAgainWhilePending)
{
    TestTransceiver backend;
    TdTransceiver   transceiver(nullptr, nullptr, &backend);
    TdAccountData   data(account, transceiver);
    const ChatId    chatId = getChatId(*makeMessage(messageId, userIds[0], chatIds[0], false, date, nullptr));
    const MessageId id     = MessageId::fromString(std::to_string(messageId).c_str());

    ShownMessage shown;
    shown.content = "One two";
    data.addShownMessage(chatId, id, std::move(shown));
    IncomingMessage queued;
    queued.message        = makeMessage(messageId, userIds[0], chatIds[0], false, date, makeTextMessage("One two"));
    queued.wordsBefore    = "One two";
    queued.formattingOnly = true;
    data.pendingMessages.addPendingMessage(std::move(queued), PendingMessageQueue::Append);

    ::updateMessageContent(data, chatId, id, makeTextMessage("One two three"));
    const IncomingMessage *pending = data.pendingMessages.findPendingMessage(chatId, id);
    ASSERT_NE(nullptr, pending);
    EXPECT_EQ("One two three", static_cast<const messageText &>(*pending->message->content_).text_->text_);
    EXPECT_EQ("", pending->wordsBefore);
    EXPECT_FALSE(pending->formattingOnly);
    backend.verifyNoRequests();
}

// In Pidgin, where its tab can be scrolled to the message, the notices link to it
TEST_F(MessageEditTest, NoticesLinkToMessage)
{
    setJumpLinksEnabled(true);
    loginWithOneContact();
    receiveText("old");
    std::string link = "tdlib-message://%2B" + selfPhoneNumber + "/" + std::to_string(chatIds[0]) + "/" +
                       std::to_string(messageId);

    tgl.update(makeUpdateMessageContent(chatIds[0], messageId, makeTextMessage("new")));
    tgl.verifyRequest(getMessage(chatIds[0], messageId));
    object_ptr<message> edited = makeMessage(messageId, userIds[0], chatIds[0], false, date,
                                             makeTextMessage("new"));
    edited->edit_date_ = editDate;
    tgl.reply(std::move(edited));
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), purpleUserName(0),
        userFirstNames[0] + " " + userLastNames[0] + " edited the message from <a href=\"" + link + "\">" +
        messageTime(date) + "</a>: new",
        PURPLE_MESSAGE_SYSTEM, editDate
    ));

    tgl.update(makeUpdateDeleteMessages(chatIds[0], messageId, true, false));
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), purpleUserName(0),
        "The message " + userFirstNames[0] + " " + userLastNames[0] + " sent at <a href=\"" + link + "\">" +
        messageTime(date) + "</a> has been deleted <font size=\"2\"><i>(<a href=\"" + link +
        "/versions\">edited</a>)</i></font>",
        PURPLE_MESSAGE_SYSTEM, 0
    ));
    setJumpLinksEnabled(false);
}

// A tab filled anew is written a few messages at a time, those come meanwhile after them; closed
// before all are, only those are left
TEST_F(MessageEditTest, QueueTakenInPortions)
{
    PendingMessageQueue queue;
    const ChatId        chatId = ChatId::fromString("100");
    queue.setChatNotReady(chatId);
    auto add = [&](int64_t id, bool redrawn) {
        IncomingMessage queued;
        queued.message             = make_object<message>();
        queued.message->id_        = id;
        queued.message->chat_id_   = chatId.value();
        queued.messageInfo.redrawn = redrawn;
        queue.addReadyMessage(std::move(queued), PendingMessageQueue::Append);
    };
    for (int64_t id: {1, 2, 3, 4, 5})
        add(id, true);

    std::vector<IncomingMessage> taken;
    queue.takeReadyMessages(chatId, 2, taken);
    ASSERT_EQ(2u, taken.size());
    EXPECT_EQ(1, taken[0].message->id_);
    EXPECT_EQ(2, taken[1].message->id_);
    EXPECT_FALSE(queue.isChatReady(chatId));

    add(6, false);
    queue.takeReadyMessages(chatId, 2, taken);
    ASSERT_EQ(2u, taken.size());
    EXPECT_EQ(3, taken[0].message->id_);
    EXPECT_EQ(1u, queue.countRedrawnMessages(chatId));

    queue.takeRedrawnMessages(chatId, taken);
    ASSERT_EQ(1u, taken.size());
    EXPECT_EQ(5, taken[0].message->id_);
    EXPECT_EQ(0u, queue.countRedrawnMessages(chatId));
    queue.setChatReady(chatId, taken);
    ASSERT_EQ(1u, taken.size());
    EXPECT_EQ(6, taken[0].message->id_);
    EXPECT_TRUE(queue.isChatReady(chatId));
}

// One that waits, as for the message it replies to, holds those after it, and the tab is not taken
// for filled till it comes
TEST_F(MessageEditTest, QueueWaitsForMessage)
{
    PendingMessageQueue queue;
    const ChatId        chatId = ChatId::fromString("100");
    queue.setChatNotReady(chatId);
    for (int64_t id: {1, 2, 3}) {
        IncomingMessage queued;
        queued.message             = make_object<message>();
        queued.message->id_        = id;
        queued.message->chat_id_   = chatId.value();
        queued.messageInfo.redrawn = true;
        if (id == 2)
            queue.addPendingMessage(std::move(queued), PendingMessageQueue::Append);
        else
            queue.addReadyMessage(std::move(queued), PendingMessageQueue::Append);
    }

    std::vector<IncomingMessage> taken;
    queue.takeReadyMessages(chatId, 5, taken);
    ASSERT_EQ(1u, taken.size());
    EXPECT_EQ(2u, queue.countRedrawnMessages(chatId));
    queue.takeReadyMessages(chatId, 5, taken);
    EXPECT_TRUE(taken.empty());

    queue.setMessageReady(chatId, messageIdOf(2), taken);
    EXPECT_TRUE(taken.empty());
    queue.takeReadyMessages(chatId, 5, taken);
    ASSERT_EQ(2u, taken.size());
    EXPECT_EQ(2, taken[0].message->id_);
    EXPECT_EQ(0u, queue.countRedrawnMessages(chatId));
}

// Disconnected, what was still to fill a tab is dropped if it is closed, not to open it again
TEST_F(MessageEditTest, ClosedTabNotFilledAtDisconnect)
{
    TestTransceiver              backend;
    TdTransceiver                transceiver(nullptr, nullptr, &backend);
    TdAccountData                data(account, transceiver);
    std::vector<IncomingMessage> left(2);
    for (IncomingMessage &queued: left) {
        queued.message           = makeMessage(messageId, userIds[0], chatIds[0], true, date, makeTextMessage("text"));
        queued.message->chat_id_ = chatIds[0];
    }
    left[0].messageInfo.redrawn = true;
    endFilling(left, data);
    EXPECT_FALSE(left[0].message);
    EXPECT_TRUE(left[1].message);
}

// As the account has it, a few at a time unless changed, but for a conversation that chose otherwise
TEST_F(MessageEditTest, FillingChosenPerConversation)
{
    loginWithOneContact();
    PurpleBuddy *buddy = purple_find_buddy(account, purpleUserName(0).c_str());
    ASSERT_NE(nullptr, buddy);
    PurpleBlistNode *node = PURPLE_BLIST_NODE(buddy);

    EXPECT_TRUE(fillsInPortions(account, node));
    purple_account_set_bool(account, "fill-in-portions", FALSE);
    EXPECT_FALSE(fillsInPortions(account, node));
    EXPECT_FALSE(fillsInPortions(account, nullptr));

    auto pick = [this, node](const char *label) {
        GList *actions = pluginInfo().blist_node_menu(node);
        bool   found   = false;
        for (GList *entry = actions; entry; entry = entry->next) {
            auto *action = static_cast<PurpleMenuAction *>(entry->data);
            if (action && !g_strcmp0(action->label, label)) {
                found = true;
                reinterpret_cast<void (*)(PurpleBlistNode *, gpointer)>(action->callback)(node, action->data);
            }
        }
        g_list_free_full(actions, (GDestroyNotify)purple_menu_action_free);
        return found;
    };
    EXPECT_TRUE(pick("[ ] Fill the tab a few messages at a time"));
    EXPECT_STREQ("portions", purple_blist_node_get_string(node, "tdlib-fill-tab"));
    EXPECT_TRUE(fillsInPortions(account, node));
    purple_account_set_bool(account, "fill-in-portions", TRUE);
    EXPECT_TRUE(pick("[x] Fill the tab a few messages at a time"));
    EXPECT_FALSE(fillsInPortions(account, node));
    EXPECT_TRUE(fillsInPortions(account, nullptr));
}

// A line's pictures are read only once it is known to be shown
TEST_F(MessageEditTest, LoggedPicturesLoadedWhenAsked)
{
    gchar *dir = g_dir_make_tmp("logged-pictures-XXXXXX", nullptr);
    ASSERT_NE(nullptr, dir);
    std::string picture = std::string(dir) + "/photo.jpg";
    ASSERT_TRUE(g_file_set_contents(picture.c_str(), "JPEG", -1, nullptr));
    gchar *uri = g_filename_to_uri(picture.c_str(), nullptr, nullptr);
    setLogContent("<span style=\"color: #A82F2F\"><span style=\"font-size: smaller\">(10:00:00)</span> <b>Ann:</b>"
                  "</span> \n<!--tdlib-img 7 " + std::string(uri) + "-->\nFrost<!--tdlib-message 1048576--><br>\n",
                  1793000000);
    g_free(uri);

    std::vector<LoggedLine> lines = readLoggedLines(account, PURPLE_CONV_TYPE_IM, "Ann", 0);
    setLogContent("", 0);
    ASSERT_EQ(1u, lines.size());
    EXPECT_TRUE(lines[0].imageIds.empty());
    EXPECT_NE(std::string::npos, lines[0].html.find("<!--tdlib-img 7")) << lines[0].html;

    loadLoggedPictures(lines[0]);
    ASSERT_EQ(1u, lines[0].imageIds.size());
    EXPECT_NE(std::string::npos, lines[0].html.find("<img id=\"" + std::to_string(lines[0].imageIds[0]) + "\">"))
        << lines[0].html;
    EXPECT_EQ(std::string::npos, lines[0].html.find("tdlib-img")) << lines[0].html;

    g_unlink(picture.c_str());
    g_rmdir(dir);
    g_free(dir);
}

// The window of a message's versions, as clicking "edited" after it in Pidgin's tab opens it: from
// the log, the message as sent, then the edit, its change marked
TEST_F(MessageEditTest, VersionsFromLog)
{
    setJumpLinksEnabled(true);
    setInfoWindowsUnseen(true);
    loginWithOneContact();
    receiveText("old");
    if (!canShowInfoWindows()) {
        setInfoWindowsUnseen(false);
        setJumpLinksEnabled(false);
        GTEST_SKIP() << "Built without Pidgin, which has the window";
    }
    std::string link = "tdlib-message://%2B" + selfPhoneNumber + "/" + std::to_string(chatIds[0]) + "/" +
                       std::to_string(messageId);
    setLogContent(
        "<span style=\"color: #A82F2F\"><span style=\"font-size: smaller\">(" + messageTime(date) +
        ")</span> <b>Ann:</b></span> old<!--tdlib-message " + std::to_string(messageId) + "--><br>\n"
        "<span style=\"font-size: smaller\">(" + messageTime(editDate) + ")</span><b> <!--tdlib-log-only-->"
        "Ann edited the message from <a href=\"" + link + "\">" + messageTime(date) + "</a>: "
        "<!--tdlib-edit-->new<!--/tdlib-edit--><!--/tdlib-log-only--></b><br>\n",
        date - 100);

    PurpleTdClient *client = PurpleTdClient::findConnected(purple_account_get_username(account));
    ASSERT_NE(nullptr, client);
    ASSERT_TRUE(client->showMessageVersions(ChatId::fromString(std::to_string(chatIds[0]).c_str()),
                                            MessageId::fromString(std::to_string(messageId).c_str())));
    std::string   key    = "versions/+" + selfPhoneNumber + "/" + std::to_string(chatIds[0]) + "/" +
                           std::to_string(messageId);
    InfoWindowRef window = findInfoWindow(key);
    ASSERT_NE(nullptr, window);
    MessageVersion sent, edited;
    sent.when   = date;
    sent.html   = "old";
    edited.when = editDate;
    edited.html = "new";
    edited.edit = true;
    std::string removed, added;
    getChangeColors(nullptr, removed, added);
    EXPECT_EQ(formatMessageVersions({sent, edited}, removed, added), getInfoTabText(window, 0));
    EXPECT_NE(std::string::npos, getInfoTabText(window, 0).find("<b>Edited</b>"));

    // Edited again while the window is open, then clicked again: brought up with the new version too
    setLogContent(
        "<span style=\"color: #A82F2F\"><span style=\"font-size: smaller\">(" + messageTime(date) +
        ")</span> <b>Ann:</b></span> old<!--tdlib-message " + std::to_string(messageId) + "--><br>\n"
        "<span style=\"font-size: smaller\">(" + messageTime(editDate) + ")</span><b> Ann edited the message "
        "from <a href=\"" + link + "\">" + messageTime(date) + "</a>: <!--tdlib-edit-->new<!--/tdlib-edit--></b><br>\n"
        "<span style=\"font-size: smaller\">(" + messageTime(editDate + 60) + ")</span><b> Ann edited the "
        "message from <a href=\"" + link + "\">" + messageTime(date) + "</a>: <!--tdlib-edit-->newer<!--/tdlib-edit-->"
        "</b><br>\n",
        date - 100);
    ASSERT_TRUE(client->showMessageVersions(ChatId::fromString(std::to_string(chatIds[0]).c_str()),
                                            MessageId::fromString(std::to_string(messageId).c_str())));
    EXPECT_EQ(window, findInfoWindow(key));
    MessageVersion newer;
    newer.when = editDate + 60;
    newer.html = "newer";
    newer.edit = true;
    EXPECT_EQ(formatMessageVersions({sent, edited, newer}, removed, added), getInfoTabText(window, 0));

    closeInfoWindow(key);
    setLogContent("", 0);
    setInfoWindowsUnseen(false);
    setJumpLinksEnabled(false);
}

// A picture left out of the log, named there by its file in TDLib's cache: read from there for each
// version of its caption, and left out, not shown as its comment, once the file is gone
TEST_F(MessageEditTest, VersionsWithPictureLeftToCache)
{
    setJumpLinksEnabled(true);
    setInfoWindowsUnseen(true);
    loginWithOneContact();
    receiveText("old");
    if (!canShowInfoWindows()) {
        setInfoWindowsUnseen(false);
        setJumpLinksEnabled(false);
        GTEST_SKIP() << "Built without Pidgin, which has the window";
    }
    gchar *dir = g_dir_make_tmp("versions-picture-XXXXXX", nullptr);
    ASSERT_NE(nullptr, dir);
    std::string picture = std::string(dir) + "/photo 1.jpg";
    ASSERT_TRUE(g_file_set_contents(picture.c_str(), "JPEG", -1, nullptr));
    gchar      *uri     = g_filename_to_uri(picture.c_str(), nullptr, nullptr);
    std::string link    = "tdlib-message://%2B" + selfPhoneNumber + "/" + std::to_string(chatIds[0]) + "/" +
                          std::to_string(messageId);
    std::string log     =
        "<span style=\"color: #A82F2F\"><span style=\"font-size: smaller\">(" + messageTime(date) +
        ")</span> <b>Ann:</b></span> \n<!--tdlib-img 7 " + uri + "-->\nFrost<!--tdlib-message " +
        std::to_string(messageId) + "--><br>\n"
        "<span style=\"font-size: smaller\">(" + messageTime(editDate) + ")</span><b> Ann edited the message "
        "from <a href=\"" + link + "\">" + messageTime(date) + "</a>: <!--tdlib-edit caption-->Snow"
        "<!--/tdlib-edit--></b><br>\n";
    // Another message's, which the window has no use for
    log += "<span style=\"color: #A82F2F\"><span style=\"font-size: smaller\">(" + messageTime(editDate) +
        ")</span> <b>Ann:</b></span> \n<!--tdlib-img 8 " + std::string(uri) + "-->\nIce<!--tdlib-message " +
        std::to_string(messageId + 1) + "--><br>\n";
    g_free(uri);
    setLogContent(log, date - 100);

    PurpleTdClient *client = PurpleTdClient::findConnected(purple_account_get_username(account));
    ASSERT_NE(nullptr, client);
    ChatId    chatId = ChatId::fromString(std::to_string(chatIds[0]).c_str());
    MessageId shown  = MessageId::fromString(std::to_string(messageId).c_str());
    int       before = purple_imgstore_add_with_id(g_strdup("x"), 1, "x");
    ASSERT_TRUE(client->showMessageVersions(chatId, shown));
    EXPECT_EQ(before + 2, purple_imgstore_add_with_id(g_strdup("x"), 1, "x")); // only its own between them
    std::string   key    = "versions/+" + selfPhoneNumber + "/" + std::to_string(chatIds[0]) + "/" +
                           std::to_string(messageId);
    InfoWindowRef window = findInfoWindow(key);
    ASSERT_NE(nullptr, window);
    std::string text = getInfoTabText(window, 0);
    EXPECT_EQ(std::string::npos, text.find("tdlib-img")) << text;
    size_t first = text.find("<img id=\"");
    ASSERT_NE(std::string::npos, first) << text;
    EXPECT_NE(std::string::npos, text.find("<img id=\"", first + 1)) << text;
    closeInfoWindow(key);

    // Let go of by TDLib's cache: the captions only
    g_unlink(picture.c_str());
    ASSERT_TRUE(client->showMessageVersions(chatId, shown));
    window = findInfoWindow(key);
    ASSERT_NE(nullptr, window);
    text = getInfoTabText(window, 0);
    EXPECT_EQ(std::string::npos, text.find("tdlib-img")) << text;
    EXPECT_EQ(std::string::npos, text.find("<img")) << text;
    EXPECT_NE(std::string::npos, text.find("Snow")) << text;

    closeInfoWindow(key);
    g_rmdir(dir);
    g_free(dir);
    setLogContent("", 0);
    setInfoWindowsUnseen(false);
    setJumpLinksEnabled(false);
}

// An animated sticker converted in this session is named in the log by its own file, Telegram's
// Lottie, which is no picture to show: the conversion is shown while it is at hand, else nothing
TEST_F(MessageEditTest, VersionsWithConvertedSticker)
{
    setJumpLinksEnabled(true);
    setInfoWindowsUnseen(true);
    loginWithOneContact();
    receiveText("old");
    if (!canShowInfoWindows()) {
        setInfoWindowsUnseen(false);
        setJumpLinksEnabled(false);
        GTEST_SKIP() << "Built without Pidgin, which has the window";
    }
    gchar *dir = g_dir_make_tmp("versions-sticker-XXXXXX", nullptr);
    ASSERT_NE(nullptr, dir);
    std::string sticker = std::string(dir) + "/sticker.tgs";
    ASSERT_TRUE(g_file_set_contents(sticker.c_str(), "\x1F\x8B", 2, nullptr));
    int converted = purple_imgstore_add_with_id(g_strdup("GIF89a"), 6, nullptr);
    rememberImageFile(converted, sticker);
    gchar      *uri  = g_filename_to_uri(sticker.c_str(), nullptr, nullptr);
    std::string link = "tdlib-message://%2B" + selfPhoneNumber + "/" + std::to_string(chatIds[0]) + "/" +
                       std::to_string(messageId);
    std::string log  =
        "<span style=\"color: #A82F2F\"><span style=\"font-size: smaller\">(" + messageTime(date) +
        ")</span> <b>Ann:</b></span> \n<!--tdlib-img " + std::to_string(converted) + " " + uri +
        "-->\nWave<!--tdlib-message " + std::to_string(messageId) + "--><br>\n"
        "<span style=\"font-size: smaller\">(" + messageTime(editDate) + ")</span><b> Ann edited the message "
        "from <a href=\"" + link + "\">" + messageTime(date) + "</a>: <!--tdlib-edit caption-->Hi"
        "<!--/tdlib-edit--></b><br>\n";
    g_free(uri);
    setLogContent(log, date - 100);

    PurpleTdClient *client = PurpleTdClient::findConnected(purple_account_get_username(account));
    ASSERT_NE(nullptr, client);
    ChatId    chatId = ChatId::fromString(std::to_string(chatIds[0]).c_str());
    MessageId shown  = MessageId::fromString(std::to_string(messageId).c_str());
    ASSERT_TRUE(client->showMessageVersions(chatId, shown));
    std::string   key    = "versions/+" + selfPhoneNumber + "/" + std::to_string(chatIds[0]) + "/" +
                           std::to_string(messageId);
    InfoWindowRef window = findInfoWindow(key);
    ASSERT_NE(nullptr, window);
    std::string text = getInfoTabText(window, 0);
    std::string img  = "<img id=\"" + std::to_string(converted) + "\">";
    EXPECT_EQ(std::string::npos, text.find("tdlib-img")) << text;
    EXPECT_NE(std::string::npos, text.find(img)) << text;
    closeInfoWindow(key);

    // The conversion let go of: the sticker's file is not shown in its place
    deleteStoredImage(converted);
    ASSERT_TRUE(client->showMessageVersions(chatId, shown));
    window = findInfoWindow(key);
    ASSERT_NE(nullptr, window);
    text = getInfoTabText(window, 0);
    EXPECT_EQ(std::string::npos, text.find("tdlib-img")) << text;
    EXPECT_EQ(std::string::npos, text.find("<img")) << text;
    EXPECT_NE(std::string::npos, text.find("Hi")) << text;

    closeInfoWindow(key);
    g_unlink(sticker.c_str());
    g_rmdir(dir);
    g_free(dir);
    setLogContent("", 0);
    setInfoWindowsUnseen(false);
    setJumpLinksEnabled(false);
}
