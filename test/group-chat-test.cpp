#include "buildopt.h"
#include "fixture.h"
#include "libpurple-mock.h"
#include "td-client.h"
#include "pidgin-ui.h"
#include "member-mute.h"
#include "live-route.h"
#include "log-history.h"
#include "receiving.h"
#include <algorithm>
#include <glib/gstrfuncs.h>
#include <glib/gstdio.h>
#include <unistd.h>
#include <fmt/format.h>

static const char *NotificationWho = " ";

class GroupChatTest: public CommTest {
protected:
    const int32_t     groupId             = 700;
    const int64_t     groupChatId         = 7000;
    const std::string groupChatTitle      = "Title";
    const std::string groupChatPurpleName = "chat" + std::to_string(groupChatId);

    void loginWithBasicGroup();
};

void GroupChatTest::loginWithBasicGroup()
{
    login(
        {
            make_object<updateBasicGroup>(make_object<basicGroup>(
                groupId, 2, make_object<chatMemberStatusMember>(), true, 0
            )),
            make_object<updateNewChat>(makeChat(
                groupChatId, make_object<chatTypeBasicGroup>(groupId), groupChatTitle, nullptr, 0, 0, 0
            )),
            makeUpdateChatListMain(groupChatId)
        },
        make_object<users>(),
        make_object<chats>(1, std::vector<int64_t>(1, groupChatId)),
        {
            std::make_unique<AddChatEvent>(
                groupChatPurpleName, groupChatTitle, account, nullptr, nullptr
            ),
        },
        {
            make_object<getBasicGroupFullInfo>(groupId)
        }
    );
}

TEST_F(GroupChatTest, AddBasicGroupChatAtLogin)
{
    loginWithBasicGroup();
}

TEST_F(GroupChatTest, BasicGroupChatAppearsAfterLogin)
{
    login();

    tgl.update(make_object<updateBasicGroup>(make_object<basicGroup>(
        groupId, 2, make_object<chatMemberStatusMember>(), true, 0
    )));
    tgl.verifyNoRequests();

    tgl.update(make_object<updateNewChat>(makeChat(
        groupChatId, make_object<chatTypeBasicGroup>(groupId), groupChatTitle, nullptr, 0, 0, 0
    )));
    prpl.verifyNoEvents();
    tgl.verifyNoRequests();
    tgl.update(makeUpdateChatListMain(groupChatId));

    tgl.verifyRequest(getBasicGroupFullInfo(groupId));
    prpl.verifyEvents(AddChatEvent(
        groupChatPurpleName, groupChatTitle, account, nullptr, nullptr
    ));
}

// A group's picture, once downloaded, is the entry's
TEST_F(GroupChatTest, BasicGroupPhoto)
{
    constexpr int32_t fileId = 1234;
    const std::string path   = std::string(TEST_SOURCE_DIR) + "/test.webp";
    login();

    auto group           = make_object<basicGroup>();
    group->id_           = groupId;
    group->member_count_ = 2;
    group->status_       = make_object<chatMemberStatusMember>();
    group->is_active_    = true;
    tgl.update(make_object<updateBasicGroup>(std::move(group)));
    auto chat = makeChat(groupChatId, make_object<chatTypeBasicGroup>(groupId), groupChatTitle, nullptr, 0, 0, 0);
    chat->photo_ = make_object<chatPhotoInfo>();
    chat->photo_->small_ = makeFile(fileId, 10000);
    chat->photo_->big_   = makeFile(fileId + 1, 100000);
    tgl.update(make_object<updateNewChat>(std::move(chat)));
    uint64_t downloadId = tgl.verifyRequest(downloadFile(fileId, 1, 0, 0, true));
    // Asked again, as the chat is updated before TDLib says it is being downloaded
    tgl.update(makeUpdateChatListMain(groupChatId));
    tgl.verifyRequests({
        make_object<downloadFile>(fileId, 1, 0, 0, true),
        makeGetBasicGroupFullInfo(groupId)
    });
    prpl.verifyEvents(AddChatEvent(groupChatPurpleName, groupChatTitle, account, nullptr, nullptr));

    gchar *data = nullptr;
    gsize  size = 0;
    ASSERT_TRUE(g_file_get_contents(path.c_str(), &data, &size, nullptr));
    tgl.reply(downloadId, makeFile(fileId, size, path));
    prpl.verifyEvents(SetUserPhotoEvent(account, groupChatPurpleName, data, size));
    g_free(data);
}

TEST_F(GroupChatTest, ExistingBasicGroupChatAtLogin)
{
    GHashTable *components = g_hash_table_new_full (g_str_hash, g_str_equal, nullptr, g_free);
    g_hash_table_insert(components, (char *)"id", g_strdup((groupChatPurpleName).c_str()));
    purple_blist_add_chat(purple_chat_new(account, groupChatTitle.c_str(), components), nullptr, nullptr);
    prpl.discardEvents();

    auto groupChat = makeChat(
        groupChatId, make_object<chatTypeBasicGroup>(groupId), groupChatTitle, nullptr, 0, 0, 0
    );
    groupChat->positions_.push_back(make_object<chatPosition>(make_object<chatListMain>(), 1, false, nullptr));
    login(
        {
            make_object<updateBasicGroup>(make_object<basicGroup>(
                groupId, 2, make_object<chatMemberStatusMember>(), true, 0
            )),
            make_object<updateNewChat>(std::move(groupChat)),
        },
        make_object<users>(),
        make_object<chats>(1, std::vector<int64_t>(1, groupChatId)),
        {},
        {make_object<getBasicGroupFullInfo>(groupId)}
    );
}

TEST_F(GroupChatTest, BasicGroupReceiveTextAndReply)
{
    constexpr int32_t date[]       = {12345, 123456};
    constexpr int64_t messageId[]  = {10000, 10001};
    constexpr int     purpleChatId = 1;
    loginWithBasicGroup();

    tgl.update(standardUpdateUserNoPhone(0));
    tgl.update(make_object<updateNewMessage>(
        makeMessage(messageId[0], userIds[0], groupChatId, false, date[0], makeTextMessage("Hello"))
    ));
    tgl.verifyRequest(viewMessages(groupChatId, {messageId[0]}, nullptr, true));
    prpl.verifyEvents(
        ServGotJoinedChatEvent(connection, purpleChatId, groupChatPurpleName, groupChatTitle),
        ServGotChatEvent(connection, purpleChatId, purpleUserName(0),
                         "Hello", PURPLE_MESSAGE_RECV, date[0])
    );

    object_ptr<message> reply = makeMessage(messageId[1], selfId, groupChatId, true, date[1],
                                            makeTextMessage("Reply"));
    reply->reply_to_ = makeReplyTo(messageId[0]);
    tgl.update(make_object<updateNewMessage>(std::move(reply)));
    tgl.verifyRequest(getMessage(groupChatId, messageId[0]));
    prpl.verifyNoEvents();

    tgl.reply(makeMessage(messageId[0], userIds[0], groupChatId, false, date[0], makeTextMessage("Hello")));
    prpl.verifyEvents(ConversationWriteEvent(
        groupChatPurpleName, selfFirstName + " " + selfLastName,
        fmt::format(replyPattern, userFirstNames[0] + " " + userLastNames[0], "Hello", "Reply"),
        PURPLE_MESSAGE_SEND, date[1]
    ));
    tgl.verifyRequest(viewMessages(groupChatId, {messageId[1]}, nullptr, true));
}

#ifndef NoPidgin
// The tab's menu has all of the group's own menu in the buddy list, each item doing the same
TEST_F(GroupChatTest, TabMenuHasGroupMenu)
{
    loginWithBasicGroup();
    tgl.update(standardUpdateUserNoPhone(0));
    tgl.update(make_object<updateNewMessage>(
        makeMessage(10000, userIds[0], groupChatId, false, 12345, makeTextMessage("Hello"))
    ));
    tgl.verifyRequest(viewMessages(groupChatId, {10000}, nullptr, true));
    prpl.discardEvents();
    PurpleConversation *conv = purple_find_chat(connection, 1);
    PurpleChat         *chat = purple_blist_find_chat(account, groupChatPurpleName.c_str());
    ASSERT_NE(nullptr, conv);
    ASSERT_NE(nullptr, chat);

    std::vector<MenuItem> tabMenu = getTabMenuItems(conv);
    GList                *actions = pluginInfo().blist_node_menu(&chat->node);
    ASSERT_NE(nullptr, actions);
    for (GList *entry = actions; entry; entry = entry->next) {
        auto *action = static_cast<PurpleMenuAction *>(entry->data);
        if (action && action->label)
            EXPECT_EQ(1, std::count_if(tabMenu.begin(), tabMenu.end(), [action](const MenuItem &item) {
                return item.label == action->label;
            })) << action->label;
    }
    g_list_free_full(actions, (GDestroyNotify)purple_menu_action_free);

    auto mediaItem = std::find_if(tabMenu.begin(), tabMenu.end(), [](const MenuItem &item) {
        return item.label == "Stop downloading media automatically";
    });
    ASSERT_NE(tabMenu.end(), mediaItem);
    mediaItem->action();
    EXPECT_STREQ("no", purple_blist_node_get_string(&chat->node, "tdlib-download-media"));
}

TEST_F(GroupChatTest, BasicGroupReceivePhoto)
{
    const int32_t date         = 12345;
    const int64_t messageId    = 10001;
    const int32_t fileId       = 1234;
    constexpr int purpleChatId = 1;
    loginWithBasicGroup();

    tgl.update(standardUpdateUserNoPhone(0));
    tgl.update(make_object<updateNewMessage>(makeMessage(
        messageId, userIds[0], groupChatId, false, date,
        makeMessagePhoto(
            makePhotoRemote(fileId, 10000, 640, 480),
            make_object<formattedText>("photo", std::vector<object_ptr<textEntity>>()),
            false, false, false
        )
    )));
    // Shown at once, its stand-in to be written over once the photo is here
    prpl.verifyEvents(
        ServGotJoinedChatEvent(connection, purpleChatId, groupChatPurpleName, groupChatTitle),
        ServGotChatEvent(connection, 1, purpleUserName(0), "[photo]\nphoto", PURPLE_MESSAGE_RECV, date)
    );
    uint64_t download = tgl.verifyRequests({
        make_object<viewMessages>(groupChatId, std::vector<int64_t>(1, messageId), nullptr, true),
        make_object<downloadFile>(fileId, 1, 0, 0, true)
    })[1];

    tgl.reply(download, make_object<file>(
        fileId, 10000, 10000,
        make_object<localFile>("/path", true, true, false, true, 0, 10000, 10000),
        make_object<remoteFile>("beh", "bleh", false, true, 10000)
    ));
    tgl.verifyRequest(getMessage(groupChatId, messageId));
}
#endif

// A file fetched before it is shown, as in a group, that takes long, with file transfers chosen for
// files: none is made up to show how its fetching goes, a file transfer being no more than that
TEST_F(GroupChatTest, Document_LongDownload_StandardDownloadsConfigured)
{
    purple_account_set_string(account, "download-behaviour", "file-transfer");
    const int32_t date         = 12345;
    const int64_t messageId    = 10001;
    const int32_t fileId       = 1234;
    constexpr int purpleChatId = 1;
    loginWithBasicGroup();

    tgl.update(standardUpdateUserNoPhone(0));
    tgl.update(make_object<updateNewMessage>(makeMessage(messageId, userIds[0], groupChatId, false, date,
        makeMessageDocument("doc.file.name", "mime/type", makeFile(fileId, 10000), "caption"))));
    uint64_t downloadReqId = tgl.verifyRequest(downloadFile(fileId, 1, 0, 0, true));
    prpl.verifyNoEvents();

    tgl.update(make_object<updateFile>(make_object<file>(
        fileId, 10000, 10000,
        make_object<localFile>("/path", true, true, true, false, 0, 0, 2000),
        make_object<remoteFile>("beh", "bleh", false, true, 10000)
    )));

    tgl.runTimeouts();
    prpl.verifyEvents(
        ServGotJoinedChatEvent(connection, purpleChatId, groupChatPurpleName, groupChatTitle),
        ServGotChatEvent(connection, purpleChatId, purpleUserName(0), "caption", PURPLE_MESSAGE_RECV, date),
        ConversationWriteEvent(groupChatPurpleName, NotificationWho,
                               userFirstNames[0] + " " + userLastNames[0] +
                               ": Downloading doc.file.name [mime/type]",
                               PURPLE_MESSAGE_SYSTEM, date)
    );
    tgl.verifyRequest(viewMessages(groupChatId, {messageId}, nullptr, true));

    tgl.reply(downloadReqId, make_object<file>(
        fileId, 10000, 10000,
        make_object<localFile>("/path", true, true, false, true, 0, 10000, 10000),
        make_object<remoteFile>("beh", "bleh", false, true, 10000)
    ));
    prpl.verifyEvents(ServGotChatEvent(connection, purpleChatId, purpleUserName(0),
                                       "<a href=\"file://file:///path\">doc.file.name [mime/type]</a>",
                                       PURPLE_MESSAGE_RECV, date));
}

TEST_F(GroupChatTest, ExistingBasicGroupReceiveMessageAtLogin_WithMemberList_RemoveGroupMemberFromBuddies)
{
    constexpr int64_t messageId    = 10001;
    constexpr int32_t date         = 12345;
    constexpr int     purpleChatId = 2;

    GHashTable *table = g_hash_table_new_full (g_str_hash, g_str_equal, nullptr, g_free);
    g_hash_table_insert(table, (char *)"id", g_strdup((groupChatPurpleName).c_str()));
    purple_blist_add_chat(purple_chat_new(account, groupChatTitle.c_str(), table), nullptr, nullptr);

    // One of two group members saved as a buddy
    purple_blist_add_buddy(purple_buddy_new(account, purpleUserName(0).c_str(),
                                            (userFirstNames[0] + " " + userLastNames[0]).c_str()),
                           nullptr, nullptr, nullptr);
    PurpleGroup *transient = purple_group_new("Telegram: not in contacts");
    purple_blist_add_group(transient, nullptr);
    prpl.discardEvents();

    std::vector<object_ptr<chatMember>> members;
    members.push_back(makeChatMember(
        userIds[0],
        userIds[1],
        0,
        make_object<chatMemberStatusMember>(),
        nullptr
    ));
    members.push_back(makeChatMember(
        userIds[1],
        userIds[1],
        0,
        makeChatMemberStatusCreator("", false, true),
        nullptr
    ));
    members.push_back(makeChatMember(
        selfId,
        userIds[1],
        0,
        make_object<chatMemberStatusMember>(),
        nullptr
    ));

    auto chat = makeChat(
        groupChatId, make_object<chatTypeBasicGroup>(groupId), groupChatTitle, nullptr, 0, 0, 0
    );
    chat->positions_.push_back(make_object<chatPosition>(make_object<chatListMain>(), 1, false, nullptr));

    // Neither a contact: the one saved, as earlier versions saved anyone written with, goes where
    // such a buddy is kept now, once the chats are known
    auto user0 = standardUpdateUser(0);
    auto user1 = standardUpdateUser(1);
    user0->user_->is_contact_ = false;
    user1->user_->is_contact_ = false;

    chatsOpenedAtLogin = {groupChatId};
    login(
        {
            // Private chat with the buddy
            std::move(user0),
            standardPrivateChat(0, make_object<chatListMain>()),

            make_object<updateBasicGroup>(make_object<basicGroup>(
                groupId, 2, make_object<chatMemberStatusMember>(), true, 0
            )),
            make_object<updateNewChat>(std::move(chat)),
            make_object<updateNewMessage>(
                makeMessage(messageId, userIds[0], groupChatId, false, date, makeTextMessage("Hello"))
            ),
            std::move(user1)
        },
        make_object<users>(1, std::vector<int64_t>(1, userIds[0])),
        make_object<chats>(1, std::vector<int64_t>(1, groupChatId)),
        {
            std::make_unique<ServGotJoinedChatEvent>(connection, purpleChatId, groupChatPurpleName,
                                                     groupChatTitle),
            std::make_unique<ServGotChatEvent>(connection, purpleChatId, purpleUserName(0),
                                               "Hello", PURPLE_MESSAGE_RECV, date)
        },
        {
            make_object<getBasicGroupFullInfo>(groupId),
            make_object<viewMessages>(groupChatId, std::vector<int64_t>(1, messageId), nullptr, true),
            make_object<basicGroupFullInfo>(
                nullptr,
                "basic group",
                userIds[1],
                std::move(members),
                false, false, nullptr,
                std::vector<object_ptr<botCommands>>()
            )
        },
        {
            // One code path: adding chat users upon receiving getBasicGroupFullInfo reply, because the chat
            // window is already open due to the received message
            std::make_unique<ChatSetTopicEvent>(groupChatPurpleName, "basic group", ""),
            std::make_unique<ChatClearUsersEvent>(groupChatPurpleName),
            std::make_unique<ChatAddUserEvent>(
                groupChatPurpleName,
                // This user is in our contact list so his libpurple user name is used
                purpleUserName(0),
                "", PURPLE_CBFLAGS_NONE, false
            ),
            std::make_unique<ChatAddUserEvent>(
                groupChatPurpleName,
                // By user id, shown by the display name
                purpleUserName(1),
                "", PURPLE_CBFLAGS_FOUNDER, false
            ),
            std::make_unique<ChatAddUserEvent>(
                groupChatPurpleName,
                // This is us (with + to match account name)
                "+" + selfPhoneNumber,
                "", PURPLE_CBFLAGS_NONE, false
            ),
            std::make_unique<AddBuddyEvent>(purpleUserName(0), userFirstNames[0] + " " + userLastNames[0],
                                            account, nullptr, transient, nullptr),
            std::make_unique<AccountSetAliasEvent>(account, selfFirstName + " " + selfLastName),
            std::make_unique<ShowAccountEvent>(account)
        }
    );

    // Now remove the group member that is in buddy list from the buddy list
    PurpleBuddy *buddy = purple_find_buddy(account, purpleUserName(0).c_str());
    ASSERT_NE(nullptr, buddy);
    purple_blist_remove_buddy(buddy);
    prpl.discardEvents();
    // Normally there should be pluginInfo().remove_buddy to simulate user removing the buddy by hand.
    // But skip it and just say buddy's private chat is magically removed from chatListMain
    tgl.update(makeUpdateRemoveFromChatList(chatIds[0], make_object<chatListMain>()));

    prpl.verifyEvents(
        ChatSetTopicEvent(groupChatPurpleName, "basic group", ""),
        ChatClearUsersEvent(groupChatPurpleName),
        ChatAddUserEvent(
            groupChatPurpleName,
            // By user id, shown by the display name
            purpleUserName(0),
            "", PURPLE_CBFLAGS_NONE, false
        ),
        ChatAddUserEvent(
            groupChatPurpleName,
            purpleUserName(1),
            "", PURPLE_CBFLAGS_FOUNDER, false
        ),
        ChatAddUserEvent(
            groupChatPurpleName,
            "+" + selfPhoneNumber,
            "", PURPLE_CBFLAGS_NONE, false
        )
    );
}

TEST_F(GroupChatTest, SendMessageWithMemberList)
{
    constexpr int64_t messageId    = 10001;
    constexpr int32_t date         = 12345;
    constexpr int     purpleChatId = 1;

    std::vector<object_ptr<chatMember>> members;
    members.push_back(makeChatMember(
        userIds[0],
        userIds[1],
        0,
        make_object<chatMemberStatusMember>(),
        nullptr
    ));
    members.push_back(makeChatMember(
        userIds[1],
        userIds[1],
        0,
        makeChatMemberStatusCreator("", false, true),
        nullptr
    ));
    members.push_back(makeChatMember(
        selfId,
        userIds[1],
        0,
        make_object<chatMemberStatusMember>(),
        nullptr
    ));

    login(
        {
            make_object<updateBasicGroup>(make_object<basicGroup>(
                groupId, 2, make_object<chatMemberStatusMember>(), true, 0
            )),
            make_object<updateNewChat>(makeChat(
                groupChatId, make_object<chatTypeBasicGroup>(groupId), groupChatTitle, nullptr, 0, 0, 0
            )),
            makeUpdateChatListMain(groupChatId),
            standardUpdateUserNoPhone(0),
            standardUpdateUserNoPhone(1),
        },
        make_object<users>(),
        make_object<chats>(1, std::vector<int64_t>(1, groupChatId)),
        {
            std::make_unique<AddChatEvent>(
                groupChatPurpleName, groupChatTitle, account, nullptr, nullptr
            ),
        },
        {
            make_object<getBasicGroupFullInfo>(groupId),
            make_object<basicGroupFullInfo>(
                nullptr,
                "basic group",
                userIds[1],
                std::move(members),
                false, false, nullptr,
                std::vector<object_ptr<botCommands>>()
            )
        }
    );

    GHashTable *components = g_hash_table_new_full (g_str_hash, g_str_equal, nullptr, g_free);
    g_hash_table_insert(components, (char *)"id", g_strdup((groupChatPurpleName).c_str()));
    pluginInfo().join_chat(connection, components);
    g_hash_table_destroy(components);

    // Another code path: adding chat users upon opening chat, with basicGroupFullInfo before that
    prpl.verifyEvents(
        ServGotJoinedChatEvent(connection, purpleChatId, groupChatPurpleName, groupChatTitle),
        ChatSetTopicEvent(groupChatPurpleName, "basic group", ""),
        ChatClearUsersEvent(groupChatPurpleName),
        ChatAddUserEvent(
            groupChatPurpleName,
            purpleUserName(0),
            "", PURPLE_CBFLAGS_NONE, false
        ),
        ChatAddUserEvent(
            groupChatPurpleName,
            purpleUserName(1),
            "", PURPLE_CBFLAGS_FOUNDER, false
        ),
        ChatAddUserEvent(
            groupChatPurpleName,
            // This is us (with + to match account name)
            "+" + selfPhoneNumber,
            "", PURPLE_CBFLAGS_NONE, false
        ),
        PresentConversationEvent(groupChatPurpleName)
    );
    tgl.verifyNoRequests();

    ASSERT_EQ(0, pluginInfo().chat_send(connection, purpleChatId, "message", PURPLE_MESSAGE_SEND));
    tgl.verifyRequest(*makeSendMessage(
        groupChatId,
        0,
        nullptr,
        nullptr,
        nullptr,
        make_object<inputMessageText>(
            make_object<formattedText>("message", std::vector<object_ptr<textEntity>>()),
            nullptr,
            false
        )
    ));
    prpl.verifyNoEvents();

    tgl.update(make_object<updateNewMessage>(
        makeMessage(messageId, selfId, groupChatId, true, date, makeTextMessage("message"))
    ));
    tgl.verifyRequest(viewMessages(
        groupChatId,
        {messageId}, nullptr,
        true
    ));
    prpl.verifyEvents(ConversationWriteEvent(
        groupChatPurpleName, selfFirstName + " " + selfLastName,
        "message", PURPLE_MESSAGE_SEND, date
    ));

    // A reply to it, chosen in its menu
    PurpleConversation *conv = purple_find_chat(connection, purpleChatId);
    ASSERT_NE(nullptr, conv);
    purple_conversation_set_data(conv, "pidgin-ui-reply-to", g_strdup(std::to_string(messageId).c_str()));
    ASSERT_EQ(0, pluginInfo().chat_send(connection, purpleChatId, "reply", PURPLE_MESSAGE_SEND));
    auto replyTo = make_object<inputMessageReplyToMessage>();
    replyTo->message_id_ = messageId;
    tgl.verifyRequest(*makeSendMessage(
        groupChatId, 0, std::move(replyTo), nullptr, nullptr,
        make_object<inputMessageText>(
            make_object<formattedText>("reply", std::vector<object_ptr<textEntity>>()), nullptr, false
        )
    ));
    ASSERT_EQ(nullptr, purple_conversation_get_data(conv, "pidgin-ui-reply-to"));
}

TEST_F(GroupChatTest, JoinBasicGroupByInviteLink)
{
    const char *const LINK         = "https://t.me/joinchat/";
    constexpr int     purpleChatId = 1;
    login();

    // As if "Add chat" function in pidgin was used
    GHashTable *components = g_hash_table_new_full (g_str_hash, g_str_equal, nullptr, g_free);
    g_hash_table_insert(components, (char *)"id", g_strdup(""));
    g_hash_table_insert(components, (char *)"link", g_strdup(LINK));

    PurpleChat *chat = purple_chat_new(account, "old chat", components);
    purple_blist_add_chat(chat, nullptr, nullptr);
    prpl.discardEvents();

    // And now that chat is being joined
    pluginInfo().join_chat(connection, components);
    prpl.verifyNoEvents();

    uint64_t joinRequestId = tgl.verifyRequest(joinChatByInviteLink(LINK));

    // Success
    tgl.update(make_object<updateBasicGroup>(make_object<basicGroup>(
        groupId, 2, make_object<chatMemberStatusMember>(), true, 0
    )));
    prpl.verifyNoEvents();
    tgl.verifyNoRequests();

    auto chatUpdate = make_object<updateNewChat>(makeChat(
        groupChatId, make_object<chatTypeBasicGroup>(groupId), groupChatTitle, nullptr, 0, 0, 0
    ));
    chatUpdate->chat_->positions_.push_back(make_object<chatPosition>(make_object<chatListMain>(), 1, false, nullptr));
    tgl.update(std::move(chatUpdate));
    // Chat is added, list of members requested
    prpl.verifyEvents(AddChatEvent(
        groupChatPurpleName, groupChatTitle, account, nullptr, nullptr
    ));
    uint64_t groupInfoRequestId = tgl.verifyRequest(getBasicGroupFullInfo(groupId));

    // There will always be this "message" about joining the group
    tgl.update(make_object<updateNewMessage>(
        makeMessage(1, selfId, groupChatId, true, 12345, make_object<messageChatJoinByLink>())
    ));
    uint64_t viewMessagesRequestId = tgl.verifyRequest(viewMessages(
        groupChatId,
        {1}, nullptr,
        true
    ));

    // The message is shown in chat conversation
    prpl.verifyEvents(
        ServGotJoinedChatEvent(connection, purpleChatId, groupChatPurpleName, groupChatTitle),
        ConversationWriteEvent(groupChatPurpleName, NotificationWho,
                               selfFirstName + " " + selfLastName + " joined by an invite link",
                               PURPLE_MESSAGE_SYSTEM, 12345)
    );

    // Now reply to join group - original chat is removed
    tgl.reply(joinRequestId, makeChatJoined(groupChatId, makeChat(
        groupChatId, make_object<chatTypeBasicGroup>(groupId), groupChatTitle, nullptr, 0, 0, 0
    )));
    prpl.verifyEvents(RemoveChatEvent("", LINK));

    // Replying to group full info request with list of members
    tgl.update(standardUpdateUser(0));
    tgl.update(standardUpdateUser(1));
    std::vector<object_ptr<chatMember>> members;
    members.push_back(makeChatMember(
        userIds[0],
        userIds[1],
        0,
        make_object<chatMemberStatusMember>(),
        nullptr
    ));
    members.push_back(makeChatMember(
        userIds[1],
        userIds[1],
        0,
        makeChatMemberStatusCreator("", false, true),
        nullptr
    ));
    members.push_back(makeChatMember(
        selfId,
        userIds[1],
        0,
        make_object<chatMemberStatusMember>(),
        nullptr
    ));
    tgl.reply(groupInfoRequestId, make_object<basicGroupFullInfo>(
        nullptr,
                "basic group",
        userIds[1],
        std::move(members),
        false, false, nullptr,
                std::vector<object_ptr<botCommands>>()
    ));

    prpl.verifyEvents(
        ChatSetTopicEvent(groupChatPurpleName, "basic group", ""),
        ChatClearUsersEvent(groupChatPurpleName),
        ChatAddUserEvent(
            groupChatPurpleName,
            // By user id, shown by the display name
            purpleUserName(0),
            "", PURPLE_CBFLAGS_NONE, false
        ),
        ChatAddUserEvent(
            groupChatPurpleName,
            // By user id, shown by the display name
            purpleUserName(1),
            "", PURPLE_CBFLAGS_FOUNDER, false
        ),
        ChatAddUserEvent(
            groupChatPurpleName,
            // This is us (with + to match account name)
            "+" + selfPhoneNumber,
            "", PURPLE_CBFLAGS_NONE, false
        )
    );

    tgl.reply(viewMessagesRequestId, make_object<ok>());
}

TEST_F(GroupChatTest, GroupRenamed)
{
    const int64_t messageId    = 1;
    const int32_t date         = 1234;
    constexpr int purpleChatId = 1;

    loginWithBasicGroup();
    tgl.update(make_object<updateChatTitle>(groupChatId, "New Title"));
    prpl.verifyEvents(AliasChatEvent(groupChatPurpleName, "New Title"));

    tgl.update(standardUpdateUserNoPhone(0));
    tgl.update(make_object<updateNewMessage>(
        makeMessage(
            messageId, userIds[0], groupChatId, false, date,
            make_object<messageChatChangeTitle>("New Title")
        )
    ));
    tgl.verifyRequest(viewMessages(
        groupChatId,
        {messageId}, nullptr,
        true
    ));
    prpl.verifyEvents(
        ServGotJoinedChatEvent(connection, purpleChatId, groupChatPurpleName, "New Title"),
        ConversationWriteEvent(
            groupChatPurpleName, NotificationWho,
            userFirstNames[0] + " " + userLastNames[0] + " changed group name to New Title",
            PURPLE_MESSAGE_SYSTEM, date
        )
    );
}

TEST_F(GroupChatTest, AddContactByGroupChatName)
{
    loginWithBasicGroup();

    // We can normally get to know about a non-contact because it's in group members.
    // Here group chat member list never comes, but it doesn't matter.
    tgl.update(standardUpdateUser(1));

    // Adding him to contact list from group chat members
    PurpleBuddy *buddy = purple_buddy_new(account, (userFirstNames[1] + " " + userLastNames[1]).c_str(), "");
    purple_blist_add_buddy(buddy, nullptr, &standardPurpleGroup, nullptr);
    prpl.discardEvents();
    pluginInfo().add_buddy(connection, buddy, &standardPurpleGroup);

    // The buddy is deleted right away, to be replaced later
    prpl.verifyEvents(RemoveBuddyEvent(account, userFirstNames[1] + " " + userLastNames[1]));
    tgl.verifyRequest(*makeAddContact(userIds[1], "", userFirstNames[1], userLastNames[1]));

    tgl.reply(make_object<ok>());
    tgl.verifyRequest(createPrivateChat(userIds[1], false));
    // The rest is tested elsewhere
}

TEST_F(GroupChatTest, CreateRemoveBasicGroupInAnotherClient)
{
    constexpr int32_t date[]       = {12345, 123456};
    constexpr int64_t messageId[]  = {10000, 10001};
    constexpr int     purpleChatId = 2;
    loginWithOneContact();

    tgl.update(make_object<updateBasicGroup>(make_object<basicGroup>(
        groupId, 2, makeChatMemberStatusCreator("", false, true), true, 0
    )));
    tgl.verifyNoRequests();

    tgl.update(make_object<updateNewChat>(makeChat(
        groupChatId, make_object<chatTypeBasicGroup>(groupId), groupChatTitle, nullptr, 0, 0, 0
    )));
    prpl.verifyNoEvents();
    tgl.verifyNoRequests();

    std::vector<int64_t> members = {selfId, userIds[0]};
    tgl.update(make_object<updateNewMessage>(
        makeMessage(messageId[0], selfId, groupChatId, true, date[0],
                    make_object<messageBasicGroupChatCreate>(groupChatTitle, std::move(members)))
    ));
    tgl.verifyRequest(viewMessages(groupChatId, {messageId[0]}, nullptr, true));
    prpl.verifyEvents(
        AddChatEvent(groupChatPurpleName, groupChatTitle, account, notJoinedGroup(), nullptr),
        ServGotJoinedChatEvent(connection, purpleChatId, groupChatPurpleName, groupChatTitle),
        ConvSetTitleEvent(groupChatPurpleName, groupChatTitle),
        ConversationWriteEvent(groupChatPurpleName, NotificationWho,
                               selfFirstName + " " + selfLastName + " created " + groupChatTitle,
                               PURPLE_MESSAGE_SYSTEM, date[0])
    );

    tgl.update(makeUpdateChatListMain(groupChatId));
    tgl.verifyRequest(getBasicGroupFullInfo(groupId));
    prpl.verifyEvents(AddChatEvent(
        groupChatPurpleName, groupChatTitle, account, nullptr, nullptr
    ));

    tgl.update(make_object<updateBasicGroupFullInfo>(
        groupId,
        make_object<basicGroupFullInfo>(nullptr, "basic group", selfId,
            std::vector<object_ptr<chatMember>>(), false, false, nullptr,
            std::vector<object_ptr<botCommands>>())
    ));
    tgl.update(make_object<updateBasicGroup>(make_object<basicGroup>(
        groupId, 0,
        makeChatMemberStatusCreator("", false, false), // We are no longer group member
        true, 0
    )));

    tgl.update(make_object<updateNewMessage>(
        makeMessage(messageId[1], selfId, groupChatId, true, date[1],
                    make_object<messageChatDeleteMember>(selfId))
    ));
    tgl.verifyRequest(viewMessages(groupChatId, {messageId[1]}, nullptr, true));
    prpl.verifyEvents(
        ChatSetTopicEvent(groupChatPurpleName, "basic group", ""),
        ChatClearUsersEvent(groupChatPurpleName),
        ConversationWriteEvent(groupChatPurpleName, NotificationWho,
                               selfFirstName + " " + selfLastName + " left",
                               PURPLE_MESSAGE_SYSTEM, date[1])
    );

    tgl.update(makeUpdateRemoveFromChatList(groupChatId, make_object<chatListMain>()));
    prpl.verifyEvents(RemoveChatEvent(groupChatPurpleName, ""));

    // There is a check that fails message sending if we are not a group member
    ASSERT_LT(pluginInfo().chat_send(connection, purpleChatId, "message", PURPLE_MESSAGE_SEND), 0);
}

TEST_F(GroupChatTest, DeleteBasicGroup_Creator)
{
    loginWithBasicGroup();
    tgl.update(make_object<updateBasicGroup>(make_object<basicGroup>(
        groupId, 2, makeChatMemberStatusCreator("", false, true), true, 0
    )));
    constexpr int64_t shownId = 10001;
    tgl.update(make_object<updateNewMessage>(makeMessage(shownId, userIds[0], groupChatId, false, 12345,
                                                         makeTextMessage("Hello"))));
    prpl.discardEvents();
    tgl.verifyRequest(viewMessages(groupChatId, {shownId}, nullptr, true));
    PurpleChat *chat = purple_blist_find_chat(account, groupChatPurpleName.c_str());
    ASSERT_NE(nullptr, chat);
    GList *actions = pluginInfo().blist_node_menu(&chat->node);

    nodeMenuAction(&chat->node, actions, "Delete group");
    prpl.verifyEvents(RequestActionEvent(connection, account, nullptr, nullptr, 2));
    prpl.requestedAction("_No");
    tgl.verifyNoRequests();
    prpl.verifyNoEvents();

    nodeMenuAction(&chat->node, actions, "Delete group");
    prpl.verifyEvents(RequestActionEvent(connection, account, nullptr, nullptr, 2));
    prpl.requestedAction("_Yes");
    {
        auto files = make_object<optimizeStorage>();
        files->chat_ids_ = {groupChatId};
        tgl.verifyRequests({
            make_object<deleteChatHistory>(groupChatId, true, false),
            std::move(files),
            make_object<leaveChat>(groupChatId)
        });
    }
    prpl.verifyEvents(RemoveChatEvent(groupChatPurpleName, ""));
    // TDLib's news of the messages deleted then opens no tab to tell of them, which would be logged
    tgl.update(makeUpdateDeleteMessages(groupChatId, shownId, true, false));
    prpl.verifyNoEvents();

    g_list_free_full(actions, (GDestroyNotify)purple_menu_action_free);
}

// Ours, sent just before the group was deleted, is not logged once sent: nothing of it is
TEST_F(GroupChatTest, DeleteBasicGroup_SentNotLogged)
{
    const int64_t tempId  = 0x100001;
    const int64_t finalId = 0x200000;
    setLogMarkersEnabled(true);
    loginWithBasicGroup();
    PurpleChat *chat = purple_blist_find_chat(account, groupChatPurpleName.c_str());
    ASSERT_NE(nullptr, chat);
    // Its tab open, and logging
    tgl.update(make_object<updateNewMessage>(makeMessage(0x100000, userIds[0], groupChatId, false, 12340,
                                                         makeTextMessage("Hi"))));
    tgl.verifyRequest(viewMessages(groupChatId, {0x100000}, nullptr, true));
    PurpleConversation *conv = purple_find_conversation_with_account(PURPLE_CONV_TYPE_CHAT,
                                                                     groupChatPurpleName.c_str(), account);
    ASSERT_NE(nullptr, conv);
    purple_conversation_set_logging(conv, TRUE);
    prpl.discardEvents();

    object_ptr<message> pending = makeMessage(tempId, selfId, groupChatId, true, 12345, makeTextMessage("Bye"));
    pending->sending_state_ = make_object<messageSendingStatePending>();
    tgl.update(make_object<updateNewMessage>(std::move(pending)));
    prpl.discardEvents();
    tgl.verifyRequest(viewMessages(groupChatId, {tempId}, nullptr, true));
    takeLoggedMessages();

    GList *actions = pluginInfo().blist_node_menu(&chat->node);
    nodeMenuAction(&chat->node, actions, "Delete group");
    g_list_free_full(actions, (GDestroyNotify)purple_menu_action_free);
    prpl.verifyEvents(RequestActionEvent(connection, account, nullptr, nullptr, 2));
    prpl.requestedAction("_Yes");
    {
        auto files = make_object<optimizeStorage>();
        files->chat_ids_ = {groupChatId};
        tgl.verifyRequests({
            make_object<deleteChatHistory>(groupChatId, true, false),
            std::move(files),
            make_object<leaveChat>(groupChatId)
        });
    }
    prpl.discardEvents();

    tgl.update(makeUpdateMessageSendSucceeded(
        makeMessage(finalId, selfId, groupChatId, true, 12345, makeTextMessage("Bye")), tempId));
    prpl.verifyNoEvents();
    ASSERT_TRUE(takeLoggedMessages().empty());
}

TEST_F(GroupChatTest, DeleteBasicGroup_NonCreator)
{
    loginWithBasicGroup();
    PurpleChat *chat = purple_blist_find_chat(account, groupChatPurpleName.c_str());
    ASSERT_NE(nullptr, chat);
    GList *actions = pluginInfo().blist_node_menu(&chat->node);

    // Someone else's: left, and nothing of it kept here
    nodeMenuAction(&chat->node, actions, "Delete group");
    prpl.verifyEvents(RequestActionEvent(connection, account, nullptr, nullptr, 2));
    prpl.requestedAction("_Yes");
    {
        auto files = make_object<optimizeStorage>();
        files->chat_ids_ = {groupChatId};
        tgl.verifyRequests({
            make_object<deleteChatHistory>(groupChatId, true, false),
            std::move(files),
            make_object<leaveChat>(groupChatId)
        });
    }
    prpl.verifyEvents(RemoveChatEvent(groupChatPurpleName, ""));

    g_list_free_full(actions, (GDestroyNotify)purple_menu_action_free);
}

TEST_F(GroupChatTest, LeaveBasicGroup)
{
    loginWithBasicGroup();
    PurpleChat *chat = purple_blist_find_chat(account, groupChatPurpleName.c_str());
    ASSERT_NE(nullptr, chat);
    GList *actions = pluginInfo().blist_node_menu(&chat->node);

    nodeMenuAction(&chat->node, actions, "Leave group");
    prpl.verifyEvents(RequestActionEvent(connection, account, nullptr, nullptr, 2));
    prpl.requestedAction("_No");
    tgl.verifyNoRequests();
    prpl.verifyNoEvents();

    nodeMenuAction(&chat->node, actions, "Leave group");
    prpl.verifyEvents(RequestActionEvent(connection, account, nullptr, nullptr, 2));
    prpl.requestedAction("_Yes");
    // Only left, nothing of it deleted
    tgl.verifyRequest(leaveChat(groupChatId));

    g_list_free_full(actions, (GDestroyNotify)purple_menu_action_free);
}

TEST_F(GroupChatTest, UsersWithSameName)
{
    constexpr int     purpleChatId = 1;

    std::vector<object_ptr<chatMember>> members;
    members.push_back(makeChatMember(
        userIds[0],
        userIds[1],
        0,
        make_object<chatMemberStatusMember>(),
        nullptr
    ));
    members.push_back(makeChatMember(
        userIds[1],
        userIds[1],
        0,
        makeChatMemberStatusCreator("", false, true),
        nullptr
    ));
    members.push_back(makeChatMember(
        selfId,
        userIds[1],
        0,
        make_object<chatMemberStatusMember>(),
        nullptr
    ));

    login(
        {
            make_object<updateBasicGroup>(make_object<basicGroup>(
                groupId, 2, make_object<chatMemberStatusMember>(), true, 0
            )),
            make_object<updateNewChat>(makeChat(
                groupChatId, make_object<chatTypeBasicGroup>(groupId), groupChatTitle, nullptr, 0, 0, 0
            )),
            makeUpdateChatListMain(groupChatId),
            standardUpdateUserNoPhone(0),
            // Second group chat member - same name as the first one
            make_object<updateUser>(makeUser(
                userIds[1],
                userFirstNames[0],
                userLastNames[0],
                "",
                make_object<userStatusOffline>()
            ))
        },
        make_object<users>(),
        make_object<chats>(1, std::vector<int64_t>(1, groupChatId)),
        {
            std::make_unique<AddChatEvent>(
                groupChatPurpleName, groupChatTitle, account, nullptr, nullptr
            ),
        },
        {
            make_object<getBasicGroupFullInfo>(groupId),
            make_object<basicGroupFullInfo>(
                nullptr,
                "basic group",
                userIds[1],
                std::move(members),
                false, false, nullptr,
                std::vector<object_ptr<botCommands>>()
            )
        }
    );

    GHashTable *components = g_hash_table_new_full (g_str_hash, g_str_equal, nullptr, g_free);
    g_hash_table_insert(components, (char *)"id", g_strdup((groupChatPurpleName).c_str()));
    pluginInfo().join_chat(connection, components);
    g_hash_table_destroy(components);

    prpl.verifyEvents(
        ServGotJoinedChatEvent(connection, purpleChatId, groupChatPurpleName, groupChatTitle),
        ChatSetTopicEvent(groupChatPurpleName, "basic group", ""),
        ChatClearUsersEvent(groupChatPurpleName),
        ChatAddUserEvent(
            groupChatPurpleName,
            purpleUserName(0),
            "", PURPLE_CBFLAGS_NONE, false
        ),
        ChatAddUserEvent(
            groupChatPurpleName,
            purpleUserName(1),
            "", PURPLE_CBFLAGS_FOUNDER, false
        ),
        ChatAddUserEvent(
            groupChatPurpleName,
            // This is us (with + to match account name)
            "+" + selfPhoneNumber,
            "", PURPLE_CBFLAGS_NONE, false
        ),
        PresentConversationEvent(groupChatPurpleName)
    );
    tgl.verifyNoRequests();
}

TEST_F(GroupChatTest, GroupChatWithDeletedUser_WriteToNonContact)
{
    constexpr int64_t echoMessageId[2] = {10, 11};
    constexpr int32_t echoDate[2]      = {123456, 123457};
    constexpr int     purpleChatId     = 1;

    auto deletedUser = makeUser(userIds[1], "", "", "", nullptr);
    deletedUser->type_ = make_object<userTypeDeleted>();

    std::vector<object_ptr<chatMember>> members;
    members.push_back(makeChatMember(
        userIds[0],
        userIds[0],
        0,
        makeChatMemberStatusCreator("", false, true),
        nullptr
    ));
    members.push_back(makeChatMember(
        userIds[1], // Deleted user
        userIds[0],
        0,
        make_object<chatMemberStatusMember>(),
        nullptr
    ));
    members.push_back(makeChatMember(
        selfId,
        userIds[0],
        0,
        make_object<chatMemberStatusMember>(),
        nullptr
    ));

    // Login and get member list for the basic group
    login(
        {
            make_object<updateBasicGroup>(make_object<basicGroup>(
                groupId, 2, make_object<chatMemberStatusMember>(), true, 0
            )),
            make_object<updateNewChat>(makeChat(
                groupChatId, make_object<chatTypeBasicGroup>(groupId), groupChatTitle, nullptr, 0, 0, 0
            )),
            makeUpdateChatListMain(groupChatId),
            standardUpdateUserNoPhone(0),
            make_object<updateUser>(std::move(deletedUser))
        },
        make_object<users>(),
        make_object<chats>(1, std::vector<int64_t>(1, groupChatId)),
        {
            std::make_unique<AddChatEvent>(
                groupChatPurpleName, groupChatTitle, account, nullptr, nullptr
            ),
        },
        {
            make_object<getBasicGroupFullInfo>(groupId),
            make_object<basicGroupFullInfo>(
                nullptr,
                "basic group",
                userIds[1],
                std::move(members),
                false, false, nullptr,
                std::vector<object_ptr<botCommands>>()
            )
        }
    );

    // Open chat
    GHashTable *components = g_hash_table_new_full (g_str_hash, g_str_equal, nullptr, g_free);
    g_hash_table_insert(components, (char *)"id", g_strdup((groupChatPurpleName).c_str()));
    pluginInfo().join_chat(connection, components);
    g_hash_table_destroy(components);

    prpl.verifyEvents(
        ServGotJoinedChatEvent(connection, purpleChatId, groupChatPurpleName, groupChatTitle),
        ChatSetTopicEvent(groupChatPurpleName, "basic group", ""),
        ChatClearUsersEvent(groupChatPurpleName),
        ChatAddUserEvent(
            groupChatPurpleName,
            purpleUserName(0),
            "", PURPLE_CBFLAGS_FOUNDER, false
        ),
        ChatAddUserEvent(
            groupChatPurpleName,
            // This is us (with + to match account name)
            "+" + selfPhoneNumber,
            "", PURPLE_CBFLAGS_NONE, false
        ),
        PresentConversationEvent(groupChatPurpleName)
    );
    tgl.verifyNoRequests();

    // Send message to chat member
    ASSERT_EQ(0, pluginInfo().send_im(
        connection,
        purpleUserName(0).c_str(),
        "message",
        PURPLE_MESSAGE_SEND
    ));
    tgl.verifyRequest(createPrivateChat(userIds[0], false));

    tgl.update(standardPrivateChat(0));
    // Group chat conversation is open, and private chat for one of the members is updated,
    // so member list is updated just in case
    prpl.verifyEvents(
        ChatSetTopicEvent(groupChatPurpleName, "basic group", ""),
        ChatClearUsersEvent(groupChatPurpleName),
        ChatAddUserEvent(
            groupChatPurpleName,
            purpleUserName(0),
            "", PURPLE_CBFLAGS_FOUNDER, false
        ),
        ChatAddUserEvent(
            groupChatPurpleName,
            // This is us (with + to match account name)
            "+" + selfPhoneNumber,
            "", PURPLE_CBFLAGS_NONE, false
        )
    );

    tgl.reply(makeChat(
        chatIds[0],
        make_object<chatTypePrivate>(userIds[0]),
        userFirstNames[0] + " " + userLastNames[0],
        nullptr, 0, 0, 0
    ));
    tgl.verifyRequest(*makeSendMessage(
        chatIds[0],
        0,
        nullptr,
        nullptr,
        nullptr,
        make_object<inputMessageText>(
            make_object<formattedText>("message", std::vector<object_ptr<textEntity>>()),
            nullptr,
            false
        )
    ));

    // Our own message is sent to us
    tgl.update(make_object<updateNewMessage>(makeMessage(
        echoMessageId[0],
        selfId,
        chatIds[0],
        true,
        echoDate[0],
        makeTextMessage("message")
    )));

    // Not a contact yet: the conversation goes by their id all the same, a buddy until the program
    // quits showing their name
    prpl.verifyEvents(
        AddBuddyEvent(purpleUserName(0), userFirstNames[0] + " " + userLastNames[0], account, nullptr,
                      purple_find_group("Telegram: not in contacts"), nullptr),
        NewConversationEvent(PURPLE_CONV_TYPE_IM, account, purpleUserName(0)),
        ConversationWriteEvent(
            purpleUserName(0),
            selfFirstName + " " + selfLastName,
            "message",
            PURPLE_MESSAGE_SEND, echoDate[0]
        )
    );
    // Read, the conversation being the chat's
    tgl.verifyRequest(viewMessages(chatIds[0], {echoMessageId[0]}, nullptr, true));

    // In the chat list now, and still no contact: the same buddy, still one until the program quits
    tgl.update(makeUpdateChatList(chatIds[0], make_object<chatListMain>()));
    PurpleBuddy *buddy = purple_find_buddy(account, purpleUserName(0).c_str());
    ASSERT_NE(nullptr, buddy);
    EXPECT_TRUE(purple_blist_node_get_flags(PURPLE_BLIST_NODE(buddy)) & PURPLE_BLIST_NODE_FLAG_NO_SAVE);
    prpl.verifyEvents(
        ChatSetTopicEvent(groupChatPurpleName, "basic group", ""),
        ChatClearUsersEvent(groupChatPurpleName),
        ChatAddUserEvent(
            groupChatPurpleName,
            purpleUserName(0),
            "", PURPLE_CBFLAGS_FOUNDER, false
        ),
        ChatAddUserEvent(
            groupChatPurpleName,
            // This is us (with + to match account name)
            "+" + selfPhoneNumber,
            "", PURPLE_CBFLAGS_NONE, false
        )
    );

    ASSERT_EQ(0, pluginInfo().send_im(
        connection,
        purpleUserName(0).c_str(),
        "message2",
        PURPLE_MESSAGE_SEND
    ));
    tgl.verifyRequest(*makeSendMessage(
        chatIds[0],
        0,
        nullptr,
        nullptr,
        nullptr,
        make_object<inputMessageText>(
            make_object<formattedText>("message2", std::vector<object_ptr<textEntity>>()),
            nullptr,
            false
        )
    ));
    // Our own message is sent to us
    tgl.update(make_object<updateNewMessage>(makeMessage(
        echoMessageId[1],
        selfId,
        chatIds[0],
        true,
        echoDate[1],
        makeTextMessage("message2")
    )));

    // Both read receipts now - whatever.
    tgl.verifyRequest(viewMessages(chatIds[0], {echoMessageId[1]}, nullptr, true));
    prpl.verifyEvents(
        ConversationWriteEvent(
            // Now there is buddy, so the renamed conversation, by user-id user name
            purpleUserName(0),
            selfFirstName + " " + selfLastName,
            "message2",
            PURPLE_MESSAGE_SEND, echoDate[1]
        )
    );
}

TEST_F(GroupChatTest, Kick)
{
    constexpr int     purpleChatId = 1;
    loginWithBasicGroup();
    tgl.update(standardUpdateUserNoPhone(0));

    GHashTable *components = g_hash_table_new_full (g_str_hash, g_str_equal, nullptr, g_free);
    g_hash_table_insert(components, (char *)"id", g_strdup((groupChatPurpleName).c_str()));
    pluginInfo().join_chat(connection, components);
    g_hash_table_destroy(components);

    prpl.verifyEvents(
        ServGotJoinedChatEvent(connection, purpleChatId, groupChatPurpleName, groupChatTitle),
        PresentConversationEvent(groupChatPurpleName)
    );

    PurpleConversation *conv = purple_find_chat(connection, purpleChatId);
    ASSERT_NE(nullptr, conv);
    prpl.runCommand("kick", conv, {purpleUserName(1)});
    prpl.verifyEvents(ConversationWriteEvent(
        groupChatPurpleName, "",
        "Cannot kick user: User not found",
        PURPLE_MESSAGE_NO_LOG, 0
    ));

    prpl.runCommand("kick", conv, {userFirstNames[1] + " " + userLastNames[1]});
    prpl.verifyEvents(ConversationWriteEvent(
        groupChatPurpleName, "",
        "Cannot kick user: User not found",
        PURPLE_MESSAGE_NO_LOG, 0
    ));

    prpl.runCommand("kick", conv, {purpleUserName(0)});
    tgl.verifyRequest(setChatMemberStatus(
        groupChatId, make_object<messageSenderUser>(userIds[0]),
        make_object<chatMemberStatusLeft>()
    ));
    tgl.reply(make_object<error>(100, "error"));
    prpl.verifyEvents(ConversationWriteEvent(
        groupChatPurpleName, NotificationWho,
        "Cannot kick user: code 100 (error)",
        PURPLE_MESSAGE_SYSTEM, 0
    ));

    prpl.runCommand("kick", conv, {userFirstNames[0] + " " + userLastNames[0]});
    tgl.verifyRequest(setChatMemberStatus(
        groupChatId, make_object<messageSenderUser>(userIds[0]),
        make_object<chatMemberStatusLeft>()
    ));
    tgl.reply(make_object<ok>());
}

// Field by field, as TDLib 1.8.48 has no filter by type
static object_ptr<searchChatsOnServer> makeSearchChatsOnServer(const std::string &query, int32_t limit)
{
    auto request    = make_object<searchChatsOnServer>();
    request->query_ = query;
    request->limit_ = limit;
    return request;
}

TEST_F(GroupChatTest, Invite)
{
    constexpr int     purpleChatId = 1;
    loginWithBasicGroup();
    auto contact = standardUpdateUserNoPhone(0);
    contact->user_->is_contact_ = true;
    tgl.update(std::move(contact));

    GHashTable *components = g_hash_table_new_full (g_str_hash, g_str_equal, nullptr, g_free);
    g_hash_table_insert(components, (char *)"id", g_strdup((groupChatPurpleName).c_str()));
    pluginInfo().join_chat(connection, components);
    g_hash_table_destroy(components);

    prpl.verifyEvents(
        ServGotJoinedChatEvent(connection, purpleChatId, groupChatPurpleName, groupChatTitle),
        PresentConversationEvent(groupChatPurpleName)
    );

    pluginInfo().chat_invite(
        connection, purpleChatId, nullptr,
        purpleUserName(1).c_str()
    );
    prpl.verifyEvents(ConversationWriteEvent(
        groupChatPurpleName, NotificationWho,
        "Cannot add user to group: User not found",
        PURPLE_MESSAGE_NO_LOG, 0
    ));

    // Not known by name: looked for among contacts and chats, then said to be found nowhere
    std::string name = userFirstNames[1] + " " + userLastNames[1];
    pluginInfo().chat_invite(connection, purpleChatId, nullptr, name.c_str());
    tgl.verifyRequest(searchContacts(name, 50));
    tgl.reply(make_object<users>(0, std::vector<int64_t>()));
    tgl.verifyRequest(*makeSearchChatsOnServer(name, 50));
    tgl.reply(make_object<chats>(0, std::vector<int64_t>()));
    prpl.verifyEvents(ConversationWriteEvent(
        groupChatPurpleName, NotificationWho,
        "Cannot add user to group: No one found by that name: Telegram finds people by phone number or "
        "@username, besides your contacts and chats",
        PURPLE_MESSAGE_NO_LOG, 0
    ));

    pluginInfo().chat_invite(
        connection, purpleChatId, nullptr,
        purpleUserName(0).c_str()
    );
    tgl.verifyRequest(addChatMember(groupChatId, userIds[0], 0));

    tgl.reply(make_object<error>(100, "error"));
    prpl.verifyEvents(ConversationWriteEvent(
        groupChatPurpleName, NotificationWho,
        "Cannot add user to group: code 100 (error)",
        PURPLE_MESSAGE_SYSTEM, 0
    ));

    pluginInfo().chat_invite(
        connection, purpleChatId, nullptr,
        (userFirstNames[0] + " " + userLastNames[0]).c_str()
    );
    tgl.verifyRequest(addChatMember(groupChatId, userIds[0], 0));
    tgl.reply(make_object<failedToAddMembers>());

    // As typed, in another case and without the space: asked first, which only Pidgin can
    std::string typed = userFirstNames[0] + userLastNames[0];
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return std::tolower(c); });
    pluginInfo().chat_invite(connection, purpleChatId, nullptr, typed.c_str());
    tgl.verifyNoRequests();
    prpl.verifyEvents(ConversationWriteEvent(
        groupChatPurpleName, NotificationWho,
        "Cannot add user to group: No contact is saved with exactly the name '" + typed + "'",
        PURPLE_MESSAGE_NO_LOG, 0
    ));
}

TEST_F(GroupChatTest, GetInviteLink)
{
    constexpr int     purpleChatId = 1;
    login(
        {
            make_object<updateBasicGroup>(make_object<basicGroup>(
                groupId, 2, makeCreatorStatus(), true, 0
            )),
            make_object<updateNewChat>(makeChat(
                groupChatId, make_object<chatTypeBasicGroup>(groupId), groupChatTitle, nullptr, 0, 0, 0
            )),
            makeUpdateChatListMain(groupChatId)
        },
        make_object<users>(),
        make_object<chats>(1, std::vector<int64_t>(1, groupChatId)),
        {
            std::make_unique<AddChatEvent>(
                groupChatPurpleName, groupChatTitle, account, nullptr, nullptr
            ),
        },
        {
            make_object<getBasicGroupFullInfo>(groupId),
            make_object<basicGroupFullInfo>(
                nullptr,
                "basic group",
                userIds[1],
                std::vector<object_ptr<chatMember>>(),
                false, false, nullptr,
                std::vector<object_ptr<botCommands>>()
            )
        }
    );

    PurpleChat *chat = purple_blist_find_chat(account, groupChatPurpleName.c_str());
    ASSERT_NE(nullptr, chat);
    GList *actions = pluginInfo().blist_node_menu(&chat->node);

    nodeMenuAction(&chat->node, actions, "Show invite link");
    tgl.verifyRequest(*makeInviteLinkRequest(groupChatId));

    tgl.reply(make_object<error>(100, "error"));
    prpl.verifyEvents(
        ServGotJoinedChatEvent(connection, purpleChatId, groupChatPurpleName, groupChatTitle),
        ChatSetTopicEvent(groupChatPurpleName, "basic group", ""),
        ChatClearUsersEvent(groupChatPurpleName),
        ConversationWriteEvent(
            groupChatPurpleName, NotificationWho,
            "Cannot generate invite link: code 100 (error)",
            PURPLE_MESSAGE_SYSTEM, 0
        )
    );

    nodeMenuAction(&chat->node, actions, "Show invite link");
    tgl.verifyRequest(*makeInviteLinkRequest(groupChatId));
    tgl.update(make_object<updateBasicGroupFullInfo>(
        groupChatId,
        make_object<basicGroupFullInfo>(
            nullptr,
            "basic group",
            userIds[1],
            std::vector<object_ptr<chatMember>>(),
            false, false,
            makeChatInviteLink("http://invite"),
            std::vector<object_ptr<botCommands>>()
        )
    ));
    prpl.verifyNoEvents();

    tgl.reply(makeChatInviteLink("http://invite"));
    prpl.verifyEvents(
        ConversationWriteEvent(
            groupChatPurpleName, NotificationWho,
            "http://invite",
            PURPLE_MESSAGE_SYSTEM, 0
        )
    );

    g_list_free_full(actions, (GDestroyNotify)purple_menu_action_free);
}

TEST_F(GroupChatTest, Roomlist)
{
    pluginInfo().login(account);
    prpl.verifyEvents(
        ConnectionSetStateEvent(connection, PURPLE_CONNECTING),
        ConnectionUpdateProgressEvent(connection, 1, 2)
    );

    PurpleRoomlist *superEarlyRoomlist = pluginInfo().roomlist_get_list(connection);
    prpl.verifyEvents(RoomlistInProgressEvent(superEarlyRoomlist, TRUE));

    tgl.update(make_object<updateAuthorizationState>(make_object<authorizationStateWaitTdlibParameters>()));
    tgl.verifyRequests({
        make_object<disableProxy>(),
        make_object<getProxies>(),
        makeTdlibParameters(
            std::string(purple_user_dir()) + G_DIR_SEPARATOR_S +
            "tdlib" + G_DIR_SEPARATOR_S + "+" + selfPhoneNumber,
            true // use secret chats
        ),
        makeStorageOptimizerOption()
    });
    tgl.reply(make_object<ok>());


    tgl.update(make_object<updateAuthorizationState>(make_object<authorizationStateReady>()));
    prpl.verifyEvents(
        ConnectionSetStateEvent(connection, PURPLE_CONNECTED)
    );
    tgl.verifyRequest(getContacts());

    tgl.update(make_object<updateConnectionState>(make_object<connectionStateConnecting>()));
    tgl.update(make_object<updateConnectionState>(make_object<connectionStateUpdating>()));
    tgl.update(make_object<updateConnectionState>(make_object<connectionStateReady>()));

    tgl.reply(make_object<users>());

    uint64_t getChatsId = tgl.verifyRequest(*getChatsRequest());

    tgl.update(make_object<updateUser>(makeUser(
        selfId,
        selfFirstName,
        selfLastName,
        selfPhoneNumber, // Phone number here without + to make it more interesting
        make_object<userStatusOffline>()
    )));
    tgl.update(make_object<updateBasicGroup>(make_object<basicGroup>(
        groupId, 2, make_object<chatMemberStatusMember>(), true, 0
    )));
    tgl.update(make_object<updateNewChat>(makeChat(
        groupChatId, make_object<chatTypeBasicGroup>(groupId), groupChatTitle, nullptr, 0, 0, 0
    )));
    tgl.verifyNoRequests();
    prpl.verifyNoEvents();

    tgl.update(makeUpdateChatListMain(groupChatId));
    tgl.verifyRequest(getBasicGroupFullInfo(groupId));
    prpl.verifyEvents(
        AddChatEvent(groupChatPurpleName, groupChatTitle, account, nullptr, nullptr)
    );

    tgl.reply(getChatsId, make_object<ok>());
    tgl.verifyRequest(*getChatsRequest());

    PurpleRoomlist *earlyRoomlist = pluginInfo().roomlist_get_list(connection);
    prpl.verifyEvents(RoomlistInProgressEvent(earlyRoomlist, TRUE));

    tgl.reply(getChatsNoChatsResponse());
    tgl.verifyRequest(*makeOnlineOption(true));

    prpl.verifyEvents(
        RoomlistAddRoomEvent(superEarlyRoomlist, "id", groupChatPurpleName.c_str()),
        RoomlistInProgressEvent(superEarlyRoomlist, FALSE),
        RoomlistAddRoomEvent(earlyRoomlist, "id", groupChatPurpleName.c_str()),
        RoomlistInProgressEvent(earlyRoomlist, FALSE),
        AccountSetAliasEvent(account, selfFirstName + " " + selfLastName),
        ShowAccountEvent(account)
    );

    purple_roomlist_unref(superEarlyRoomlist);
    purple_roomlist_unref(earlyRoomlist);

    PurpleRoomlist *onlineRoomlist = pluginInfo().roomlist_get_list(connection);
    prpl.verifyEvents(
        RoomlistInProgressEvent(onlineRoomlist, TRUE),
        RoomlistAddRoomEvent(onlineRoomlist, "id", groupChatPurpleName.c_str()),
        RoomlistInProgressEvent(onlineRoomlist, FALSE)
    );
    purple_roomlist_unref(onlineRoomlist);
}

#if PURPLE_VERSION_CHECK(2,14,0)
TEST_F(GroupChatTest, SendFile)
{
    const char *const PATH   = "/path";
    const int32_t     fileId = 1234;
    constexpr int     purpleChatId = 1;
    loginWithBasicGroup();

    GHashTable *components = g_hash_table_new_full (g_str_hash, g_str_equal, nullptr, g_free);
    g_hash_table_insert(components, (char *)"id", g_strdup((groupChatPurpleName).c_str()));
    pluginInfo().join_chat(connection, components);
    g_hash_table_destroy(components);

    prpl.verifyEvents(
        ServGotJoinedChatEvent(connection, purpleChatId, groupChatPurpleName, groupChatTitle),
        PresentConversationEvent(groupChatPurpleName)
    );

    setFakeFileSize(PATH, 10000);
    pluginInfo().chat_send_file(connection, purpleChatId, PATH);
    prpl.verifyEvents(XferAcceptedEvent(groupChatTitle, PATH));
    tgl.verifyRequest(preliminaryUploadFile(
        make_object<inputFileLocal>(PATH),
        make_object<fileTypeDocument>(),
        1
    ));

    tgl.reply(make_object<file>(
        fileId, 10000, 10000,
        make_object<localFile>(PATH, false, false, false, true, 0, 10000, 10000),
        make_object<remoteFile>("", "", true, false, 0)
    ));
    prpl.verifyEvents(
        XferStartEvent(PATH),
        XferProgressEvent(PATH, 0)
    );

    tgl.update(make_object<updateFile>(make_object<file>(
        fileId, 10000, 10000,
        make_object<localFile>(PATH, false, false, false, true, 0, 10000, 10000),
        make_object<remoteFile>("", "", false, false, 10000)
    )));
    prpl.verifyEvents(XferProgressEvent(PATH, 10000));
    uint64_t sending = tgl.verifyRequest(*makeSendMessage(
        groupChatId,
        0,
        nullptr,
        nullptr,
        nullptr,
        makeInputMessageDocument(
            make_object<inputFileId>(fileId),
            nullptr,
            false,
            make_object<formattedText>()
        )
    ));
    tgl.reply(sending, makeMessage(10, selfId, groupChatId, true, 1, makeTextMessage("")));
    tgl.update(makeUpdateMessageSendSucceeded(
        makeMessage(20, selfId, groupChatId, true, 1, makeTextMessage("")), 10));
    prpl.verifyEvents(XferCompletedEvent(PATH, TRUE, 10000), XferEndEvent(PATH));
}
#endif

TEST_F(GroupChatTest, OpenLeftGroupChat_ReceiveMessageAtLogin)
{
    constexpr int64_t messageId[2] = {10001, 10002};
    constexpr int32_t date         = 12345;
    constexpr int     purpleChatId = 2;

    GHashTable *table = g_hash_table_new_full (g_str_hash, g_str_equal, nullptr, g_free);
    g_hash_table_insert(table, (char *)"id", g_strdup((groupChatPurpleName).c_str()));
    purple_blist_add_chat(purple_chat_new(account, groupChatTitle.c_str(), table), nullptr, nullptr);

    // The existing conversations are left-overs from previous connection, so libpurple ids doesn't
    // have to match what they are going to be in this connection
    // This one is with "correct" libpurple chat id but it's the wrong chat
    serv_got_joined_chat(connection, purpleChatId, "random name");
    purple_conv_chat_left(purple_conversation_get_chat_data(purple_find_chat(connection, purpleChatId)));
    // And this is the conversation for this group, but currently with wrong libpurple id
    serv_got_joined_chat(connection, purpleChatId+1, groupChatPurpleName.c_str());
    purple_conv_chat_left(purple_conversation_get_chat_data(purple_find_chat(connection, purpleChatId+1)));

    // Pre-add one of two group members as a contact
    purple_blist_add_buddy(purple_buddy_new(account, purpleUserName(0).c_str(),
                                            (userFirstNames[0] + " " + userLastNames[0]).c_str()),
                           nullptr, nullptr, nullptr);
    prpl.discardEvents();

    auto chat = makeChat(
        groupChatId, make_object<chatTypeBasicGroup>(groupId), groupChatTitle, nullptr, 0, 0, 0
    );
    chat->positions_.push_back(make_object<chatPosition>(make_object<chatListMain>(), 1, false, nullptr));
    chatsOpenedAtLogin = {groupChatId};
    login(
        {
            // Private chat with the contact
            standardUpdateUser(0),
            standardPrivateChat(0, make_object<chatListMain>()),

            make_object<updateBasicGroup>(make_object<basicGroup>(
                groupId, 2, make_object<chatMemberStatusMember>(), true, 0
            )),
            make_object<updateNewChat>(std::move(chat)),
            make_object<updateNewMessage>(
                makeMessage(messageId[0], userIds[0], groupChatId, false, date, makeTextMessage("Hello"))
            ),
            make_object<updateNewMessage>(
                makeMessage(messageId[1], userIds[0], groupChatId, false, date, makeTextMessage("Hello2"))
            )
        },
        make_object<users>(1, std::vector<int64_t>(1, userIds[0])),
        make_object<chats>(1, std::vector<int64_t>(1, groupChatId)),
        {
            std::make_unique<ServGotJoinedChatEvent>(connection, purpleChatId, groupChatPurpleName,
                                                     groupChatTitle),
            std::make_unique<ServGotChatEvent>(connection, purpleChatId, purpleUserName(0),
                                               "Hello", PURPLE_MESSAGE_RECV, date),
            std::make_unique<ServGotChatEvent>(connection, purpleChatId, purpleUserName(0),
                                               "Hello2", PURPLE_MESSAGE_RECV, date)
        },
        {
            make_object<getBasicGroupFullInfo>(groupId),
            make_object<viewMessages>(groupChatId, std::vector<int64_t>(1, messageId[0]), nullptr, true),
            make_object<viewMessages>(groupChatId, std::vector<int64_t>(1, messageId[1]), nullptr, true)
        },
        {
            std::make_unique<UserStatusEvent>(account, purpleUserName(0), PURPLE_STATUS_AWAY),
            std::make_unique<AccountSetAliasEvent>(account, selfFirstName + " " + selfLastName),
            std::make_unique<ShowAccountEvent>(account)
        }
    );
}

TEST_F(GroupChatTest, RejoinAtStartupBeforeUpdateNewChat_ChatListMainRightAway)
{
    constexpr int purpleChatId = 1;

    GHashTable *components = g_hash_table_new_full (g_str_hash, g_str_equal, nullptr, g_free);
    g_hash_table_insert(components, (char *)"id", g_strdup((groupChatPurpleName).c_str()));
    purple_blist_add_chat(purple_chat_new(account, groupChatTitle.c_str(), components), nullptr, nullptr);

    // Fabricate an open, "left" conversation for the group chat. We would get one if logging out
    // with pidgin or finch while having chat conversation open.
    // Use random purple chat id for good measure.
    serv_got_joined_chat(connection, purpleChatId+10, groupChatPurpleName.c_str());
    purple_conv_chat_left(purple_conversation_get_chat_data(purple_find_chat(connection, purpleChatId+10)));
    prpl.discardEvents();

    login(
        {
            make_object<updateBasicGroup>(make_object<basicGroup>(
                groupId, 2, make_object<chatMemberStatusMember>(), true, 0
            ))
        }
    );

    // pidgin will do this immediately after account is reported connected, and updateNewChat will
    // occur early in login sequence as well. But to simplify, let's say this happens now.
    components = g_hash_table_new_full (g_str_hash, g_str_equal, nullptr, g_free);
    g_hash_table_insert(components, (char *)"id", g_strdup((groupChatPurpleName).c_str()));
    pluginInfo().join_chat(connection, components);
    g_hash_table_destroy(components);
    // updateNewChat hasn't happened yet, so not joining at the moment; the chats being told of by
    // now, TDLib is asked for it, which tells of it before it answers
    prpl.verifyNoEvents();
    auto lookUp = make_object<getChat>();
    lookUp->chat_id_ = groupChatId;
    tgl.verifyRequest(*lookUp);

    auto groupChat = makeChat(
        groupChatId, make_object<chatTypeBasicGroup>(groupId), groupChatTitle, nullptr, 0, 0, 0
    );
    groupChat->positions_.push_back(make_object<chatPosition>(make_object<chatListMain>(), 1, false, nullptr));
    tgl.update(make_object<updateNewChat>(std::move(groupChat)));
    // Now that updateNewChat has happened, joining; the conversation kept is shown
    prpl.verifyEvents(
        ServGotJoinedChatEvent(connection, purpleChatId, groupChatPurpleName, groupChatTitle)
    );
    tgl.verifyRequests({
        makeGetBasicGroupFullInfo(groupId),
        makeOpenChat(groupChatId)
    });
}

TEST_F(GroupChatTest, RejoinAtStartupBeforeUpdateNewChat_ChatListNullFirst)
{
    constexpr int purpleChatId = 1;

    GHashTable *components = g_hash_table_new_full (g_str_hash, g_str_equal, nullptr, g_free);
    g_hash_table_insert(components, (char *)"id", g_strdup((groupChatPurpleName).c_str()));
    PurpleChat *entry = purple_chat_new(account, groupChatTitle.c_str(), components);
    purple_blist_add_chat(entry, nullptr, nullptr);
    purple_blist_node_set_string(PURPLE_BLIST_NODE(entry), "tdlib-deleted-messages", "keep");

    // Fabricate an open, "left" conversation for the group chat. We would get one if logging out
    // with pidgin or finch while having chat conversation open.
    // Use random purple chat id for good measure.
    serv_got_joined_chat(connection, purpleChatId+10, groupChatPurpleName.c_str());
    purple_conv_chat_left(purple_conversation_get_chat_data(purple_find_chat(connection, purpleChatId+10)));
    prpl.discardEvents();

    login(
        {
            make_object<updateBasicGroup>(make_object<basicGroup>(
                groupId, 2, make_object<chatMemberStatusMember>(), true, 0
            ))
        }
    );

    // pidgin will do this immediately after account is reported connected, and updateNewChat will
    // occur early in login sequence as well. But to simplify, let's say this happens now.
    components = g_hash_table_new_full (g_str_hash, g_str_equal, nullptr, g_free);
    g_hash_table_insert(components, (char *)"id", g_strdup((groupChatPurpleName).c_str()));
    pluginInfo().join_chat(connection, components);
    g_hash_table_destroy(components);
    // updateNewChat hasn't happened yet, so not joining at the moment; the chats being told of by
    // now, TDLib is asked for it, which tells of it before it answers
    prpl.verifyNoEvents();
    auto lookUp = make_object<getChat>();
    lookUp->chat_id_ = groupChatId;
    tgl.verifyRequest(*lookUp);

    auto groupChat = makeChat(
        groupChatId, make_object<chatTypeBasicGroup>(groupId), groupChatTitle, nullptr, 0, 0, 0
    );
    // The chat belongs to no list yet: before TDLib 1.8 that was a null chat_list_, and it is an
    // empty positions_ now, which makeChat already leaves behind.
    tgl.update(make_object<updateNewChat>(std::move(groupChat)));
    // chat list is empty at first (which is how it actually happens), so still not joining; but
    // the chat stays in the buddy list, with what was chosen for it
    prpl.verifyNoEvents();
    // The conversation kept is shown
    tgl.verifyRequest(openChat(groupChatId));

    tgl.update(makeUpdateChatList(groupChatId, make_object<chatListMain>()));
    // Now joining
    prpl.verifyEvents(
        ServGotJoinedChatEvent(connection, purpleChatId, groupChatPurpleName, groupChatTitle)
    );
    tgl.verifyRequest(getBasicGroupFullInfo(groupId));
    ASSERT_EQ(entry, purple_blist_find_chat(account, groupChatPurpleName.c_str()));
    EXPECT_STREQ("keep", purple_blist_node_get_string(PURPLE_BLIST_NODE(entry), "tdlib-deleted-messages"));

    // Out of the chat list, it goes
    tgl.update(makeUpdateRemoveFromChatList(groupChatId, make_object<chatListMain>()));
    prpl.verifyEvents(RemoveChatEvent(groupChatPurpleName, ""));
}

// TODO: test non-user member

// A group's own news, as members tell it: who added whom, who joined by request, who pinned a
// message, who removed whom; a member not known is named as such
TEST_F(GroupChatTest, GroupNewsInWords)
{
    constexpr int32_t date         = 12345;
    constexpr int     purpleChatId = 1;
    constexpr int64_t unknownUser  = 999;
    loginWithBasicGroup();
    tgl.update(standardUpdateUserNoPhone(0));
    tgl.update(standardUpdateUserNoPhone(1));
    const std::string sender = userFirstNames[0] + " " + userLastNames[0];
    const std::string other  = userFirstNames[1] + " " + userLastNames[1];

    auto added = make_object<messageChatAddMembers>();
    added->member_user_ids_ = {userIds[1], unknownUser};
    auto joined = make_object<messageChatJoinByRequest>();
    auto pinned = make_object<messagePinMessage>();
    pinned->message_id_ = 10000;
    auto removed = make_object<messageChatDeleteMember>();
    removed->user_id_ = userIds[1];

    std::vector<object_ptr<MessageContent>> contents;
    contents.push_back(std::move(added));
    contents.push_back(std::move(joined));
    contents.push_back(std::move(pinned));
    contents.push_back(std::move(removed));
    const std::vector<std::string> notices = {
        sender + " added " + other + ", Unknown user",
        sender + " joined",
        sender + " pinned a message",
        sender + " removed " + other,
    };
    for (size_t i = 0; i < contents.size(); i++) {
        int64_t messageId = 10001 + i;
        tgl.update(make_object<updateNewMessage>(
            makeMessage(messageId, userIds[0], groupChatId, false, date, std::move(contents[i]))
        ));
        tgl.verifyRequest(viewMessages(groupChatId, {messageId}, nullptr, true));
        if (i == 0)
            prpl.verifyEvents(
                ServGotJoinedChatEvent(connection, purpleChatId, groupChatPurpleName, groupChatTitle),
                ConversationWriteEvent(groupChatPurpleName, NotificationWho, notices[i], PURPLE_MESSAGE_SYSTEM, date)
            );
        else
            prpl.verifyEvents(
                ConversationWriteEvent(groupChatPurpleName, NotificationWho, notices[i], PURPLE_MESSAGE_SYSTEM, date)
            );
    }
}

// The time a message was sent at, as a notice about it shows it (formatMessageTime)
static std::string messageTime(time_t timestamp)
{
    char buf[80];
    strftime(buf, sizeof(buf), "%x %X", localtime(&timestamp));
    return buf;
}

// Two members' messages sent in the same second, then deleted: each notice names whose message it
// was. Without the sender the two notices were the same words, and the same banner twice.
TEST_F(GroupChatTest, MessagesSentTogetherDeleted)
{
    constexpr int32_t date         = 12345;
    constexpr int64_t messageId[]  = {10000, 10001};
    constexpr int     purpleChatId = 1;
    loginWithBasicGroup();

    tgl.update(standardUpdateUserNoPhone(0));
    tgl.update(standardUpdateUserNoPhone(1));
    tgl.update(make_object<updateNewMessage>(
        makeMessage(messageId[0], userIds[0], groupChatId, false, date, makeTextMessage("Same"))
    ));
    tgl.verifyRequest(viewMessages(groupChatId, {messageId[0]}, nullptr, true));
    prpl.verifyEvents(
        ServGotJoinedChatEvent(connection, purpleChatId, groupChatPurpleName, groupChatTitle),
        ServGotChatEvent(connection, purpleChatId,
                         purpleUserName(0),
                         "Same", PURPLE_MESSAGE_RECV, date)
    );
    tgl.update(make_object<updateNewMessage>(
        makeMessage(messageId[1], userIds[1], groupChatId, false, date, makeTextMessage("Same"))
    ));
    tgl.verifyRequest(viewMessages(groupChatId, {messageId[1]}, nullptr, true));
    prpl.verifyEvents(
        ServGotChatEvent(connection, purpleChatId,
                         purpleUserName(1),
                         "Same", PURPLE_MESSAGE_RECV, date)
    );

    tgl.update(makeUpdateDeleteMessages(groupChatId, messageId[0], true, false));
    prpl.verifyEvents(ConversationWriteEvent(groupChatPurpleName, NotificationWho,
        "The message " + userFirstNames[0] + " " + userLastNames[0] + " sent at " + messageTime(date) +
        " has been deleted", PURPLE_MESSAGE_SYSTEM, 0));
    tgl.update(makeUpdateDeleteMessages(groupChatId, messageId[1], true, false));
    prpl.verifyEvents(ConversationWriteEvent(groupChatPurpleName, NotificationWho,
        "The message " + userFirstNames[1] + " " + userLastNames[1] + " sent at " + messageTime(date) +
        " has been deleted", PURPLE_MESSAGE_SYSTEM, 0));
}

TEST_F(GroupChatTest, NotLoggedAsPidginQuits)
{
    // Told, as Pidgin quits, that the account has signed off: that goes unlogged in this plugin's
    // chats, and only in theirs
    PurpleAccount      *other     = purple_account_new("someone@example.com", "prpl-jabber");
    PurpleConversation *ours      = purple_conversation_new(PURPLE_CONV_TYPE_CHAT, account, "chat-1");
    PurpleConversation *theirs    = purple_conversation_new(PURPLE_CONV_TYPE_CHAT, other, "room");
    PurpleConversation *ourIm     = purple_conversation_new(PURPLE_CONV_TYPE_IM, account, "1");
    for (PurpleConversation *conv: {ours, theirs, ourIm})
        purple_conversation_set_logging(conv, TRUE);
    prpl.discardEvents();

    emitSignal("quitting");
    ASSERT_FALSE(purple_conversation_is_logging(ours));
    ASSERT_TRUE(purple_conversation_is_logging(theirs));
    ASSERT_TRUE(purple_conversation_is_logging(ourIm));

    purple_account_destroy(other);
    prpl.discardEvents();
}

// Our messages, which libpurple logs in a group as it does those received, are told from others' in the log
// by their marker, or, logged before it said so, by our name, unless someone else known has it: deleted
// on another device, ours are wiped
TEST_F(GroupChatTest, OlderOwnDeletedWipedFromLog)
{
    loginWithBasicGroup();
    const std::string self   = purple_account_get_name_for_display(account);
    auto              logged = [](const std::string &name, const std::string &text, const std::string &marker) {
        return "<span style=\"color: #A82F2F\"><span style=\"font-size: smaller\">(11:39:12)</span> <b>" + name +
               ":</b></span> " + text + "<!--tdlib-message " + marker + "--><br>\n";
    };
    const std::string theirs  = logged("Ann", self + ":", "3");
    const std::string content = logged("Once Me", "new", "1 own") + logged(self, "old", "2") + theirs;
    gchar *path = g_build_filename(purple_user_dir(), "wiped-group.html", nullptr);
    setLogContent("", 1797400000);
    setLogFile(path);
    auto deleteThem = [this, path, &content]() {
        g_file_set_contents(path, content.data(), content.size(), nullptr);
        auto deleted           = make_object<updateDeleteMessages>();
        deleted->chat_id_      = groupChatId;
        deleted->message_ids_  = {1, 2, 3};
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
    EXPECT_EQ(logged("Once Me", "   ", "1 own") + logged(self, "   ", "2") + theirs, deleteThem());

    tgl.update(make_object<updateUser>(makeUser(userIds[0], selfFirstName, selfLastName, "", nullptr)));
    prpl.discardEvents();
    EXPECT_EQ(logged("Once Me", "   ", "1 own") + logged(self, "old", "2") + theirs, deleteThem());
    setLogFile("");
    remove(path);
    g_free(path);
}

// ...as the marker says from the first
TEST_F(GroupChatTest, OwnMarkedInLog)
{
    setLogMarkersEnabled(true);
    loginWithBasicGroup();
    tgl.update(make_object<updateNewMessage>(makeMessage(6, userIds[0], groupChatId, false, 12346, makeTextMessage("Theirs"))));
    tgl.verifyRequest(viewMessages(groupChatId, {6}, nullptr, true));
    prpl.verifyEvents(ServGotJoinedChatEvent(connection, 1, groupChatPurpleName, groupChatTitle),
                      ServGotChatEvent(connection, 1, "someone", "Theirs<!--tdlib-message 6-->", PURPLE_MESSAGE_RECV, 12346));
    // From the phone, sent already
    object_ptr<message> ours = makeMessage(7, selfId, groupChatId, true, 12347, makeTextMessage("Mine"));
    ours->sending_state_ = nullptr;
    tgl.update(make_object<updateNewMessage>(std::move(ours)));
    tgl.verifyRequest(viewMessages(groupChatId, {7}, nullptr, true));
    prpl.verifyEvents(ConversationWriteEvent(groupChatPurpleName, selfFirstName + " " + selfLastName,
                                             "Mine<!--tdlib-message 7 own-->",
                                             (PurpleMessageFlags)(PURPLE_MESSAGE_SEND | PURPLE_MESSAGE_REMOTE_SEND),
                                             12347));
}

// A live location's points not logged yet are, in its open chat, before that
TEST_F(GroupChatTest, LiveRouteLoggedAsPidginQuits)
{
    const int64_t locationId = 7;
    setLogMarkersEnabled(true);
    loginWithBasicGroup();
    PurpleConversation *conv = purple_conversation_new(PURPLE_CONV_TYPE_CHAT, account, groupChatPurpleName.c_str());
    purple_conversation_set_logging(conv, TRUE);
    tgl.update(makeUpdateMessageContent(groupChatId, locationId,
                                        makeMessageLocation(50.4502, 30.5235, 0, 0x7FFFFFFF, 0x7FFFFFFF)));
    EXPECT_TRUE(takeLoggedMessages().empty());
    emitSignal("quitting");
    prpl.discardEvents();
    EXPECT_FALSE(purple_conversation_is_logging(conv));
    std::vector<RoutePoint> points;
    for (const std::string &line: takeLoggedMessages())
        parseLoggedRoute(line, MessageId::fromString(std::to_string(locationId).c_str()), points);
    if (canChartLiveRoutes()) {
        ASSERT_EQ(1u, points.size());
        EXPECT_EQ("50.450200", points[0].latitude);
    }
    wipeChatLiveTracks(account, ChatId::fromString(std::to_string(groupChatId).c_str()));
}

TEST_F(GroupChatTest, AccountDeleted)
{
    // The account deleted, its tabs are kept open, with their logs, before libpurple closes them:
    // each is told so, logged, then let go of the log, and given a stand-in for the account, as
    // Pidgin takes a tab's account for there; no others
    PurpleAccount      *other  = purple_account_new("someone@example.com", "prpl-jabber");
    PurpleConversation *ours   = purple_conversation_new(PURPLE_CONV_TYPE_CHAT, account, "chat-1");
    PurpleConversation *theirs = purple_conversation_new(PURPLE_CONV_TYPE_CHAT, other, "room");
    PurpleConversation *ourIm  = purple_conversation_new(PURPLE_CONV_TYPE_IM, account, "1");
    ASSERT_NE(nullptr, ours);
    ASSERT_NE(nullptr, theirs);
    ASSERT_NE(nullptr, ourIm);
    purple_account_set_alias(account, "Me");
    // Their logs, stand-ins of libpurple's, open
    static int log;
    for (PurpleConversation *conv: {ours, theirs, ourIm}) {
        purple_conversation_set_logging(conv, TRUE);
        conv->logs = g_list_append(nullptr, &log);
    }
    prpl.discardEvents();
    takeLastNotifyMessage();
    // Connected once the program is running
    while (g_main_context_iteration(nullptr, FALSE)) {}

    emitAccountRemoved(other);
    prpl.verifyNoEvents();
    ASSERT_EQ(other, purple_conversation_get_account(theirs));

    emitAccountRemoved(account);
    PurpleAccount *standIn = purple_conversation_get_account(ours);
    ASSERT_NE(nullptr, standIn);
    prpl.verifyEvents(
        ConversationWriteEvent("chat-1", "", "The account was deleted. The conversation's logs are kept.",
                               PURPLE_MESSAGE_SYSTEM, 0),
        ConversationWriteEvent("1", "", "The account was deleted. The conversation's logs are kept.",
                               PURPLE_MESSAGE_SYSTEM, 0),
        AccountSetAliasEvent(standIn, "Me")
    );
    // Nothing of it kept on disk, nothing is offered to be deleted
    ASSERT_TRUE(takeRequestCheckBoxes().empty());
    ASSERT_NE(account, standIn);
    ASSERT_EQ(standIn, purple_conversation_get_account(ourIm));
    ASSERT_STREQ(purple_account_get_username(account), purple_account_get_username(standIn));
    ASSERT_STREQ("Me", purple_account_get_alias(standIn));
    for (PurpleConversation *conv: {ours, ourIm}) {
        ASSERT_FALSE(purple_conversation_is_logging(conv));
        ASSERT_EQ(nullptr, conv->logs);
    }
    ASSERT_TRUE(purple_conversation_is_logging(theirs));
    ASSERT_NE(nullptr, theirs->logs);
    purple_conversation_close_logs(theirs);

    // The stand-in goes once its last tab is closed, after
    purple_conversation_destroy(ours);
    while (g_main_context_iteration(nullptr, FALSE)) {}
    ASSERT_EQ(standIn, purple_conversation_get_account(ourIm));
    ASSERT_TRUE(isAccountKnown(standIn));
    purple_conversation_destroy(ourIm);
    while (g_main_context_iteration(nullptr, FALSE)) {}
    ASSERT_FALSE(isAccountKnown(standIn));

    purple_account_destroy(other);
    prpl.discardEvents();
}

// A file of so many bytes, its folders made
static void makeFile(const std::string &path, size_t size)
{
    char *folder = g_path_get_dirname(path.c_str());
    ASSERT_EQ(0, g_mkdir_with_parents(folder, 0700));
    g_free(folder);
    ASSERT_TRUE(g_file_set_contents(path.c_str(), std::string(size, 'x').c_str(), size, nullptr));
}

static std::string formatSize(guint64 size)
{
    char       *text = g_format_size(size);
    std::string result(text);
    g_free(text);
    return result;
}

TEST_F(GroupChatTest, AccountDataDeleted)
{
    // The account deleted, what is kept of it is offered to be deleted, by kind, none ticked: only
    // what is ticked goes
    const std::string username = purple_account_get_username(account);
    const std::string database = PurpleTdClient::getBaseDatabasePath() + G_DIR_SEPARATOR_S + username;
    const std::string logs     = std::string(purple_user_dir()) + "/logs/telegram/" + username;
    makeFile(logs + "/someone/2026-12-06.html", 9);
    // A live location's way, written for another program, is of the logs it is in
    makeFile(database + "/live-locations/1-2.gpx", 1);
    makeFile(database + "/photos/1.jpg", 100);
    makeFile(database + "/documents/2.pdf", 1000);
    makeFile(database + "/db.sqlite", 5);
    takeRequestCheckBoxes();
    takeLastNotifyMessage();
    // None ticked, so that nothing goes unless chosen
    const std::vector<RequestCheckBox> checkBoxes = {
        {"logs", "Chat logs (" + formatSize(10) + ")", false},
        {"media", "Downloaded pictures, videos and voice messages (" + formatSize(100) + ")", false},
        {"files", "Downloaded documents and other files (" + formatSize(1000) + ")", false},
        {"database", "Telegram's database of the account: its messages, contacts and sign-in (" + formatSize(5) + ")",
         false},
    };
    // Connected once the program is running
    while (g_main_context_iteration(nullptr, FALSE)) {}

    // Kept, nothing goes
    emitAccountRemoved(account);
    ASSERT_EQ(checkBoxes, takeRequestCheckBoxes());
    ASSERT_TRUE(g_file_test((database + "/photos/1.jpg").c_str(), G_FILE_TEST_EXISTS));
    ASSERT_TRUE(g_file_test((logs + "/someone/2026-12-06.html").c_str(), G_FILE_TEST_EXISTS));
    ASSERT_EQ("", takeLastNotifyMessage());

    // The logs and the pictures ticked: they go, with their folders, the rest stays
    setRequestAnswers({{{"logs", "1"}, {"media", "1"}}});
    emitAccountRemoved(account);
    ASSERT_EQ(checkBoxes, takeRequestCheckBoxes());
    ASSERT_FALSE(g_file_test(logs.c_str(), G_FILE_TEST_EXISTS));
    ASSERT_FALSE(g_file_test((database + "/live-locations").c_str(), G_FILE_TEST_EXISTS));
    ASSERT_FALSE(g_file_test((database + "/photos").c_str(), G_FILE_TEST_EXISTS));
    ASSERT_TRUE(g_file_test((database + "/documents/2.pdf").c_str(), G_FILE_TEST_EXISTS));
    ASSERT_TRUE(g_file_test((database + "/db.sqlite").c_str(), G_FILE_TEST_EXISTS));
    ASSERT_EQ("Account deleted\nDeleted, " + formatSize(110) + " freed.\n", takeLastNotifyMessage());

    // The rest ticked too: the account's folder goes with it; the logs, gone, are not offered
    setRequestAnswers({{{"files", "1"}, {"database", "1"}}});
    emitAccountRemoved(account);
    const std::vector<RequestCheckBox> rest(checkBoxes.begin() + 2, checkBoxes.end());
    ASSERT_EQ(rest, takeRequestCheckBoxes());
    ASSERT_FALSE(g_file_test(database.c_str(), G_FILE_TEST_EXISTS));
    ASSERT_EQ("Account deleted\nDeleted, " + formatSize(1005) + " freed.\n", takeLastNotifyMessage());

    // With nothing left, nothing is asked
    emitAccountRemoved(account);
    ASSERT_TRUE(takeRequestCheckBoxes().empty());
    ASSERT_EQ("", takeLastNotifyMessage());

    // The account's folder a link to one elsewhere, which may hold more: not looked into
    const std::string elsewhere = std::string(purple_user_dir()) + "/elsewhere";
    makeFile(elsewhere + "/photos/1.jpg", 100);
    ASSERT_EQ(0, symlink("../elsewhere", database.c_str()));
    emitAccountRemoved(account);
    ASSERT_TRUE(takeRequestCheckBoxes().empty());
    ASSERT_TRUE(g_file_test((elsewhere + "/photos/1.jpg").c_str(), G_FILE_TEST_EXISTS));
    ASSERT_EQ(0, g_remove(database.c_str()));
    ASSERT_EQ(0, g_remove((elsewhere + "/photos/1.jpg").c_str()));
    ASSERT_EQ(0, g_rmdir((elsewhere + "/photos").c_str()));
    ASSERT_EQ(0, g_rmdir(elsewhere.c_str()));
}

TEST_F(GroupChatTest, ReportMember)
{
    loginWithBasicGroup();
    tgl.update(standardUpdateUser(0));
    PurpleTdClient *client = PurpleTdClient::findConnected(("+" + selfPhoneNumber).c_str());
    ASSERT_NE(nullptr, client);
    const ChatId group = ChatId::fromString(std::to_string(groupChatId).c_str());
    const UserId user  = UserId::fromString(std::to_string(userIds[0]).c_str());

    // Through our private chat with them, which Telegram may take no report about: told in the group
    client->reportSender(group, user);
    tgl.verifyRequest(createPrivateChat(userIds[0], false));
    tgl.reply(std::move(standardPrivateChat(0)->chat_));
    prpl.verifyEvents(ServGotJoinedChatEvent(connection, 1, groupChatPurpleName, groupChatTitle),
                      ConversationWriteEvent(groupChatPurpleName, NotificationWho,
                                             "Telegram takes no report about " + userFirstNames[0] + " " +
                                             userLastNames[0] + " from here.",
                                             PURPLE_MESSAGE_NO_LOG, 0));

    // The reason chosen, then details, all told in the group, the private chat not opened
    client->reportSender(group, user);
    tgl.verifyRequest(createPrivateChat(userIds[0], false));
    {
        object_ptr<updateNewChat> update = standardPrivateChat(0);
        update->chat_->can_be_reported_ = true;
        tgl.reply(std::move(update->chat_));
    }
    tgl.verifyRequest(reportChat(chatIds[0], "", {}, ""));
    setRequestAnswers({{{"reason", "0"}}});
    {
        std::vector<object_ptr<reportOption>> options;
        options.push_back(makeReportOption("spam", "Spam"));
        tgl.reply(makeReportOptionRequired("Why?", std::move(options)));
    }
    tgl.verifyRequest(reportChat(chatIds[0], "spam", {}, ""));
    tgl.reply(makeReportTextRequired("spam2", true));
    prpl.verifyEvents(RequestInputEvent(nullptr, account, nullptr, nullptr));
    prpl.inputEnter("Sells things");
    tgl.verifyRequest(reportChat(chatIds[0], "spam2", {}, "Sells things"));
    tgl.reply(make_object<reportChatResultOk>());
    prpl.verifyEvents(ConversationWriteEvent(groupChatPurpleName, NotificationWho,
                                             "Reported to Telegram's moderators.", PURPLE_MESSAGE_SYSTEM, 0));
}

TEST_F(GroupChatTest, MuteMember)
{
    constexpr int purpleChatId = 1;
    loginWithBasicGroup();
    GHashTable *components = g_hash_table_new_full(g_str_hash, g_str_equal, nullptr, g_free);
    g_hash_table_insert(components, (char *)"id", g_strdup(groupChatPurpleName.c_str()));
    pluginInfo().join_chat(connection, components);
    g_hash_table_destroy(components);
    PurpleConversation *conv = purple_find_conversation_with_account(PURPLE_CONV_TYPE_CHAT,
                                                                     groupChatPurpleName.c_str(), account);
    ASSERT_NE(nullptr, conv);
    // A buddy, and someone who is not one
    purple_blist_add_buddy(purple_buddy_new(account, purpleUserName(0).c_str(), "Alice Smith"), nullptr, nullptr,
                           nullptr);
    purple_conv_chat_add_user(PURPLE_CONV_CHAT(conv), purpleUserName(0).c_str(), nullptr, PURPLE_CBFLAGS_NONE, FALSE);
    purple_conv_chat_add_user(PURPLE_CONV_CHAT(conv), purpleUserName(1).c_str(), nullptr, PURPLE_CBFLAGS_NONE, FALSE);
    prpl.discardEvents();
    const auto notice = PURPLE_MESSAGE_NO_LOG;

    prpl.runCommand("mute", conv, {});
    prpl.verifyEvents(ConversationWriteEvent(groupChatPurpleName, "", "Nobody is muted here.", notice, 0));

    // By the name as typed, everywhere: the buddy's sounds off
    prpl.runCommand("mute", conv, {"alicesmith"});
    prpl.verifyEvents(ConversationWriteEvent(groupChatPurpleName, "", "Alice Smith: muted everywhere.", notice, 0));
    EXPECT_TRUE(isMemberMuted(account, groupChatPurpleName.c_str(), purpleUserName(0).c_str()));
    EXPECT_TRUE(purple_blist_node_get_bool(&purple_find_buddy(account, purpleUserName(0).c_str())->node,
                                           "gtk-mute-sound"));
    EXPECT_FALSE(areMemberMentionsMuted(account, groupChatPurpleName.c_str(), purpleUserName(0).c_str()));

    // Not a buddy: only in this group
    prpl.runCommand("mute", conv, {"mentions " + purpleUserName(1)});
    prpl.verifyEvents(ConversationWriteEvent(groupChatPurpleName, "",
        purpleUserName(1) + " is not a buddy: write &quot;here&quot; to mute in this group only.", notice, 0));
    prpl.runCommand("mute", conv, {"mentions " + purpleUserName(1) + " here"});
    prpl.verifyEvents(ConversationWriteEvent(groupChatPurpleName, "",
        purpleUserName(1) + ": mentions muted in this group.", notice, 0));
    EXPECT_TRUE(areMemberMentionsMuted(account, groupChatPurpleName.c_str(), purpleUserName(1).c_str()));
    EXPECT_FALSE(isMemberMuted(account, groupChatPurpleName.c_str(), purpleUserName(1).c_str()));

    prpl.runCommand("unmute", conv, {"Alice Smith"});
    prpl.verifyEvents(ConversationWriteEvent(groupChatPurpleName, "", "Alice Smith: no longer muted everywhere.",
                                             notice, 0));
    EXPECT_FALSE(isMemberMuted(account, groupChatPurpleName.c_str(), purpleUserName(0).c_str()));

    prpl.runCommand("mute", conv, {"nobody"});
    prpl.verifyEvents(ConversationWriteEvent(groupChatPurpleName, "",
        "No member &quot;nobody&quot; here. Write /mute [mentions] MEMBER [here], or /unmute so.", notice, 0));
    (void)purpleChatId;
}

TEST_F(GroupChatTest, InviteFound)
{
    constexpr int purpleChatId = 1;
    loginWithBasicGroup();

    GHashTable *components = g_hash_table_new_full (g_str_hash, g_str_equal, nullptr, g_free);
    g_hash_table_insert(components, (char *)"id", g_strdup((groupChatPurpleName).c_str()));
    pluginInfo().join_chat(connection, components);
    g_hash_table_destroy(components);
    prpl.verifyEvents(
        ServGotJoinedChatEvent(connection, purpleChatId, groupChatPurpleName, groupChatTitle),
        PresentConversationEvent(groupChatPurpleName)
    );

    // By phone number, Telegram finding whoever has it
    pluginInfo().chat_invite(connection, purpleChatId, nullptr, "+15555550123");
    tgl.verifyRequest(searchUserByPhoneNumber("+15555550123", false));
    tgl.update(standardUpdateUserNoPhone(1));
    tgl.reply(makeUser(userIds[1], userFirstNames[1], userLastNames[1], "", make_object<userStatusOffline>()));
    tgl.verifyRequest(addChatMember(groupChatId, userIds[1], 0));
    tgl.reply(make_object<failedToAddMembers>());

    // By @username, after contacts and chats
    pluginInfo().chat_invite(connection, purpleChatId, nullptr, "@someone");
    tgl.verifyRequest(searchContacts("@someone", 50));
    tgl.reply(make_object<users>(0, std::vector<int64_t>()));
    tgl.verifyRequest(*makeSearchChatsOnServer("@someone", 50));
    tgl.reply(make_object<chats>(0, std::vector<int64_t>()));
    tgl.verifyRequest(searchPublicChat("someone"));
    // TDLib tells of the user, with the username, before the chat
    auto withUsername = makeUser(userIds[1], userFirstNames[1], userLastNames[1], "", make_object<userStatusOffline>());
    withUsername->usernames_                     = make_object<usernames>();
    withUsername->usernames_->editable_username_ = "someone";
    withUsername->usernames_->active_usernames_.push_back("someone");
    tgl.update(make_object<updateUser>(std::move(withUsername)));
    prpl.discardEvents();
    tgl.reply(makeChat(userIds[1] * 10, make_object<chatTypePrivate>(userIds[1]), "", nullptr, 0, 0, 0));
    tgl.verifyRequest(addChatMember(groupChatId, userIds[1], 0));
    tgl.reply(make_object<failedToAddMembers>());

    // Refused for their privacy settings, as the result says, or by an error, both in words
    pluginInfo().chat_invite(connection, purpleChatId, nullptr, purpleUserName(1).c_str());
    tgl.verifyRequest(addChatMember(groupChatId, userIds[1], 0));
    std::vector<object_ptr<failedToAddMember>> failed;
    failed.push_back(make_object<failedToAddMember>());
    failed.back()->user_id_ = userIds[1];
    tgl.reply(make_object<failedToAddMembers>(std::move(failed)));
    prpl.verifyEvents(ConversationWriteEvent(
        groupChatPurpleName, NotificationWho,
        "Cannot add user to group: they take invitations to groups only from their contacts; send them the "
        "group's invite link instead",
        PURPLE_MESSAGE_SYSTEM, 0
    ));

    pluginInfo().chat_invite(connection, purpleChatId, nullptr, purpleUserName(1).c_str());
    tgl.verifyRequest(addChatMember(groupChatId, userIds[1], 0));
    tgl.reply(make_object<error>(400, "USER_ALREADY_PARTICIPANT"));
    prpl.verifyEvents(ConversationWriteEvent(
        groupChatPurpleName, NotificationWho,
        "Cannot add user to group: they are in the group already",
        PURPLE_MESSAGE_SYSTEM, 0
    ));

    // A @username is its owner's, though another's display name reads as it, loosely
    constexpr int32_t lookalikeId = 1001, ownerId = 1002;
    tgl.update(make_object<updateUser>(makeUser(lookalikeId, "@The", "Owner", "", make_object<userStatusOffline>())));
    auto owner = makeUser(ownerId, "Owner", "", "", make_object<userStatusOffline>());
    owner->usernames_                     = make_object<usernames>();
    owner->usernames_->editable_username_ = "theowner";
    owner->usernames_->active_usernames_.push_back("theowner");
    tgl.update(make_object<updateUser>(std::move(owner)));
    prpl.discardEvents();
    pluginInfo().chat_invite(connection, purpleChatId, nullptr, "@theowner");
    tgl.verifyRequest(addChatMember(groupChatId, ownerId, 0));
    tgl.reply(make_object<failedToAddMembers>());

    // Nobody is added unasked by a name they gave themselves, or a username typed as a name
    constexpr int32_t strangerId = 1003;
    auto stranger = makeUser(strangerId, "Mom", "", "", make_object<userStatusOffline>());
    stranger->usernames_                     = make_object<usernames>();
    stranger->usernames_->editable_username_ = "mariya";
    stranger->usernames_->active_usernames_.push_back("mariya");
    auto strangerUpdate   = make_object<updateUser>();
    strangerUpdate->user_ = std::move(stranger);
    tgl.update(std::move(strangerUpdate));
    prpl.discardEvents();
    auto verifyAsked = [this](const std::string &typed) {
        prpl.verifyEvents(ConversationWriteEvent(
            groupChatPurpleName, NotificationWho,
            "Cannot add user to group: No contact is saved with exactly the name '" + typed + "'",
            PURPLE_MESSAGE_NO_LOG, 0
        ));
    };
    pluginInfo().chat_invite(connection, purpleChatId, nullptr, "Mom");
    tgl.verifyNoRequests();
    verifyAsked("Mom");
    pluginInfo().chat_invite(connection, purpleChatId, nullptr, "mariya");
    tgl.verifyNoRequests();
    verifyAsked("mariya");
    pluginInfo().chat_invite(connection, purpleChatId, nullptr, "@mariya");
    tgl.verifyRequest(addChatMember(groupChatId, strangerId, 0));
    tgl.reply(make_object<failedToAddMembers>());

    // Saved as a contact by that name, they are who is meant
    auto saved = makeUser(strangerId, "Mom", "", "", make_object<userStatusOffline>());
    saved->is_contact_ = true;
    auto savedUpdate   = make_object<updateUser>();
    savedUpdate->user_ = std::move(saved);
    tgl.update(std::move(savedUpdate));
    prpl.discardEvents();
    pluginInfo().chat_invite(connection, purpleChatId, nullptr, "Mom");
    tgl.verifyRequest(addChatMember(groupChatId, strangerId, 0));
    tgl.reply(make_object<failedToAddMembers>());
}
