#include "tdlib-purple.h"
#include "config.h"
#include "td-client.h"
#include "account-removal.h"
#include "client-utils.h"
#include "purple-info.h"
#include "format.h"
#include "buildopt.h"
#include "pidgin-ui.h"
#include "live-route.h"
#include "pidgin-tray.h"
#include "pidgin-member-menu.h"
#include "pidgin-poll-window.h"
#include "member-mute.h"
#include "receiving.h"
#include "clipboard.h"
#include "user-info.h"
#include <purple.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>
#include <algorithm>
#include <array>
#include <deque>
#include <mutex>
#include <unistd.h>

#ifndef NoLottie
#include <rlottie.h>
#endif

static const char *tgprpl_list_icon (PurpleAccount *, PurpleBuddy *)
{
    return "telegram";
}

static void tgprpl_tooltip_text (PurpleBuddy *buddy, PurpleNotifyUserInfo *info, gboolean)
{
    PurpleTdClient *tdClient = getTdClient(purple_buddy_get_account(buddy));
    if (!tdClient) return;

    std::vector<const td::td_api::user *> users;
    tdClient->getUsers(purple_buddy_get_name(buddy), users);

    if ((users.size() == 1) && users[0]->status_) {
        std::string lastOnline = getLastOnline(*users[0]->status_);
        if (!lastOnline.empty()) {
            // TRANSLATOR: Buddy infobox, key
            purple_notify_user_info_add_pair(info, _("Last online"), lastOnline.c_str());
        }
    }
}

static GList *tgprpl_status_types (PurpleAccount *)
{
    GList *types = nullptr;
    PurpleStatusType *type;

    type = purple_status_type_new_full (PURPLE_STATUS_AVAILABLE, nullptr, nullptr, FALSE, TRUE, FALSE);
    types = g_list_prepend (types, type);

    type = purple_status_type_new_full (PURPLE_STATUS_AWAY, nullptr, nullptr, FALSE, FALSE, FALSE);
    types = g_list_prepend (types, type);

    type = purple_status_type_new_full (PURPLE_STATUS_OFFLINE, nullptr, nullptr, FALSE, TRUE, FALSE);
    types = g_list_prepend (types, type);

    return g_list_reverse (types);
}

struct RequestData {
    PurpleAccount *account;
    std::string stringData;

    RequestData(PurpleAccount *account) : account(account) {}
};

static void cancelRequest(RequestData *data, int)
{
    delete data;
}

static void deleteGroupConfirm(RequestData *data, int)
{
    std::unique_ptr<RequestData> request(data);
    PurpleTdClient *tdClient = getTdClient(request->account);

    if (tdClient)
        tdClient->leaveGroup(request->stringData, true);
}

// Ours, with others in it: kept for them, we having left it
static void deleteGroupForSelf(RequestData *data, int)
{
    std::unique_ptr<RequestData> request(data);
    PurpleTdClient *tdClient = getTdClient(request->account);

    if (tdClient)
        tdClient->leaveGroup(request->stringData, true, false);
}

static void leaveGroupConfirm(RequestData *data, int)
{
    std::unique_ptr<RequestData> request(data);
    PurpleTdClient *tdClient = getTdClient(request->account);

    if (tdClient)
        tdClient->leaveGroup(request->stringData, false);
}

static void leaveGroup(PurpleBlistNode *node, gpointer)
{
    if (! PURPLE_BLIST_NODE_IS_CHAT(node))
        return;

    PurpleChat     *chat     = PURPLE_CHAT(node);
    PurpleAccount  *account  = purple_chat_get_account(chat);
    PurpleTdClient *tdClient = getTdClient(account);
    if (tdClient) {
        const char  *chatName  = getChatName(purple_chat_get_components(chat));
        RequestData *request   = new RequestData(account);
        request->stringData = chatName ? chatName : "";

        if (tdClient->getBasicGroupMembership(chatName) == BasicGroupMembership::Creator) {
            // TRANSLATOR: Owning group deletion dialog, title
            purple_request_action(purple_account_get_connection(account), _("Leaving group"),
                                  // TRANSLATOR: Owning group deletion dialog, primary content
                                  _("Confirm deleting group"),
                                  // TRANSLATOR: Owning group deletion dialog, secondary content
                                  _("Leaving basic group you created will delete the group. Continue?"),
                                  0, account, nullptr, nullptr, request, 2,
                                  // TRANSLATOR: Owning group deletion dialog, alternative is "_No"
                                  _("_Yes"), leaveGroupConfirm,
                                  // TRANSLATOR: Owning group deletion dialog, alternative is "_Yes"
                                  _("_No"), cancelRequest);
        } else {
            // TRANSLATOR: Group leave dialog, title
            purple_request_action(purple_account_get_connection(account), _("Leaving group"),
                                  // TRANSLATOR: Group leave dialog, content
                                  _("Leave the group?"), nullptr,
                                  0, account, nullptr, nullptr, request, 2,
                                  // TRANSLATOR: Group leave dialog, alternative is "_No"
                                  _("_Yes"), leaveGroupConfirm,
                                  // TRANSLATOR: Group leave dialog, alternative is "_Yes"
                                  _("_No"), cancelRequest);
        }
    }
}

static void deleteGroup(PurpleBlistNode *node, gpointer)
{
    if (! PURPLE_BLIST_NODE_IS_CHAT(node))
        return;

    PurpleChat     *chat     = PURPLE_CHAT(node);
    PurpleAccount  *account  = purple_chat_get_account(chat);
    PurpleTdClient *tdClient = getTdClient(account);
    if (tdClient) {
        const char  *chatName = getChatName(purple_chat_get_components(chat));
        RequestData *request  = new RequestData(account);
        request->stringData = chatName ? chatName : "";
        if (chatName && tdClient->canDeleteForOthers(chatName)) {
            // TRANSLATOR: Group deletion dialog, title, for a group or channel of ours with other members
            purple_request_action(purple_account_get_connection(account), _("Deleting group"),
                                  // TRANSLATOR: Group deletion dialog, primary content
                                  _("Delete the group for all its members, or only for yourself?"),
                                  // TRANSLATOR: Group deletion dialog, secondary content
                                  _("Either way, its messages, as you see them on Telegram, and its files and "
                                    "Pidgin's log of it on this computer, are deleted. Only for yourself, you leave "
                                    "it, and the others keep it."),
                                  2, account, nullptr, nullptr, request, 3,
                                  // TRANSLATOR: Group deletion dialog, button. The underscore marks accelerator keys, they must be different!
                                  _("For _everyone"), deleteGroupConfirm,
                                  // TRANSLATOR: Group deletion dialog, button. The underscore marks accelerator keys, they must be different!
                                  _("For _me only"), deleteGroupForSelf,
                                  // TRANSLATOR: Group deletion dialog, button. The underscore marks accelerator keys, they must be different!
                                  _("_Cancel"), cancelRequest);
            return;
        }
        // Deleted for all only by its owner; left otherwise, or, not joined, only taken away here
        // TRANSLATOR: Group deletion confirmation dialog, title
        purple_request_action(purple_account_get_connection(account), _("Deleting group"),
                              // TRANSLATOR: Group deletion confirmation dialog, content
                              _("Delete the group?"),
                              // TRANSLATOR: Group deletion confirmation dialog, secondary content
                              _("Its messages, as you see them on Telegram, and its files and Pidgin's log of it on "
                                "this computer, are deleted too. A group or channel someone else owns is left, or, "
                                "not joined, only taken out of the buddy list."),
                              0, account, nullptr, nullptr, request, 2,
                              // TRANSLATOR: Group deletion dialog, alternative is "_No"
                              _("_Yes"), deleteGroupConfirm,
                              // TRANSLATOR: Group deletion dialog, alternative is "_Yes"
                              _("_No"), cancelRequest);
    }
}

static void showInviteLink(PurpleBlistNode *node, gpointer)
{
    if (! PURPLE_BLIST_NODE_IS_CHAT(node))
        return;

    PurpleChat     *chat     = PURPLE_CHAT(node);
    PurpleAccount  *account  = purple_chat_get_account(chat);
    PurpleTdClient *tdClient = getTdClient(account);
    if (tdClient)
        tdClient->showInviteLink(getChatName(purple_chat_get_components(chat)));
}

static void createSecretChat(PurpleBlistNode *node, gpointer)
{
    if (! PURPLE_BLIST_NODE_IS_BUDDY(node))
        return;

    PurpleBuddy    *buddy    = PURPLE_BUDDY(node);
    PurpleAccount  *account  = purple_buddy_get_account(buddy);
    PurpleTdClient *tdClient = getTdClient(account);
    if (tdClient)
        tdClient->createSecretChat(purple_buddy_get_name(buddy));
}

// Shown in Pidgin's conversation window's Conversation > More menu as well
static PurpleAccount *getBlistNodeAccount(PurpleBlistNode *node)
{
    return PURPLE_BLIST_NODE_IS_CHAT(node) ? purple_chat_get_account(PURPLE_CHAT(node))
                                           : purple_buddy_get_account(PURPLE_BUDDY(node));
}

static void toggleDeletedMessages(PurpleBlistNode *node, gpointer)
{
    PurpleAccount *account = getBlistNodeAccount(node);
    setKeepsDeletedMessages(node, !keepsDeletedMessages(account, node));
}

// Shown in Pidgin's conversation window's Conversation > More menu as well
static void toggleDownloadMedia(PurpleBlistNode *node, gpointer)
{
    PurpleAccount  *account  = getBlistNodeAccount(node);
    bool            download = !downloadsMedia(account, node);
    setDownloadsMedia(node, download);
    PurpleTdClient *tdClient = getTdClient(account);
    if (tdClient && download)
        tdClient->mediaDownloadsAllowed(node);
}

static PurpleMenuAction *makeDownloadMediaAction(PurpleBlistNode *node, PurpleAccount *account)
{
    // What picking it does, there being no check items here
    return purple_menu_action_new(downloadsMedia(account, node) ?
                                  // TRANSLATOR: Contact and conversation menu item, while pictures in the conversation are downloaded as they come. It has them shown as blurred stand-ins instead, downloaded only when asked for.
                                  _("Stop downloading media automatically") :
                                  // TRANSLATOR: Contact and conversation menu item, while pictures in the conversation are shown as blurred stand-ins. It has them downloaded as they come, those on screen at once.
                                  _("Download media automatically"),
                                  PURPLE_CALLBACK(toggleDownloadMedia), nullptr, nullptr);
}

static void toggleLogMedia(PurpleBlistNode *node, gpointer)
{
    PurpleAccount *account = getBlistNodeAccount(node);
    setLogsMedia(node, !logsMedia(account, node));
}

static PurpleMenuAction *makeLogMediaAction(PurpleBlistNode *node, PurpleAccount *account)
{
    // What picking it does, there being no check items here
    return purple_menu_action_new(logsMedia(account, node) ?
                                  // TRANSLATOR: Contact and conversation menu item, while pictures shown are copied beside Pidgin's log. It has them left to Telegram's cache from now on, the log naming them only.
                                  _("Leave pictures out of the log") :
                                  // TRANSLATOR: Contact and conversation menu item, while pictures are left out of Pidgin's log. It has them copied beside the log from now on, kept should Telegram's cache let go of them.
                                  _("Keep pictures in the log"),
                                  PURPLE_CALLBACK(toggleLogMedia), nullptr, nullptr);
}

static void toggleFillInPortions(PurpleBlistNode *node, gpointer)
{
    PurpleAccount *account = getBlistNodeAccount(node);
    setFillsInPortions(node, !fillsInPortions(account, node));
}

static PurpleMenuAction *makeFillAction(PurpleBlistNode *node, PurpleAccount *account)
{
    // What picking it does, there being no check items here
    return purple_menu_action_new(fillsInPortions(account, node) ?
                                  // TRANSLATOR: Contact and conversation menu item, while the conversation's tab, when opened, is filled a few messages at a time, up to 200, Pidgin answering meanwhile. It has up to 60 written at once from the next time on, which is over sooner, but Pidgin stands still for it.
                                  _("Fill the tab at once, with fewer messages") :
                                  // TRANSLATOR: Contact and conversation menu item, while the conversation's tab, when opened, has up to 60 messages written at once. It has up to 200 written a few at a time from the next time on, Pidgin answering meanwhile.
                                  _("Fill the tab a few messages at a time"),
                                  PURPLE_CALLBACK(toggleFillInPortions), nullptr, nullptr);
}

static PurpleMenuAction *makeDeletedMessagesAction(PurpleBlistNode *node, PurpleAccount *account)
{
    // What picking it does, there being no check items here
    return purple_menu_action_new(keepsDeletedMessages(account, node) ?
                                  // TRANSLATOR: Contact and conversation menu item, while deleted messages stay in the conversation window, struck out. It has them removed from now on.
                                  _("Remove deleted messages") :
                                  // TRANSLATOR: Contact and conversation menu item, while deleted messages are removed from the conversation window. It has them stay, struck out, from now on.
                                  _("Keep deleted messages, struck out"),
                                  PURPLE_CALLBACK(toggleDeletedMessages), nullptr, nullptr);
}

static void toggleWipeOwn(PurpleBlistNode *node, gpointer)
{
    setWipesDeletedMessages(node, true, !wipesDeletedMessages(getBlistNodeAccount(node), node, true));
}

static void toggleWipeElsewhere(PurpleBlistNode *node, gpointer)
{
    setWipesDeletedElsewhere(node, !wipesDeletedElsewhere(getBlistNodeAccount(node), node));
}

static void toggleWipeOthers(PurpleBlistNode *node, gpointer)
{
    setWipesDeletedMessages(node, false, !wipesDeletedMessages(getBlistNodeAccount(node), node, false));
}

static PurpleMenuAction *makeWipeOwnAction(PurpleBlistNode *node, PurpleAccount *account)
{
    return purple_menu_action_new(wipesDeletedMessages(account, node, true) ?
                                  // TRANSLATOR: Contact and conversation menu item, while our messages deleted in the conversation are overwritten with blanks in Pidgin's log. It has them kept there from now on.
                                  _("Keep my deleted messages in the log") :
                                  // TRANSLATOR: Contact and conversation menu item, while our messages deleted in the conversation stay in Pidgin's log. It has them overwritten with blanks there from now on.
                                  _("Wipe my deleted messages from the log"),
                                  PURPLE_CALLBACK(toggleWipeOwn), nullptr, nullptr);
}

// For our messages, wiped or not, and, where they are, whether so if deleted elsewhere
static GList *addWipeOwnActions(GList *menu, PurpleBlistNode *node, PurpleAccount *account)
{
    menu = g_list_append(menu, makeWipeOwnAction(node, account));
    if (!wipesDeletedMessages(account, node, true))
        return menu;
    return g_list_append(menu, purple_menu_action_new(wipesDeletedElsewhere(account, node) ?
                                  // TRANSLATOR: Contact and conversation menu item, while our messages deleted on another device are overwritten with blanks in Pidgin's log, as those deleted in Pidgin are. It has them kept there from now on.
                                  _("Keep mine in the log if deleted on another device") :
                                  // TRANSLATOR: Account settings, key (boolean), and contact and conversation menu item, picked to turn it on. Follows "Wipe my deleted messages from the log": off, only those deleted in Pidgin are, not those deleted on the phone, say.
                                  _("Wipe mine also when deleted on another device"),
                                  PURPLE_CALLBACK(toggleWipeElsewhere), nullptr, nullptr));
}

static PurpleMenuAction *makeWipeOthersAction(PurpleBlistNode *node, PurpleAccount *account)
{
    return purple_menu_action_new(wipesDeletedMessages(account, node, false) ?
                                  // TRANSLATOR: Contact and conversation menu item, while others' messages deleted in the conversation are overwritten with blanks in Pidgin's log. It has them kept there from now on.
                                  _("Keep others' deleted messages in the log") :
                                  // TRANSLATOR: Contact and conversation menu item, while others' messages deleted in the conversation stay in Pidgin's log. It has them overwritten with blanks there from now on.
                                  _("Wipe others' deleted messages from the log"),
                                  PURPLE_CALLBACK(toggleWipeOthers), nullptr, nullptr);
}

// A chat names its members, and the senders of its messages, by user id, idNNN, so that two of one
// display name are told apart: shown by the contact's alias, or failing that, by this
static char *tgprpl_get_cb_alias(PurpleConnection *gc, int, const char *who)
{
    PurpleTdClient *tdClient = getTdClient(gc);
    std::string     alias    = (tdClient && who) ? tdClient->getChatMemberAlias(who) : std::string();
    return alias.empty() ? nullptr : g_strdup(alias.c_str());
}

// The conversation Pidgin's IM opens with a chat member, from the menu of their name, is the one
// with them the plugin writes to; Pidgin uses the member's name if there is none
static char *tgprpl_get_cb_real_name(PurpleConnection *gc, int, const char *who)
{
    PurpleTdClient *tdClient = getTdClient(gc);
    std::string     name     = (tdClient && who) ? tdClient->getChatMemberImName(who) : std::string();
    return name.empty() ? nullptr : g_strdup(name.c_str());
}

// Pidgin's list of blocked users is Telegram's
static void setBlocked(PurpleConnection *gc, const char *name, bool blocked)
{
    PurpleTdClient *tdClient = getTdClient(gc);
    UserId          userId   = purpleBuddyNameToUserId(name);
    if (tdClient && userId.valid())
        tdClient->setUserBlocked(userId, blocked);
}

static void tgprpl_add_deny(PurpleConnection *gc, const char *name)
{
    setBlocked(gc, name, true);
}

static void tgprpl_rem_deny(PurpleConnection *gc, const char *name)
{
    setBlocked(gc, name, false);
}

// The chat of a contact, or of a group, in the contact list
static ChatId getBlistNodeChatId(PurpleTdClient *tdClient, PurpleBlistNode *node)
{
    if (PURPLE_BLIST_NODE_IS_CHAT(node))
        return getTdlibChatId(getChatName(purple_chat_get_components(PURPLE_CHAT(node))));
    if (PURPLE_BLIST_NODE_IS_BUDDY(node))
        return tdClient->getPrivateChatId(purpleBuddyNameToUserId(purple_buddy_get_name(PURPLE_BUDDY(node))));
    return ChatId();
}

static void reportBlistNode(PurpleBlistNode *node, gpointer)
{
    PurpleTdClient *tdClient = getTdClient(getBlistNodeAccount(node));
    if (!tdClient)
        return;
    ChatId chatId = getBlistNodeChatId(tdClient, node);
    if (chatId.valid())
        tdClient->confirmReportChat(chatId);
}

static void showBlistNodeInfo(PurpleBlistNode *node, gpointer)
{
    PurpleTdClient *tdClient = getTdClient(getBlistNodeAccount(node));
    ChatId          chatId   = tdClient ? getBlistNodeChatId(tdClient, node) : ChatId();
    if (chatId.valid())
        tdClient->showChatInfo(chatId);
}

// The window of what is known of the chat and of its messages of each kind, where there is one
static void addInfoAction(GList *&menu, PurpleBlistNode *node)
{
    PurpleTdClient *tdClient = getTdClient(getBlistNodeAccount(node));
    if (tdClient && canShowInfoWindows() && getBlistNodeChatId(tdClient, node).valid())
        // TRANSLATOR: Contact and group menu item; it opens a window of tabs: what is known of them, then their photos and videos, files, links and the rest.
        menu = g_list_append(menu, purple_menu_action_new(_("Media, files and links…"),
                                                          PURPLE_CALLBACK(showBlistNodeInfo), nullptr, nullptr));
}

static void createBlistNodePoll(PurpleBlistNode *node, gpointer)
{
    PurpleTdClient *tdClient = getTdClient(getBlistNodeAccount(node));
    ChatId          chatId   = tdClient ? getBlistNodeChatId(tdClient, node) : ChatId();
    if (chatId.valid())
        tdClient->createPoll(chatId);
}

// Where a poll may be sent, and there is a window to make it in
static void addPollAction(GList *&menu, PurpleBlistNode *node)
{
    PurpleTdClient *tdClient = getTdClient(getBlistNodeAccount(node));
    if (tdClient && canShowPollWindow() && tdClient->canSendPoll(getBlistNodeChatId(tdClient, node)))
        // TRANSLATOR: Contact and group menu item; it opens a window to make a poll in, and send it to the chat.
        menu = g_list_append(menu, purple_menu_action_new(_("New poll…"), PURPLE_CALLBACK(createBlistNodePoll),
                                                          nullptr, nullptr));
}

// Where Telegram takes a report about the chat as a whole
static void addReportAction(GList *&menu, PurpleBlistNode *node)
{
    PurpleTdClient *tdClient = getTdClient(getBlistNodeAccount(node));
    if (!tdClient)
        return;
    ChatId chatId = getBlistNodeChatId(tdClient, node);
    if (!chatId.valid() || !tdClient->canReportChat(chatId))
        return;
    std::string label = PurpleTdClient::getReportLabel(tdClient->getChatTitle(chatId));
    menu = g_list_append(menu, purple_menu_action_new(label.c_str(), PURPLE_CALLBACK(reportBlistNode), nullptr, nullptr));
}

static GList* tgprpl_blist_node_menu (PurpleBlistNode *node)
{
    GList *menu = nullptr;

    if (PURPLE_BLIST_NODE_IS_CHAT(node)) {
        PurpleChat *chat = PURPLE_CHAT(node);
        if (!getTdlibChatId(getChatName(purple_chat_get_components(chat))).valid())
            return menu;

        PurpleMenuAction* action;
        // TRANSLATOR: Group menu action item
        action = purple_menu_action_new(_("Leave group"),
                                        PURPLE_CALLBACK(leaveGroup),
                                        nullptr, nullptr);
        menu = g_list_append(menu, action);

        // TRANSLATOR: Group menu action item
        action = purple_menu_action_new(_("Delete group"),
                                        PURPLE_CALLBACK(deleteGroup),
                                        nullptr, nullptr);
        menu = g_list_append(menu, action);

        // TRANSLATOR: Group menu action item
        action = purple_menu_action_new(_("Show invite link"),
                                        PURPLE_CALLBACK(showInviteLink),
                                        nullptr, nullptr);
        menu = g_list_append(menu, action);

        menu = g_list_append(menu, makeDeletedMessagesAction(node, purple_chat_get_account(chat)));
        menu = addWipeOwnActions(menu, node, purple_chat_get_account(chat));
        menu = g_list_append(menu, makeWipeOthersAction(node, purple_chat_get_account(chat)));
        menu = g_list_append(menu, makeDownloadMediaAction(node, purple_chat_get_account(chat)));
        menu = g_list_append(menu, makeLogMediaAction(node, purple_chat_get_account(chat)));
        menu = g_list_append(menu, makeFillAction(node, purple_chat_get_account(chat)));
        addPollAction(menu, node);
        addInfoAction(menu, node);
        addReportAction(menu, node);
    } else if ( PURPLE_BLIST_NODE_IS_BUDDY(node) &&
                purpleBuddyNameToUserId(purple_buddy_get_name(PURPLE_BUDDY(node))).valid() )
    {
        PurpleMenuAction *action;
        // TRANSLATOR: Buddy menu action item
        action = purple_menu_action_new(_("Start secret chat"),
                                        PURPLE_CALLBACK(createSecretChat),
                                        nullptr, nullptr);
        menu = g_list_append(menu, action);

        menu = g_list_append(menu, makeDeletedMessagesAction(node, purple_buddy_get_account(PURPLE_BUDDY(node))));
        menu = addWipeOwnActions(menu, node, purple_buddy_get_account(PURPLE_BUDDY(node)));
        menu = g_list_append(menu, makeWipeOthersAction(node, purple_buddy_get_account(PURPLE_BUDDY(node))));
        menu = g_list_append(menu, makeDownloadMediaAction(node, purple_buddy_get_account(PURPLE_BUDDY(node))));
        menu = g_list_append(menu, makeLogMediaAction(node, purple_buddy_get_account(PURPLE_BUDDY(node))));
        menu = g_list_append(menu, makeFillAction(node, purple_buddy_get_account(PURPLE_BUDDY(node))));
        addPollAction(menu, node);
        addInfoAction(menu, node);
        addReportAction(menu, node);
    } else if (PURPLE_BLIST_NODE_IS_BUDDY(node) &&
               purpleBuddyNameToSecretChatId(purple_buddy_get_name(PURPLE_BUDDY(node))).valid())
        // Its tab is filled as any other
        menu = g_list_append(menu, makeFillAction(node, purple_buddy_get_account(PURPLE_BUDDY(node))));

    return menu;
}

static GList *tgprpl_chat_join_info (PurpleConnection *)
{
    return getChatJoinInfo();
}

static GHashTable *tgprpl_chat_info_defaults (PurpleConnection *, const char *chat_name)
{
    GHashTable *components = g_hash_table_new_full (g_str_hash, g_str_equal, nullptr, g_free);
    g_hash_table_insert(components, (gpointer)getChatNameComponent(), g_strdup(chat_name));
    return components;
}

static ITransceiverBackend *g_testBackend = nullptr;

void tgprpl_set_test_backend(ITransceiverBackend *backend)
{
    g_testBackend = backend;
}

void tgprpl_set_single_thread()
{
    AccountThread::setSingleThread();
}

struct PurpleConversationInfo {
    std::string accountName;
    std::string convName;
    PurpleConversationType type;
};

static gboolean sendConversationReadReceipts(void *arg)
{
    std::unique_ptr<PurpleConversationInfo> info(static_cast<PurpleConversationInfo *>(arg));
    PurpleAccount *account = purple_accounts_find(info->accountName.c_str(), config::pluginId);
    PurpleConversation *conv = nullptr;
    PurpleTdClient *tdClient = nullptr;
    if (account != nullptr) {
        tdClient = getTdClient(account);
        conv = purple_find_conversation_with_account(info->type, info->convName.c_str(), account);
    }

    if (conv && tdClient)
        tdClient->sendReadReceipts(conv);

    return G_SOURCE_REMOVE;
}

static void
conversation_updated_cb(PurpleConversation *conv, PurpleConvUpdateType type)
{
    PurpleAccount *account = purple_conversation_get_account(conv);
    if (!isOurAccount(account))
        return;
    if (type == PURPLE_CONV_UPDATE_TITLE) {
        // Pidgin sets it anew, from an alias, without the mark
        PurpleTdClient *tdClient = getTdClient(account);
        if (tdClient)
            tdClient->markConversation(conv);
    }
    if (type == PURPLE_CONV_UPDATE_UNSEEN) {
        // With pidgin, when this callback is triggered by conversation window coming into window
        // manager focus, purple_conversation_has_focus will still return false if called right now,
        // so postpone the rest by half a second to get a better value when
        // purple_conversation_has_focus is called down the line to determine if the read receipts
        // should actually be sent.
        PurpleConversationInfo *arg = new PurpleConversationInfo;
        arg->accountName = purple_account_get_username(account);
        arg->convName = purple_conversation_get_name(conv);
        arg->type = purple_conversation_get_type(conv);
        g_timeout_add(500, sendConversationReadReceipts, arg);
    }
}

// A conversation just opened, or a group chat's joined again, filled once Pidgin has set it up,
// the account is connected and knows the chat, and the chat is not busy
struct ConversationToFill: PurpleConversationInfo {
    unsigned tries = 0;
};

static const char FILL_PENDING_KEY[] = "tdlib-fill-pending";

static gboolean fillConversation(void *arg)
{
    std::unique_ptr<ConversationToFill> info(static_cast<ConversationToFill *>(arg));
    PurpleAccount      *account  = purple_accounts_find(info->accountName.c_str(), config::pluginId);
    PurpleConversation *conv     = account ? purple_find_conversation_with_account(info->type, info->convName.c_str(),
                                                                                   account)
                                           : nullptr;
    if (!conv)
        return G_SOURCE_REMOVE;
    PurpleTdClient *tdClient = getTdClient(account);
    // Waiting so long, it is fetching more than the tab would hold anyway, or will never know it
    enum { RETRY_MS = 1000, MAX_TRIES = 120 };
    if ((!tdClient || !tdClient->fillConversation(conv)) && (++info->tries < MAX_TRIES))
        g_timeout_add(RETRY_MS, fillConversation, info.release());
    else
        purple_conversation_set_data(conv, FILL_PENDING_KEY, nullptr);
    return G_SOURCE_REMOVE;
}

// Both for a conversation just created, and for a group chat's, kept from an earlier connection,
// joined again: Pidgin may well have opened it before the account knew the chat
// Added, or moved: of a chat's move, libpurple tells only this, unlike a buddy's (tgprpl_group_buddy)
static void blistNodeAdded(PurpleBlistNode *node, void *data)
{
    if (!PURPLE_BLIST_NODE_IS_CHAT(node) || (purple_chat_get_account(PURPLE_CHAT(node)) != data))
        return;
    PurpleTdClient *tdClient = getTdClient(purple_chat_get_account(PURPLE_CHAT(node)));
    if (tdClient)
        tdClient->chatMoved(PURPLE_CHAT(node));
}

static void conversationCreated(PurpleConversation *conv, void *data)
{
    PurpleAccount *account = purple_conversation_get_account(conv);
    if (account != data)
        return;
    routeConversationOpened(conv);
    PurpleTdClient *tdClient = getTdClient(account);
    if (tdClient) {
        tdClient->markConversation(conv);
        tdClient->conversationShown(conv, isConversationShown(conv));
    }
    if (!canRedrawConversation(conv) || purple_conversation_get_data(conv, FILL_PENDING_KEY))
        return;
    purple_conversation_set_data(conv, FILL_PENDING_KEY, conv);
    ConversationToFill *info = new ConversationToFill;
    info->accountName = purple_account_get_username(account);
    info->convName    = purple_conversation_get_name(conv);
    info->type        = purple_conversation_get_type(conv);
    g_idle_add(fillConversation, info);
}

// Where which tabs are shown cannot be told, a conversation is shown for as long as it exists
static void deletingConversation(PurpleConversation *conv, void *data)
{
    PurpleAccount  *account  = purple_conversation_get_account(conv);
    if (account == data)
        routeConversationClosing(conv);
    PurpleTdClient *tdClient = (account == data) && !tracksShownConversations() ? getTdClient(account) : nullptr;
    if (tdClient)
        tdClient->conversationShown(conv, false);
}

// Listened to by each account while it is connected, with the account as their handle; those
// withAccount are given it too
struct AccountSignal {
    void          *(*handle)();
    const char     *name;
    PurpleCallback  callback;
    bool            withAccount;
};
static const AccountSignal AccountSignals[] = {
    {purple_conversations_get_handle, "conversation-updated",  PURPLE_CALLBACK(conversation_updated_cb), false},
    {purple_conversations_get_handle, "conversation-created",  PURPLE_CALLBACK(conversationCreated),     true},
    {purple_conversations_get_handle, "chat-joined",           PURPLE_CALLBACK(conversationCreated),     true},
    {purple_conversations_get_handle, "deleting-conversation", PURPLE_CALLBACK(deletingConversation),    true},
    {purple_blist_get_handle,         "blist-node-added",      PURPLE_CALLBACK(blistNodeAdded),          true},
};

// The conversations' signals are registered only after protocols are loaded: "chat-joined" is
// connected at the first login, for forwards to other accounts' chats entered first
static PurplePlugin *g_plugin           = nullptr;
static bool          g_chatJoinedHooked = false;

static void hookChatJoined()
{
    if (g_chatJoinedHooked || !g_plugin)
        return;
    g_chatJoinedHooked = purple_signal_connect(purple_conversations_get_handle(), "chat-joined", g_plugin,
                                               PURPLE_CALLBACK(PurpleTdClient::chatJoined), nullptr) != 0;
}

static void tgprpl_login (PurpleAccount *acct)
{
    purple_debug_misc(config::pluginId, "version %s\n", config::versionString);
    hookChatJoined();
    pidginUiLogin();
    PurpleConnection *gc       = purple_account_get_connection (acct);
    PurpleTdClient   *tdClient = new PurpleTdClient(acct, g_testBackend);

    purple_connection_set_protocol_data (gc, tdClient);
    // As Telegram has it: those listed are blocked, everyone else is not. Pidgin's Block, in another
    // mode, would first empty the list, unblocking everyone else on the server too.
    acct->perm_deny = PURPLE_PRIVACY_DENY_USERS;
    // Pidgin's formatting toolbar, but for what Telegram has no formatting for: font faces and colors
    // it cannot be told to leave out, which are dropped from what is sent
    gc->flags = static_cast<PurpleConnectionFlags>(gc->flags | PURPLE_CONNECTION_HTML |
                                                   PURPLE_CONNECTION_NO_BGCOLOR | PURPLE_CONNECTION_NO_FONTSIZE);

    for (const AccountSignal &signal: AccountSignals)
        purple_signal_connect(signal.handle(), signal.name, acct, signal.callback,
                              signal.withAccount ? acct : nullptr);
}

static void tgprpl_close (PurpleConnection *gc)
{
    // Connected again at the next login
    PurpleAccount *account = purple_connection_get_account(gc);
    for (const AccountSignal &signal: AccountSignals)
        purple_signal_disconnect(signal.handle(), signal.name, account, signal.callback);
    // Where live locations went since they were last logged, logged
    logUnloggedRoutes(account);
    delete getTdClient(gc);
    purple_connection_set_protocol_data(gc, nullptr);
}

// What is sent while a message is being edited in the conversation's input field is the edit
static bool sendEdit(PurpleTdClient *tdClient, PurpleConversation *conv, const char *message)
{
    EntryEdit edit;
    if (!endEntryEdit(conv, &edit))
        return false;
    // With its formatting, as messages are sent; compared so, as Pidgin writes its markup its own way
    auto text = parseFormattedText(message);
    if (isSameFormattedText(*text, *parseFormattedText(edit.original)))
        // TRANSLATOR: In-chat notification, not logged, after a message being edited was sent unchanged.
        showEditOutcome(conv, _("The message is left as it was."));
    else
        tdClient->sendEdit(edit.chatId, edit.messageId, edit.isCaption, edit.media, message);
    return true;
}

// The message the one sent from the conversation replies to, if one was chosen; the choice is used up
static MessageId takeReply(PurpleConversation *conv)
{
    std::string id = takeReplyTarget(conv);
    return id.empty() ? MessageId() : MessageId::fromString(id.c_str());
}

static int tgprpl_send_im (PurpleConnection *gc, const char *who, const char *message, PurpleMessageFlags flags)
{
    PurpleTdClient *tdClient = getTdClient(gc);
    purple_debug_misc(config::pluginId, "tgprpl_send_im to '%s' flags=0x%x\n", who, (unsigned)flags);
    PurpleConversation *conv = purple_find_conversation_with_account(PURPLE_CONV_TYPE_IM, who,
                                                                     purple_connection_get_account(gc));
    if (sendEdit(tdClient, conv, message))
        return 0;
    return tdClient->sendMessage(who, message, takeReply(conv));
}

static unsigned int tgprpl_send_typing (PurpleConnection *gc, const char *who, PurpleTypingState typing)
{
    PurpleTdClient *tdClient = getTdClient(gc);
    tdClient->sendTyping(who, typing == PURPLE_TYPING);
    return 0;
}

// About the user given, with their earlier pictures, if any, whoever goes by the name by now; without
// one, about all who go by it
static void showUserInfo(PurpleTdClient &tdClient, PurpleConnection *gc, const char *who,
                         const td::td_api::chatPhotos *photos, UserId userId = UserId())
{
    std::vector<const td::td_api::user *> users;
    tdClient.getUsers(userId.valid() ? ("id" + std::to_string(userId.value())).c_str() : who, users);

    PurpleNotifyUserInfo *info = purple_notify_user_info_new();
    std::vector<int>      imageIds;
    if (users.empty()) {
        // TRANSLATOR: Buddy infobox, error
        purple_notify_user_info_add_pair(info, _("User not found"), nullptr);
    }

    for (const td::td_api::user *user: users) {
        if (purple_notify_user_info_get_entries(info))
            purple_notify_user_info_add_section_break(info);
        addUserInfo(info, purple_connection_get_account(gc), *user, photos, imageIds);
    }

    purple_notify_userinfo(gc, who, info, nullptr, nullptr);
    purple_notify_user_info_destroy(info);
    // The window holds its own of each picture by now
    for (int id: imageIds)
        purple_imgstore_unref_by_id(id);
}

// Shown once Telegram has told which pictures the user had before, where links to them can be clicked
static void tgprpl_info_show (PurpleConnection *gc, const char *who)
{
    PurpleTdClient *tdClient = getTdClient(gc);
    std::vector<const td::td_api::user *> users;
    tdClient->getUsers(who, users);
    // In Pidgin, the window that lists their files and the rest too. Pidgin has already opened its
    // own, saying "Retrieving...", which would stay so: told of nothing, it is handed back and closed.
    if ((users.size() == 1) && tdClient->showChatInfo(tdClient->getPrivateChatId(getId(*users[0])))) {
        PurpleNotifyUserInfo *info   = purple_notify_user_info_new();
        void                 *window = purple_notify_userinfo(gc, who, info, nullptr, nullptr);
        purple_notify_user_info_destroy(info);
        if (window)
            purple_notify_close(PURPLE_NOTIFY_USERINFO, window);
        return;
    }
    if ((users.size() != 1) || !messageLinksEnabled()) {
        showUserInfo(*tdClient, gc, who, nullptr);
        return;
    }
    std::string accountName = purple_account_get_username(purple_connection_get_account(gc));
    std::string name        = who;
    UserId userId = getId(*users[0]);
    tdClient->fetchInfoPhotos(userId, [accountName, name, userId](const td::td_api::chatPhotos *photos) {
        PurpleTdClient *client = PurpleTdClient::findConnected(accountName.c_str());
        if (client)
            showUserInfo(*client, purple_account_get_connection(purple_accounts_find(accountName.c_str(),
                                                                                    config::pluginId)),
                         name.c_str(), photos, userId);
    });
}

static void tgprpl_set_status (PurpleAccount *, PurpleStatus *)
{
}

// Told by libpurple, by Pidgin's setting of when the user is idle; never, if told not to report it
static void tgprpl_set_idle (PurpleConnection *gc, int idleTime)
{
    PurpleTdClient *tdClient = getTdClient(gc);
    if (tdClient)
        tdClient->setIdle(idleTime != 0);
}

static void tgprpl_add_buddy (PurpleConnection *gc, PurpleBuddy *buddy, PurpleGroup *group)
{
    const char  *phoneNumber = purple_buddy_get_name(buddy);
    const char  *alias       = purple_buddy_get_alias(buddy);
    const char  *groupName   = group ? purple_group_get_name(group) : nullptr;

    std::string  phoneNumberStr = phoneNumber;
    std::string  aliasStr       = alias ? alias : "";

    // Buddy will be re-added with different username if it succeeds
    purple_blist_remove_buddy(buddy);
    // Now original C strings are gone

    PurpleTdClient *tdClient = getTdClient(gc);
    tdClient->addContact(phoneNumberStr, aliasStr, groupName ? groupName : "");
}

// Asked already, by Pidgin: a stranger's buddy too, with nothing of the chat with them kept here, and
// with no contact to remove
static void tgprpl_request_delete_contact (PurpleConnection *gc, PurpleBuddy *buddy, PurpleGroup *)
{
    g_return_if_fail(buddy);
    PurpleTdClient *tdClient = getTdClient(purple_connection_get_account(gc));
    if (tdClient)
        tdClient->removeContactAndPrivateChat(purple_buddy_get_name(buddy), !isTransientBuddy(buddy));
}

// Moved into another group, as by dragging it in Pidgin; the buddy may not have moved yet
static void tgprpl_group_buddy (PurpleConnection *gc, const char *who, const char *, const char *newGroup)
{
    PurpleTdClient *tdClient = getTdClient(purple_connection_get_account(gc));
    if (tdClient && who && newGroup)
        tdClient->buddyMoved(who, newGroup);
}

static std::array<const char *, 3> invitePrefixes {
    "https://t.me/joinchat/",
    "https://telegram.me/joinchat/",
    "https://telegram.dog/joinchat/"
};

static std::array<const char *, 2> groupLinkPrefixes {
    "https://t.me/s/",
    "https://t.me/"
};

static bool isValidInviteLink(const char *link)
{
    return std::any_of(std::begin(invitePrefixes), std::end(invitePrefixes), [link](const char *prefix) {
        return !strncmp(link, prefix, strlen(prefix));
    });
}

static std::string getGroupUsernameFromLink(const char *link)
{
    for (const char *prefix: groupLinkPrefixes) {
        size_t prefixLen = strlen(prefix);
        if (!strncmp(link, prefix, prefixLen) && (strchr(link + prefixLen, '/') == nullptr))
            return link + prefixLen;
    }

    return std::string();
}

static void create_group_chat_cb (RequestData *data, PurpleRequestFields* fields)
{
    std::unique_ptr<RequestData> request(data);

    std::vector<std::string> members;
    for (const char *label: {"user1", "user2", "user3"}) {
        const char *userName = purple_request_fields_get_string(fields, label);
        if (userName && *userName)
            members.emplace_back(userName);
    }

    PurpleTdClient *tdClient = getTdClient(request->account);
    if (tdClient)
        tdClient->createGroup(request->stringData.c_str(), GROUP_TYPE_BASIC, members);
}

static void requestCreateBasicGroup(PurpleConnection *gc, const char *name)
{
    // Telegram doesn't allow to create chats with only one user, so we need to force
    // the user to specify at least one other one.
    PurpleRequestFields* fields = purple_request_fields_new ();
    PurpleRequestFieldGroup* group = purple_request_field_group_new (
        // TRANSLATOR: Group creation dialog, secondary content
        _("Invite at least one additional user by specifying their full name (autocompletion available)."));

    for (const char *id: {"user1", "user2", "user3"})
        // TRANSLATOR: Group creation dialog, label
        purple_request_field_set_type_hint(addStringField(group, id, _("Username")), "screenname");

    purple_request_fields_add_group (fields, group);

    RequestData *data = new RequestData(purple_connection_get_account(gc));
    data->stringData = name;
    // TRANSLATOR: Group creation dialog, title
    purple_request_fields (gc, _("Create group chat"),
                           // TRANSLATOR: Group creation dialog, primary content
                           _("Invite users"), nullptr, fields,
                           // TRANSLATOR: Group creation dialog, alternative is "_Cancel". The underscore marks accelerator keys, they must be different!
                           _("_OK"), G_CALLBACK(create_group_chat_cb),
                           // TRANSLATOR: Group creation dialog, alternative is "_OK". The underscore marks accelerator keys, they must be different!
                           _("_Cancel"), G_CALLBACK(cancelRequest),
                           purple_connection_get_account(gc), nullptr, nullptr, data);
}

static void tgprpl_chat_join (PurpleConnection *gc, GHashTable *data)
{
    PurpleTdClient *tdClient   = getTdClient(gc);
    const char     *name       = getChatName(data);
    const char     *joinString = getChatJoinString(data);

    if (name && *name) {
        if (!tdClient->joinChat(name))
            purple_serv_got_join_chat_failed (gc, data);
    } else if (joinString && *joinString) {
        if (isValidInviteLink(joinString))
            tdClient->joinChatByInviteLink(joinString);
        else {
            std::string name = getGroupUsernameFromLink(joinString);
            if (name.empty() && (strchr(joinString, '/') == nullptr))
                name = joinString;

            if (!name.empty())
                tdClient->joinChatByGroupName(joinString, name.c_str());
            else {
                // TRANSLATOR: Join error dialog, secondary content. all five arguments are URLs. "name" should be part of the URL, and indicate that it can be a name in your language.
                std::string extraMessage = formatMessage(_("Invite link must start with {0}, {1} or {2}. Public group link must be {3}name or {4}name."),
                                                         {invitePrefixes[0], invitePrefixes[1], invitePrefixes[2],
                                                         groupLinkPrefixes[0], groupLinkPrefixes[1]});
                // TRANSLATOR: Join error dialog, title
                purple_notify_error(gc, _("Failed to join chat"),
                                    // TRANSLATOR: Join error dialog, primary content
                                    _("Must be invite link, public group link or group name"),
                                    extraMessage.c_str());
                purple_serv_got_join_chat_failed (gc, data);
            }
        }
    } else {
        const char *groupName  = getChatGroupName(data);
        int         groupType  = getChatGroupType(data);
        if (groupName && *groupName && ((groupType == GROUP_TYPE_BASIC) ||
                                        (groupType == GROUP_TYPE_SUPER) ||
                                        (groupType == GROUP_TYPE_CHANNEL))) {
            if (groupType == GROUP_TYPE_BASIC)
                requestCreateBasicGroup(gc, groupName);
            else
                tdClient->createGroup(groupName, groupType, {});
        } else {
            // TRANSLATOR: Join error dialog, title
            purple_notify_error(gc, _("Failed to join chat"),
                                // TRANSLATOR: Join error dialog, primary content
                                _("Please enter group name and valid type"), nullptr);
            purple_serv_got_join_chat_failed (gc, data);
        }
    }
}

static char *tgprpl_get_chat_name (GHashTable * data)
{
    return g_strdup(getChatName(data));
}

static void tgprpl_chat_invite (PurpleConnection *gc, int id, const char *, const char *who)
{
    PurpleTdClient *tdClient = getTdClient(gc);
    if (tdClient)
        tdClient->addUserToChat(id, who);
}

static int tgprpl_send_chat (PurpleConnection *gc, int id, const char *message, PurpleMessageFlags flags)
{
    purple_debug_misc(config::pluginId, "Sending group chat message: purple chat id %d, flags=0x%x\n",
                      id, (unsigned)flags);
    PurpleTdClient *tdClient = getTdClient(gc);
    PurpleConversation *conv = purple_find_chat(gc, id);
    if (sendEdit(tdClient, conv, message))
        return 0;
    return tdClient->sendGroupMessage(id, message, takeReply(conv));
}

static void tgprpl_rename_buddy(PurpleConnection *gc, const char *who, const char *alias)
{
    PurpleTdClient *tdClient = getTdClient(gc);
    tdClient->renameContact(who, alias);
}

static void renameGroup(PurpleConnection *, const char *,
						PurpleGroup *, GList *)
{
    // If PRPL does not have this function, libpurple will mass-remove all buddies that were in the
    // group (really remove, using remove_buddy) and then mass-create them again with add_buddy.
    // With some effort, it might even work, but it's completely unnecessary, so avoid it by
    // implementing a rename_group that does nothing.
}

static PurpleRoomlist *tgprpl_roomlist_get_list (PurpleConnection *gc)
{
    PurpleTdClient *tdClient = getTdClient(gc);
    PurpleRoomlist *roomlist = purple_roomlist_new(purple_connection_get_account(gc));

    if (tdClient)
        tdClient->getGroupChatList(roomlist);

    return roomlist;
}

static void tgprpl_roomlist_cancel (PurpleRoomlist *)
{
}

static char *getRoomlistChatName(PurpleRoomlistRoom *room)
{
    return g_strdup((char *)purple_roomlist_room_get_fields(room)->data);
}

static gboolean tgprpl_can_receive_file (PurpleConnection *, const char *)
{
    return TRUE;
}

struct UploadData {
    enum class Type {
        User,
        Chat
    };
    PurpleAccount *account;
    Type           type;
    int            chatId;
};

static void startUpload(PurpleXfer *xfer)
{
    const UploadData *data     = static_cast<UploadData *>(xfer->data);
    PurpleTdClient   *tdClient = getTdClient(data->account);
    if (!tdClient)
        return;

    switch (data->type) {
        case UploadData::Type::User: {
            const char *username = purple_xfer_get_remote_user(xfer);
            if (username)
                tdClient->sendFileToChat(xfer, username, PURPLE_CONV_TYPE_IM, 0);
            break;
        }
        case UploadData::Type::Chat: {
            tdClient->sendFileToChat(xfer, nullptr, PURPLE_CONV_TYPE_CHAT, data->chatId);
            break;
        }
    }
}

static void cancelUpload(PurpleXfer *xfer)
{
    std::unique_ptr<UploadData> data(static_cast<UploadData *>(xfer->data));
    PurpleTdClient *tdClient = getTdClient(data->account);

    if (tdClient)
        tdClient->cancelUpload(xfer);
}

static void endUpload(PurpleXfer *xfer)
{
    delete static_cast<UploadData *>(xfer->data);
}

static PurpleXfer *newUploadTransfer(PurpleConnection *gc, const char *who)
{
    PurpleAccount *account = purple_connection_get_account (gc);
    PurpleXfer    *xfer    = purple_xfer_new(account, PURPLE_XFER_SEND, who);
    if (xfer) {
        purple_xfer_set_init_fnc(xfer, startUpload);
        purple_xfer_set_cancel_send_fnc(xfer, cancelUpload);
        purple_xfer_set_end_fnc(xfer, endUpload);
    }

    return xfer;
}

static void tgprpl_send_file (PurpleConnection * gc, const char *who, const char *file)
{
    PurpleXfer *X = newUploadTransfer (gc, who);
    X->data = new UploadData{purple_connection_get_account(gc), UploadData::Type::User, 0};
    if (file) {
        purple_xfer_request_accepted (X, file);
    } else {
        purple_xfer_request (X);
    }
}

#if PURPLE_VERSION_CHECK(2,14,0)
static void sendFileToChat(PurpleConnection *gc, int id, const char *filename)
{
    PurpleConversation *conv = purple_find_chat(gc, id);
    if (!conv) {
        purple_debug_warning(config::pluginId, "No chat conversation with id %d\n", id);
        return;
    }

    PurpleXfer *X = newUploadTransfer(gc, purple_conversation_get_title(conv));
    X->data = new UploadData{purple_connection_get_account(gc), UploadData::Type::Chat, id};

    if (filename) {
        purple_xfer_request_accepted (X, filename);
    } else {
        purple_xfer_request (X);
    }
}
#endif

static GHashTable *tgprpl_get_account_text_table (PurpleAccount *)
{
    GHashTable *HT;
    HT = g_hash_table_new (g_str_hash, g_str_equal);
    static char label[] = "login_label";
    // TRANSLATOR: Account creation, telephone hint. Keep it short!
    g_hash_table_insert(HT, label, _("phone no. (+ country prefix)"));
    return HT;
}

static void tgprpl_set_chat_topic(PurpleConnection *gc, int id, const char *topic)
{
    PurpleTdClient *tdClient = getTdClient(gc);
    tdClient->setGroupDescription(id, topic);
}

static PurpleCmdRet tgprpl_cmd_kick(PurpleConversation *conv, const gchar *, gchar **args, gchar **, void *)
{
    PurpleTdClient *tdClient = getTdClient(conv);

    if (!*args || !tdClient)
        return PURPLE_CMD_RET_FAILED;

    tdClient->kickUserFromChat(conv, *args);
    return PURPLE_CMD_RET_OK;
}

static PurpleCmdRet muteCommand(PurpleConversation *conv, const gchar *, gchar **args, gchar **, void *)
{
    runMuteCommand(conv, (args && *args) ? *args : "", true);
    return PURPLE_CMD_RET_OK;
}

static PurpleCmdRet unmuteCommand(PurpleConversation *conv, const gchar *, gchar **args, gchar **, void *)
{
    runMuteCommand(conv, (args && *args) ? *args : "", false);
    return PURPLE_CMD_RET_OK;
}

static PurpleMediaCaps getMediaCaps(PurpleAccount *, const char *)
{
#ifndef NoVoip
    return PURPLE_MEDIA_CAPS_AUDIO;
#else
    return PURPLE_MEDIA_CAPS_NONE;
#endif
}

static gboolean initiateMedia([[maybe_unused]] PurpleAccount *account, [[maybe_unused]] const char *who, [[maybe_unused]] PurpleMediaSessionType type)
{
#ifndef NoVoip
    if (!(type & PURPLE_MEDIA_AUDIO))
        return FALSE;

    PurpleTdClient *tdClient = getTdClient(account);
    if (tdClient)
        return tdClient->startVoiceCall(who) ? TRUE : FALSE;
    return FALSE;
#else
    return FALSE;
#endif
}

static PurpleCmdRet cancelEditCommand(PurpleConversation *conv, const gchar *, gchar **, gchar **error,
                                      void *)
{
    if (!endEntryEdit(conv, nullptr)) {
        // TRANSLATOR: Error after the /cancel command.
        *error = g_strdup(_("No message is being edited."));
        return PURPLE_CMD_RET_FAILED;
    }
    // TRANSLATOR: In-chat notification, not logged, after the /cancel command.
    showEditOutcome(conv, _("The message is left as it was."));
    return PURPLE_CMD_RET_OK;
}

static PurpleCmdRet hangupCommand(PurpleConversation *conv, const gchar *, gchar **, gchar **, void *)
{
    PurpleTdClient *tdClient = getTdClient(conv);

    if (!tdClient)
        return PURPLE_CMD_RET_FAILED;

    if (tdClient->terminateCall(conv))
        return PURPLE_CMD_RET_OK;
    return PURPLE_CMD_RET_FAILED;
}

static std::vector<PastedPlaceholder> getPlaceholders(const std::vector<const PastedAttachment *> &pasted)
{
    std::vector<PastedPlaceholder> placeholders;
    for (const PastedAttachment *attachment: pasted)
        placeholders.push_back({attachment->placeholder(), attachment->path, attachment->kind});
    return placeholders;
}

// Placeholders for the files or picture, typed into the input field where they are pasted or dropped
static std::vector<PastedPlaceholder> pasted(PurpleConversation *conv, const ClipboardContent &content)
{
    PurpleTdClient *tdClient = getTdClient(conv);
    if (tdClient)
        return getPlaceholders(tdClient->addPasted(content));
    if (content.imageId)
        purple_imgstore_unref_by_id(content.imageId);
    return {};
}

static bool placeholderClicked(PurpleConversation *conv, const std::string &placeholder, PastedForms &forms)
{
    PurpleTdClient *tdClient = getTdClient(conv);
    PlaceholderUse  use      = tdClient ? tdClient->findPasted(placeholder) : PlaceholderUse();
    if (!use.attachment)
        return false;
    forms.path = use.attachment->path;
    forms.kind = use.attachment->kind;
    if (use.attachment->kind != AttachmentKind::Document) {
        forms.other = use.asFile ? use.attachment->placeholder() : use.attachment->filePlaceholder();
        if (!use.asFile)
            // TRANSLATOR: Item of the menu of a pasted picture's or video's placeholder, such as [Image#1], in the message being written.
            forms.otherLabel = _("Send as a file");
        else if (use.attachment->kind == AttachmentKind::Video)
            // TRANSLATOR: Item of the menu of a pasted video's placeholder by its file name, such as [holiday.mp4#2], in the message being written.
            forms.otherLabel = _("Send as a video");
        else if (use.attachment->kind == AttachmentKind::Voice)
            // TRANSLATOR: Item of the menu of a pasted recording's placeholder by its file name, such as [note.ogg#3], in the message being written.
            forms.otherLabel = _("Send as a voice message");
        else
            // TRANSLATOR: Item of the menu of a pasted picture's placeholder by its file name, such as [holiday.jpg#1], in the message being written.
            forms.otherLabel = _("Send as a photo");
    }
    // TRANSLATOR: Item of the menu of a pasted thing's placeholder, such as [Image#1] or [report.pdf#3], in the message being written.
    forms.removeLabel = _("Remove from the message");
    return true;
}

static std::string joinPlaceholders(const std::vector<std::string> &placeholders, const char *separator = " ")
{
    std::string text;
    for (const std::string &placeholder: placeholders)
        text += (text.empty() ? "" : separator) + placeholder;
    return text;
}

// What is on the clipboard, attached to the message being written: the files copied to it, or else
// its picture. Pidgin reads the clipboard and puts the placeholders into the input field; elsewhere
// xclip reads it, and the placeholders, to be written into the message where they go, are said in
// the conversation.
static PurpleCmdRet pasteCommand(PurpleConversation *conv, const gchar *, gchar **, gchar **error, void *)
{
    PurpleTdClient  *tdClient = getTdClient(conv);
    ClipboardContent content;
    std::string      problem;
    bool             inPidgin = readPidginClipboard(conv, content);
    if (inPidgin) {
        if (content.files.empty() && !content.imageId)
            // TRANSLATOR: Error after the /paste command.
            problem = _("There are no files or picture on the clipboard.");
    } else
        readXclip(content, problem);
    if (!problem.empty() || !tdClient) {
        if (content.imageId)
            purple_imgstore_unref_by_id(content.imageId);
        if (!problem.empty())
            *error = g_strdup(problem.c_str());
        return PURPLE_CMD_RET_FAILED;
    }

    if (inPidgin)
        // Pidgin empties the field once the command is done
        pasteIntoEntryLater(conv, getPlaceholders(tdClient->addPasted(content)));
    else {
        std::vector<const PastedAttachment *> pasted = tdClient->addPasted(content);
        if (pasted.empty()) {
            *error = g_strdup(_("There are no files or picture on the clipboard."));
            return PURPLE_CMD_RET_FAILED;
        }
        std::vector<std::string> placeholders;
        for (const PastedAttachment *attachment: pasted) {
            if (attachment->kind == AttachmentKind::Document)
                placeholders.push_back(attachment->placeholder());
            else
                // TRANSLATOR: In-chat notification, of a picture or video pasted, in the list after "Pasted". The arguments are its placeholders, the second by a file name, such as [Image#1] and [holiday.jpg#1].
                placeholders.push_back(formatMessage(_("{0} (or {1}, as a file)"),
                                                     {attachment->placeholder(), attachment->filePlaceholder()}));
        }
        // TRANSLATOR: In-chat notification, not logged, after /paste. The argument is the pasted things' placeholders, such as [Image#1] or [report.pdf].
        std::string notice = formatMessage(_("Pasted {}: write it into the message, where it goes, to send it there."),
                                           joinPlaceholders(placeholders, ", "));
        purple_conversation_write(conv, nullptr, notice.c_str(),
                                  (PurpleMessageFlags)(PURPLE_MESSAGE_SYSTEM | PURPLE_MESSAGE_NO_LOG), time(nullptr));
    }
    return PURPLE_CMD_RET_OK;
}

static char png[] = "png";

static PurplePluginProtocolInfo prpl_info = {
    // The password is the local database's, if it is encrypted
    .options          = (PurpleProtocolOptions)(OPT_PROTO_PASSWORD_OPTIONAL | OPT_PROTO_IM_IMAGE | OPT_PROTO_CHAT_TOPIC),
    .user_splits      = nullptr, // was initialized in tgprpl_init()
    .protocol_options = nullptr, // was initialized in tgprpl_init()

    .icon_spec = {
        .format       = png,
        .min_width    = 1,
        .min_height   = 1,
        .max_width    = 512,
        .max_height   = 512,
        .max_filesize = 64000,
        .scale_rules  = PURPLE_ICON_SCALE_SEND,
    },

    .list_icon                = tgprpl_list_icon,
    .list_emblem              = nullptr,
    .status_text              = nullptr,
    .tooltip_text             = tgprpl_tooltip_text,
    .status_types             = tgprpl_status_types,
    .blist_node_menu          = tgprpl_blist_node_menu,
    .chat_info                = tgprpl_chat_join_info,
    .chat_info_defaults       = tgprpl_chat_info_defaults,
    .login                    = tgprpl_login,
    .close                    = tgprpl_close,
    .send_im                  = tgprpl_send_im,
    .set_info                 = nullptr,
    .send_typing              = tgprpl_send_typing,
    .get_info                 = tgprpl_info_show,
    .set_status               = tgprpl_set_status,
    .set_idle                 = tgprpl_set_idle,
    .change_passwd            = nullptr,
    .add_buddy                = tgprpl_add_buddy,
    .add_buddies              = nullptr,
    .remove_buddy             = tgprpl_request_delete_contact,
    .remove_buddies           = nullptr,
    .add_permit               = nullptr,
    .add_deny                 = tgprpl_add_deny,
    .rem_permit               = nullptr,
    .rem_deny                 = tgprpl_rem_deny,
    .set_permit_deny          = nullptr,
    .join_chat                = tgprpl_chat_join,
    .reject_chat              = nullptr,
    .get_chat_name            = tgprpl_get_chat_name,
    .chat_invite              = tgprpl_chat_invite,
    .chat_leave               = nullptr,
    .chat_whisper             = nullptr,
    .chat_send                = tgprpl_send_chat,
    .keepalive                = nullptr,
    .register_user            = nullptr,
    .get_cb_info              = nullptr,
    .get_cb_away              = nullptr,
    .alias_buddy              = tgprpl_rename_buddy,
    .group_buddy              = tgprpl_group_buddy,
    .rename_group             = renameGroup,
    .buddy_free               = nullptr,
    .convo_closed             = nullptr,
    .normalize                = nullptr,
    .set_buddy_icon           = nullptr,
    .remove_group             = nullptr,
    .get_cb_real_name         = tgprpl_get_cb_real_name,
    .set_chat_topic           = tgprpl_set_chat_topic,
    .find_blist_chat          = nullptr,
    .roomlist_get_list        = tgprpl_roomlist_get_list,
    .roomlist_cancel          = tgprpl_roomlist_cancel,
    .roomlist_expand_category = nullptr,
    .can_receive_file         = tgprpl_can_receive_file,
    .send_file                = tgprpl_send_file,
    .new_xfer                 = newUploadTransfer,
    .offline_message          = nullptr,
    .whiteboard_prpl_ops      = nullptr,
    .send_raw                 = nullptr,
    .roomlist_room_serialize  = getRoomlistChatName,
    .unregister_user          = nullptr,
    .send_attention           = nullptr,
    .get_attention_types      = nullptr,
    .struct_size              = sizeof(PurplePluginProtocolInfo),
    .get_account_text_table   = tgprpl_get_account_text_table,
    .initiate_media           = initiateMedia,
    .get_media_caps           = getMediaCaps,
    .get_moods                = nullptr,
    .set_public_alias         = nullptr,
    .get_public_alias         = nullptr,
    .add_buddy_with_invite    = nullptr,
    .add_buddies_with_invite  = nullptr,
#if PURPLE_VERSION_CHECK(2,14,0)
    .get_cb_alias             = tgprpl_get_cb_alias,
    .chat_can_receive_file    = nullptr,
    .chat_send_file           = sendFileToChat,
#endif
};

// TDLib's C++ API is classes defined in its headers, whose layout changes from one release to the
// next, while its shared libraries carry no version in their sonames. Built against one TDLib and
// run with another, the plugin crashes on the first update holding a class that changed -- so it
// refuses to load instead. The version option is the one thing safe to ask about across such a
// mismatch: getOption and optionValueString hold just a string.
static bool checkTdlibVersion()
{
    if (TDLIB_VERSION_NUMBER == 0)
        return true; // unknown at build time, nothing to compare with

    td::Client::Response resp = td::Client::execute({0, td::td_api::make_object<td::td_api::getOption>("version")});
    if (!resp.object || (resp.object->get_id() != td::td_api::optionValueString::ID)) {
        purple_debug_warning(config::pluginId, "Cannot tell which version of tdlib is running\n");
        return true;
    }

    const std::string &running = static_cast<const td::td_api::optionValueString &>(*resp.object).value_;
    if (running != TDLIB_VERSION_STRING) {
        g_critical("%s: built against tdlib %s, but running with tdlib %s; rebuild it against the latter",
                   config::pluginId, TDLIB_VERSION_STRING, running.c_str());
        return false;
    }

    return true;
}

void tgprpl_open_message_link(const char *link, const LinkProgressRef &progress)
{
    std::string accountName;
    ChatId      chatId;
    MessageId   messageId;
    std::string variant;
    UserId      userId;
    int64_t     photoId   = 0;
    bool        join      = false;
    std::string inviteLink;
    if (parseInviteActionLink(link, accountName, join, inviteLink)) {
        PurpleTdClient *client = PurpleTdClient::findConnected(accountName.c_str());
        if (client)
            client->openInvitation(inviteLink, join);
        else
            // TRANSLATOR: Error dialog, primary content, after an invitation's link in a conversation was clicked. Argument is the account's name.
            purple_notify_error(nullptr, config::pluginName, formatMessage(_("Account {} is not connected."), accountName).c_str(),
                                nullptr);
        return;
    }
    bool        userPhoto = parseUserPhotoLink(link, accountName, userId, photoId);
    if (!userPhoto && !parseMessageLink(link, accountName, chatId, messageId, variant)) {
        purple_debug_warning(config::pluginId, "Not a link to a message: %s\n", link);
        return;
    }
    // A live location's way, charted, or opened in the desktop's program for GPS tracks: as logged
    // before, if the account is connected, and as kept in memory since
    if (!userPhoto && ((variant == ROUTE_VARIANT) || (variant == GPX_VARIANT))) {
        PurpleAccount  *account = purple_accounts_find(accountName.c_str(), config::pluginId);
        PurpleTdClient *client  = PurpleTdClient::findConnected(accountName.c_str());
        if (client)
            client->loadLiveRoute(chatId, messageId);
        std::string url;
        if (account && (variant == ROUTE_VARIANT))
            url = serveLiveRoute(getRouteName(account, chatId, messageId));
        else if (account && writeLiveTrack(account, chatId, messageId, url))
            url = makeFileUri(url);
        else
            url.clear();
        if (url.empty())
            // TRANSLATOR: Error dialog, primary content, after a live location's "route" link was clicked
            purple_notify_error(nullptr, config::pluginName, _("The route cannot be shown."), nullptr);
        else
            purple_notify_uri(nullptr, url.c_str());
        return;
    }

    PurpleTdClient *client = PurpleTdClient::findConnected(accountName.c_str());
    if (!client) {
        // TRANSLATOR: Error dialog, secondary content. Argument is the account's name, its phone number.
        std::string reason = formatMessage(_("Account {} is not connected."), accountName);
        // TRANSLATOR: Error dialog, primary content, after a file's link in a conversation was clicked.
        purple_notify_error(nullptr, config::pluginName, _("Cannot open the file"), reason.c_str());
        return;
    }
    if (userPhoto)
        client->openUserPhoto(userId, photoId, PurpleTdClient::FileUse::Open, progress);
    else
        client->openMessageFile(chatId, messageId, variant, PurpleTdClient::FileUse::Open, progress);
}

// Pidgin's conversation window, GtkIMHtml, lets a program handle links of a scheme of its own.
// Looked up by name, as the plugin does not depend on GTK; front-ends without it get links to
// files instead. Their types come from gtkimhtml.h (pidgin-ui.h).
using LinkActivate     = gboolean (*)(PidginIMHtml *imhtml, PidginIMHtmlLink *link);
using LinkContextMenu  = gboolean (*)(PidginIMHtml *imhtml, PidginIMHtmlLink *link, PidginWidget *menu);
using RegisterProtocol = gboolean (*)(const char *name, LinkActivate activate, LinkContextMenu contextMenu);
using LinkGetUrl       = const char *(*)(PidginIMHtmlLink *link);
#ifndef NoPidgin
static_assert(std::is_same<RegisterProtocol, decltype(&gtk_imhtml_class_register_protocol)>::value,
              "gtk_imhtml_class_register_protocol() differs from what is called");
static_assert(std::is_same<LinkGetUrl, decltype(&gtk_imhtml_link_get_url)>::value,
              "gtk_imhtml_link_get_url() differs from what is called");
#endif
static RegisterProtocol g_registerProtocol;
static LinkGetUrl       g_linkGetUrl;

static gboolean messageLinkClicked(PidginIMHtml *imhtml, PidginIMHtmlLink *link)
{
    const char *url = g_linkGetUrl(link);
    if (url)
        tgprpl_open_message_link(url, startLinkProgress(imhtml, link));
    return TRUE;
}

// Scrolls the very tab the link is in, as the message it names is shown there, if anywhere
static gboolean jumpLinkClicked(PidginIMHtml *imhtml, PidginIMHtmlLink *link)
{
    const char *url = g_linkGetUrl(link);
    std::string accountName;
    ChatId      chatId;
    MessageId   messageId;
    // The note after an edited message, linking to its versions
    if (url && parseVersionsLink(url, accountName, chatId, messageId)) {
        PurpleTdClient *client = PurpleTdClient::findConnected(accountName.c_str());
        if (!client || !client->showMessageVersions(chatId, messageId))
            purple_debug_misc(config::pluginId, "No versions shown of message %" G_GINT64_FORMAT "\n",
                              messageId.value());
        return TRUE;
    }
    if (!url || !parseJumpLink(url, accountName, chatId, messageId)) {
        purple_debug_warning(config::pluginId, "Not a link to a message: %s\n", url ? url : "");
        return TRUE;
    }
    if (!scrollToMessage(imhtml, messageId))
        // TRANSLATOR: Information dialog, after a link to a message in a conversation was clicked. Primary content.
        purple_notify_info(nullptr, config::pluginName, _("The message is not shown"),
                           // TRANSLATOR: Information dialog, secondary content.
                           _("It is no longer in this conversation's window."));
    return TRUE;
}

// A link in a tab names the tab's chat, or that of a message quoted from another
static bool linksTabChat(PidginIMHtml *imhtml, const std::string &accountName, ChatId chatId)
{
    PurpleConversation *conv    = getTabConversation(imhtml);
    PurpleAccount      *account = conv ? purple_conversation_get_account(conv) : nullptr;
    PurpleTdClient     *client  = account ? getTdClient(account) : nullptr;
    return client && (accountName == purple_account_get_username(account)) && client->isConversationOf(conv, chatId);
}

// Called whenever the link to a message's file is right-clicked: its own item on top, then the
// message's, as on its picture, but for a second "Copy the file" of the same file
static gboolean messageLinkContextMenu(PidginIMHtml *imhtml, PidginIMHtmlLink *link, PidginWidget *linkMenu)
{
    const char *url = g_linkGetUrl(link);
    std::string accountName, variant;
    ChatId      chatId;
    MessageId   messageId;
    UserId      userId;
    int64_t     photoId = 0;
    MenuItem    item;
    item.label = _("Copy the file");
    if (url && parseUserPhotoLink(url, accountName, userId, photoId)) {
        item.action = [accountName, userId, photoId]() {
            PurpleTdClient *client = PurpleTdClient::findConnected(accountName.c_str());
            if (client)
                client->openUserPhoto(userId, photoId, PurpleTdClient::FileUse::Copy);
        };
        addLinkMenuItems(linkMenu, {item});
        return TRUE;
    }
    // A route is no file to copy
    if (!url || !parseMessageLink(url, accountName, chatId, messageId, variant) || (variant == ROUTE_VARIANT) ||
        (variant == GPX_VARIANT))
        return TRUE;
    item.action = [accountName, chatId, messageId, variant]() {
        PurpleTdClient *client = PurpleTdClient::findConnected(accountName.c_str());
        if (client)
            client->openMessageFile(chatId, messageId, variant, PurpleTdClient::FileUse::Copy);
    };
    addLinkMenuItems(linkMenu, {item});
    if (linksTabChat(imhtml, accountName, chatId))
        addLinkMessageMenu(imhtml, linkMenu, messageId, variant.empty());
    return TRUE;
}

// Called whenever the link to a message is right-clicked: the message's items, as its own menu has
// them, the link having none of its own
static gboolean jumpLinkContextMenu(PidginIMHtml *imhtml, PidginIMHtmlLink *link, PidginWidget *linkMenu)
{
    const char *url = g_linkGetUrl(link);
    std::string accountName;
    ChatId      chatId;
    MessageId   messageId;
    if (url && parseJumpLink(url, accountName, chatId, messageId) && linksTabChat(imhtml, accountName, chatId))
        addLinkMessageMenu(imhtml, linkMenu, messageId, false);
    return TRUE;
}

// A contact whose chat has reactions to our messages unread is marked in the buddy list
static bool buddyMarked(PurpleBuddy *buddy)
{
    PurpleAccount  *account  = purple_buddy_get_account(buddy);
    PurpleTdClient *tdClient = !isOurAccount(account) ? nullptr
                                                                                              : getTdClient(account);
    return tdClient && tdClient->hasUnreadReactions(buddy);
}

// Scrolled to the top of its tab, or that having no more than fits
static void topReached(PurpleConversation *conv, double filling)
{
    PurpleTdClient *tdClient = getTdClient(conv);
    if (tdClient)
        tdClient->showEarlierMessages(conv, filling);
}

// Scrolled to the end of a tab that stops short of its chat's newest message
static void bottomReached(PurpleConversation *conv)
{
    PurpleTdClient *tdClient = getTdClient(conv);
    if (tdClient)
        tdClient->showLaterMessages(conv);
}

// The buddy list's entry of a conversation, as Pidgin's Conversation > More menu finds it
static PurpleBlistNode *findConversationNode(PurpleAccount *account, PurpleConversationType type, const char *name)
{
    if (type == PURPLE_CONV_TYPE_CHAT) {
        PurpleChat *chat = purple_blist_find_chat(account, name);
        return chat ? PURPLE_BLIST_NODE(chat) : nullptr;
    }
    PurpleBuddy *buddy = purple_find_buddy(account, name);
    return buddy ? PURPLE_BLIST_NODE(buddy) : nullptr;
}

// The entry's menu as Pidgin's buddy list has it: this plugin's items, then what other plugins add,
// such as a group's sounds
static GList *getNodeMenu(PurpleBlistNode *node)
{
    GList *menu = tgprpl_blist_node_menu(node);
    purple_signal_emit(purple_blist_get_handle(), "blist-node-extended-menu", node, &menu);
    return menu;
}

// An item of the entry's menu picked from the tab's: the entry and its menu found anew, as either
// may be gone or changed by then, and the item by its labels
static void pickNodeMenuItem(const std::string &accountName, PurpleConversationType type, const std::string &name,
                             const std::vector<std::string> &labels)
{
    PurpleAccount   *account = purple_accounts_find(accountName.c_str(), config::pluginId);
    PurpleBlistNode *node    = account ? findConversationNode(account, type, name.c_str()) : nullptr;
    if (!node)
        return;
    GList            *menu  = getNodeMenu(node);
    GList            *level = menu;
    PurpleMenuAction *found = nullptr;
    for (const std::string &label: labels) {
        found = nullptr;
        for (GList *item = level; item && !found; item = item->next) {
            auto *action = static_cast<PurpleMenuAction *>(item->data);
            if (action && action->label && (label == action->label))
                found = action;
        }
        if (!found)
            break;
        level = found->children;
    }
    if (found && found->callback)
        reinterpret_cast<void (*)(PurpleBlistNode *, gpointer)>(found->callback)(node, found->data);
    g_list_free_full(menu, reinterpret_cast<GDestroyNotify>(purple_menu_action_free));
}

static void addNodeMenuItems(std::vector<MenuItem> &items, GList *menu, PurpleConversation *conv,
                             const std::vector<std::string> &labels)
{
    for (GList *entry = menu; entry; entry = entry->next) {
        auto *action = static_cast<PurpleMenuAction *>(entry->data);
        // Separators, and what the tab's own items have already
        if (!action || !action->label || std::any_of(items.begin(), items.end(), [action](const MenuItem &item) {
                return item.label == action->label;
            }))
            continue;
        MenuItem                 item;
        std::vector<std::string> path = labels;
        item.label = action->label;
        path.push_back(item.label);
        if (action->children)
            addNodeMenuItems(item.submenu, action->children, conv, path);
        else
            item.action = [accountName = std::string(purple_account_get_username(purple_conversation_get_account(conv))),
                           type = purple_conversation_get_type(conv), name = std::string(purple_conversation_get_name(conv)),
                           path]() {
                pickNodeMenuItem(accountName, type, name, path);
            };
        items.push_back(std::move(item));
    }
}

// The menu of the conversation's tab opened, in Pidgin: the tab's own items, such as going to the
// newest messages in a tab that stops short of them, then all of the buddy list's menu of its
// entry, as Conversation > More has it
static std::vector<MenuItem> tabMenuAsked(PurpleConversation *conv)
{
    PurpleTdClient       *tdClient = getTdClient(conv);
    std::vector<MenuItem> items    = tdClient ? tdClient->getTabMenu(conv) : std::vector<MenuItem>();
    PurpleBlistNode      *node     = findConversationNode(purple_conversation_get_account(conv),
                                                          purple_conversation_get_type(conv),
                                                          purple_conversation_get_name(conv));
    if (node) {
        GList *menu = getNodeMenu(node);
        addNodeMenuItems(items, menu, conv, {});
        g_list_free_full(menu, reinterpret_cast<GDestroyNotify>(purple_menu_action_free));
    }
    return items;
}

// A tab shown or no longer shown, in Pidgin
static void conversationShown(PurpleConversation *conv, bool shown)
{
    PurpleTdClient *tdClient = getTdClient(conv);
    if (!tdClient)
        return;
    tdClient->conversationShown(conv, shown);
    // Come into view as a tab opened anew would, at its first unread; one just opened is being
    // filled already
    if (shown && canRedrawConversation(conv) && !purple_conversation_get_data(conv, FILL_PENDING_KEY))
        tdClient->showFirstUnread(conv);
}

// The messages on screen in a tab shown, in Pidgin
static void messagesViewed(PurpleConversation *conv, const std::vector<MessageId> &messageIds)
{
    PurpleTdClient *tdClient = getTdClient(conv);
    if (tdClient)
        tdClient->messagesViewed(conv, messageIds);
}

// A reaction to a message, under the pointer
static bool reactionTipAsked(PurpleConversation *conv, MessageId messageId, const std::string &key, std::string &tip)
{
    PurpleTdClient *tdClient = getTdClient(conv);
    return tdClient && tdClient->getReactionTip(conv, messageId, key, tip);
}

// A reaction to a message clicked
static void reactionClicked(PurpleConversation *conv, MessageId messageId, const std::string &key)
{
    PurpleTdClient *tdClient = getTdClient(conv);
    if (tdClient)
        tdClient->reactionClicked(conv, messageId, key);
}

// Something done with a poll in a tab
static bool pollActionDone(PurpleConversation *conv, MessageId messageId, PollAction action,
                           const std::vector<int> &indices, const std::string &text)
{
    PurpleTdClient *tdClient = getTdClient(conv);
    if (tdClient && tdClient->pollAction(conv, messageId, action, indices, text))
        return true;
    purple_debug_misc(config::pluginId, "Poll %" G_GINT64_FORMAT " not changed: not connected\n", messageId.value());
    // In a window: libpurple writes nothing into a group's tab while its account is connecting again
    std::string accountName = purple_account_get_username(purple_conversation_get_account(conv));
    purple_notify_error(nullptr, config::pluginName, formatMessage(_("Account {} is not connected."), accountName).c_str(),
                        nullptr);
    return false;
}

// The menu of a tab's text, opened on a message
static bool messagePopupOpened(PurpleConversation *conv, MessageId messageId, const OpenMenuRef &menu)
{
    PurpleTdClient *tdClient = getTdClient(conv);
    return tdClient && tdClient->showMessagePopup(conv, messageId, menu);
}

// A file dragged out of a conversation, in Pidgin: a link's, or a message's own
static void fileDragged(PurpleConversation *conv, MessageId messageId, const std::string &link,
                        DraggedFileFound found)
{
    auto foundFile = [found](const std::string &path, bool) { found(path); };
    std::string accountName, variant;
    ChatId      chatId;
    if (!link.empty()) {
        PurpleTdClient *client = parseMessageLink(link.c_str(), accountName, chatId, messageId, variant)
                                 ? PurpleTdClient::findConnected(accountName.c_str()) : nullptr;
        if (client)
            client->dragMessageFile(chatId, messageId, variant, foundFile);
        else
            found(std::string());
        return;
    }
    PurpleTdClient *client = getTdClient(conv);
    if (client)
        client->dragConversationFile(conv, messageId, foundFile);
    else
        found(std::string());
}

static void registerMessageLinks()
{
    g_registerProtocol = reinterpret_cast<RegisterProtocol>(findFrontEndSymbol("gtk_imhtml_class_register_protocol"));
    g_linkGetUrl       = reinterpret_cast<LinkGetUrl>(findFrontEndSymbol("gtk_imhtml_link_get_url"));
    setMessageLinksEnabled(g_registerProtocol && g_linkGetUrl &&
                           g_registerProtocol(MESSAGE_LINK_SCHEME, messageLinkClicked, messageLinkContextMenu));
    purple_debug_info(config::pluginId, "Links to messages' files: %s\n",
                      messageLinksEnabled() ? MESSAGE_LINK_SCHEME : "file://");
    // Only where Pidgin's tab can be scrolled to the message
    setJumpLinksEnabled(messageLinksEnabled() && pidginUiFound() &&
                        g_registerProtocol(JUMP_LINK_SCHEME, jumpLinkClicked, jumpLinkContextMenu));
    // Not where messages go on to other clients, markup and all
    setLogMarkersEnabled(!canDisableReadReceipts());
    setMessagePopupHandler(messagePopupOpened);
    // Only where links to messages' files work
    if (messageLinksEnabled())
        setDraggedFileHandler(fileDragged);
    setPastedHandler(pasted);
    setPlaceholderHandler(placeholderClicked);
    setBuddyMarkHandler(buddyMarked, UNREAD_REACTIONS_MARK);
    setTopReachedHandler(topReached);
    setBottomReachedHandler(bottomReached);
    setTabMenuHandler(tabMenuAsked);
    setReactionTipHandler(reactionTipAsked);
    setReactionClickHandler(reactionClicked);
    setPollActionHandler(pollActionDone);
    setShownHandler(conversationShown);
    setViewedHandler(messagesViewed);
}

static void unregisterMessageLinks()
{
    // Registering a scheme without a handler removes it
    if (jumpLinksEnabled())
        g_registerProtocol(JUMP_LINK_SCHEME, nullptr, nullptr);
    if (messageLinksEnabled())
        g_registerProtocol(MESSAGE_LINK_SCHEME, nullptr, nullptr);
    setJumpLinksEnabled(false);
    setMessageLinksEnabled(false);
    setLogMarkersEnabled(false);
    setMessagePopupHandler(nullptr);
    setDraggedFileHandler(nullptr);
    setPastedHandler(nullptr);
    setPlaceholderHandler(nullptr);
    setBuddyMarkHandler(nullptr, nullptr);
    setTopReachedHandler(nullptr);
    setBottomReachedHandler(nullptr);
    setTabMenuHandler(nullptr);
    setReactionTipHandler(nullptr);
    setReactionClickHandler(nullptr);
    setShownHandler(nullptr);
    setViewedHandler(nullptr);
}

// As Pidgin quits, its chats are told the account has signed off, which is no news once they are
// shown again: not logged. Our windows close while what they show is still there.
static void quitting(void *)
{
    pidginUiQuitting();
    // What still waits to be logged is, while it can be
    logUnloggedRoutes(nullptr);
    for (GList *item = purple_get_chats(); item; item = item->next) {
        PurpleConversation *conv = static_cast<PurpleConversation *>(item->data);
        if (isOurConversation(conv))
            purple_conversation_set_logging(conv, FALSE);
    }
}

// The tabs kept of accounts deleted have stand-ins for them: Pidgin takes a tab's account for there,
// as for its menu of blocking, every time it is shown. Never added to libpurple's list of accounts,
// they are not listed nor connected; each is let go once its last tab is closed, or else left as
// Pidgin quits, its accounts' signals gone by then.
static std::vector<PurpleAccount *> g_standIns;
static guint                        g_standInsSource       = 0;
static bool                         g_deletingConvHooked   = false;
static guint                        g_accountRemovedSource = 0;

static bool isInUse(PurpleAccount *account)
{
    for (GList *item = purple_get_conversations(); item; item = item->next)
        if (purple_conversation_get_account(static_cast<PurpleConversation *>(item->data)) == account)
            return true;
    return false;
}

static gboolean freeStandIns(gpointer)
{
    g_standInsSource = 0;
    for (auto it = g_standIns.begin(); it != g_standIns.end();)
        if (!isInUse(*it)) {
            purple_account_destroy(*it);
            it = g_standIns.erase(it);
        } else
            ++it;
    return G_SOURCE_REMOVE;
}

// The tab still has its account as it is closed: the stand-in goes once it is gone
static void conversationDeleting(PurpleConversation *conv, void *)
{
    if (!g_standInsSource && (std::find(g_standIns.begin(), g_standIns.end(),
                                        purple_conversation_get_account(conv)) != g_standIns.end()))
        g_standInsSource = g_idle_add(freeStandIns, nullptr);
}

// An account deleted, libpurple closes its tabs next, and frees it after. They stay open, as their
// logs are kept: told so while it is still there to log it, then let go of the log, which points
// at the account, and given a stand-in for it, which libpurple's loop closing them does not find.
static void accountRemoved(PurpleAccount *account, void *)
{
    if (!isOurAccount(account))
        return;
    std::vector<PurpleConversation *> ours;
    for (GList *item = purple_get_conversations(); item; item = item->next)
        if (purple_conversation_get_account(static_cast<PurpleConversation *>(item->data)) == account)
            ours.push_back(static_cast<PurpleConversation *>(item->data));
    for (PurpleConversation *conv: ours) {
        // TRANSLATOR: In-chat notification, in each conversation still open of an account being deleted.
        purple_conversation_write(conv, nullptr, _("The account was deleted. The conversation's logs are kept."),
                                  PURPLE_MESSAGE_SYSTEM, time(nullptr));
        purple_conversation_set_logging(conv, FALSE);
        purple_conversation_close_logs(conv);
    }
    // Asked while it is still there, its logs' folder named by it; the logs written to last, the
    // notices above among them
    offerToDeleteAccountData(account,
                             PurpleTdClient::getBaseDatabasePath() + G_DIR_SEPARATOR_S +
                                 purple_account_get_username(account),
                             g_plugin);
    if (ours.empty())
        return;
    PurpleAccount *standIn = purple_account_new(purple_account_get_username(account),
                                                purple_account_get_protocol_id(account));
    purple_account_set_alias(standIn, purple_account_get_alias(account));
    g_standIns.push_back(standIn);
    for (PurpleConversation *conv: ours)
        purple_conversation_set_account(conv, standIn);
    if (!g_deletingConvHooked && g_plugin)
        g_deletingConvHooked = purple_signal_connect(purple_conversations_get_handle(), "deleting-conversation",
                                                     g_plugin, PURPLE_CALLBACK(conversationDeleting), nullptr) != 0;
}

// The accounts' signals are registered only after protocols are loaded, as Pidgin starts: connected
// once it is running
static gboolean hookAccountRemovedLater(gpointer)
{
    g_accountRemovedSource = 0;
    if (g_plugin)
        purple_signal_connect(purple_accounts_get_handle(), "account-removed", g_plugin,
                              PURPLE_CALLBACK(accountRemoved), nullptr);
    return G_SOURCE_REMOVE;
}

// The first of our accounts connected, if any
static PurpleTdClient *findAnyConnected()
{
    for (GList *item = purple_connections_get_all(); item; item = item->next) {
        PurpleConnection *gc      = static_cast<PurpleConnection *>(item->data);
        PurpleAccount    *account = purple_connection_get_account(gc);
        if (isOurAccount(account) && PURPLE_CONNECTION_IS_CONNECTED(gc))
            return getTdClient(gc);
    }
    return nullptr;
}

// A tg: link handed to libpurple, as over D-Bus by a web browser's handler for them, which
// libpurple has split into its command and parameters, the names of these in lower case and their
// values as they came. It is put together again for TDLib, which knows every kind of Telegram link;
// an "account" parameter, which Telegram's links do not have, names the account to follow it.
static gboolean uriHandler(const char *proto, const char *cmd, GHashTable *params, void *)
{
    if (!proto || g_ascii_strcasecmp(proto, "tg") || !cmd)
        return FALSE;
    std::vector<std::string> pairs;
    std::string              accountName;
    if (params) {
        GHashTableIter iter;
        gpointer       key, value;
        g_hash_table_iter_init(&iter, params);
        while (g_hash_table_iter_next(&iter, &key, &value)) {
            const char *name = static_cast<const char *>(key);
            if (!strcmp(name, "account")) {
                char *unescaped = value ? g_uri_unescape_string(static_cast<const char *>(value), nullptr) : nullptr;
                accountName = unescaped ? unescaped : "";
                g_free(unescaped);
            } else
                pairs.push_back(value ? std::string(name) + '=' + static_cast<const char *>(value) : name);
        }
    }
    // In some order, the table having lost theirs
    std::sort(pairs.begin(), pairs.end());
    std::string link = std::string(proto) + ':' + cmd;
    for (size_t i = 0; i < pairs.size(); i++)
        link += (i ? '&' : '?') + pairs[i];

    PurpleTdClient *client = accountName.empty() ? findAnyConnected()
                                                 : PurpleTdClient::findConnected(accountName.c_str());
    if (client)
        client->openLink(link);
    else
        // TRANSLATOR: Error dialog, title, after a Telegram link was handed to Pidgin, as by a web browser.
        purple_notify_error(nullptr, _("Cannot follow the link"), link.c_str(),
                            accountName.empty() ? _("No Telegram account is connected.")
                                                // TRANSLATOR: Error dialog, secondary content. Argument is the account's name.
                                                : formatMessage(_("The Telegram account {} is not connected."),
                                                                accountName).c_str());
    return TRUE;
}

bool tgprpl_chat_muted(PurpleAccount *account, const char *chatName)
{
    PurpleTdClient *tdClient = getTdClient(account);
    ChatId          chatId   = getTdlibChatId(chatName);
    return tdClient && chatId.valid() && tdClient->isChatMuted(chatId);
}

static gboolean tgprpl_unload (PurplePlugin *)
{
    unregisterMessageLinks();
    forgetImageFiles();
    PurpleTdClient::forgetEnteringChats();
    // Disconnected with the plugin
    g_chatJoinedHooked     = false;
    g_deletingConvHooked   = false;
    g_plugin               = nullptr;
    for (guint *source: {&g_accountRemovedSource, &g_standInsSource})
        if (*source) {
            g_source_remove(*source);
            *source = 0;
        }
    pidginMemberMenuUnload();
    pidginTrayUnload();
    pidginPollWindowUnload();
    pidginLinkProgressUnload();
    stopLiveRoutes();
    pidginUiUnload();
    AccountThread::finishAll();
    return TRUE;
}

static gboolean tgprpl_load (PurplePlugin *plugin)
{
    if (!checkTdlibVersion())
        return FALSE;
    pidginUiLoad(plugin);
    pidginTrayLoad(plugin, tgprpl_chat_muted);
    pidginMemberMenuLoad(plugin);
    pidginPollLoad();
    pidginLinkProgressLoad();
    pidginPollWindowLoad();
    registerMessageLinks();
    hookImageFiles(plugin);
    // Disconnected as the plugin is unloaded
    purple_signal_connect(purple_get_core(), "quitting", plugin, PURPLE_CALLBACK(quitting), nullptr);
    purple_signal_connect(purple_get_core(), "uri-handler", plugin, PURPLE_CALLBACK(uriHandler), nullptr);
    g_plugin               = plugin;
    g_chatJoinedHooked     = false;
    g_deletingConvHooked   = false;
    g_accountRemovedSource = g_idle_add(hookAccountRemovedLater, nullptr);

    purple_cmd_register("kick", "s", PURPLE_CMD_P_PLUGIN,
                        (PurpleCmdFlag)(PURPLE_CMD_FLAG_CHAT | PURPLE_CMD_FLAG_PRPL_ONLY),
                        config::pluginId, tgprpl_cmd_kick,
                        // TRANSLATOR: Command description, the initial "kick <user>" must remain verbatim!
                        _("kick <user>: Kick a user from the room using name or internal id"), nullptr);

    // Rest of the line, if any: /mute alone lists who is muted
    auto muteFlags = static_cast<PurpleCmdFlag>(PURPLE_CMD_FLAG_CHAT | PURPLE_CMD_FLAG_IM | PURPLE_CMD_FLAG_PRPL_ONLY |
                                                PURPLE_CMD_FLAG_ALLOW_WRONG_ARGS);
    purple_cmd_register("mute", "s", PURPLE_CMD_P_PLUGIN, muteFlags, config::pluginId, muteCommand,
                        // TRANSLATOR: Command description; "mute [mentions] [member] [here]" must remain verbatim!
                        _("mute [mentions] [member] [here]: Silence a group member's messages, or their mentions of you, everywhere or only in this group; alone, list who is muted here"),
                        nullptr);
    purple_cmd_register("unmute", "s", PURPLE_CMD_P_PLUGIN, muteFlags, config::pluginId, unmuteCommand,
                        // TRANSLATOR: Command description; "unmute [mentions] member [here]" must remain verbatim!
                        _("unmute [mentions] member [here]: Undo /mute"), nullptr);

    purple_cmd_register("hangup", "", PURPLE_CMD_P_PLUGIN,
                        (PurpleCmdFlag)(PURPLE_CMD_FLAG_IM | PURPLE_CMD_FLAG_PRPL_ONLY),
                        config::pluginId, hangupCommand,
                        // TRANSLATOR: Command description, the initial "hangup" must remain verbatim!
                        _("hangup: Terminate any active call (with any user)"), nullptr);

    purple_cmd_register("cancel", "", PURPLE_CMD_P_PLUGIN,
                        (PurpleCmdFlag)(PURPLE_CMD_FLAG_IM | PURPLE_CMD_FLAG_CHAT | PURPLE_CMD_FLAG_PRPL_ONLY),
                        config::pluginId, cancelEditCommand,
                        // TRANSLATOR: Command description, the initial "cancel" must remain verbatim!
                        _("cancel: Leave the message being edited as it was"), nullptr);

    purple_cmd_register("paste", "", PURPLE_CMD_P_PLUGIN,
                        (PurpleCmdFlag)(PURPLE_CMD_FLAG_IM | PURPLE_CMD_FLAG_CHAT | PURPLE_CMD_FLAG_PRPL_ONLY),
                        config::pluginId, pasteCommand,
                        // TRANSLATOR: Command description, the initial "paste" must remain verbatim!
                        _("paste: Attach the files copied to the clipboard, or its picture, to the message being written"), nullptr);

    return TRUE;
}

static void addChoice(GList *&choices, const char *description, const char *value)
{
    PurpleKeyValuePair *kvp = g_new0(PurpleKeyValuePair, 1);
    kvp->key = g_strdup(description);
    kvp->value = g_strdup(value);
    choices = g_list_append(choices, kvp);
}

static PurplePluginInfo *getPluginInfo();

static gboolean tdlibFatalErrorHandler(void *data)
{
    char *message = static_cast<char *>(data);
    const char *dbMessage =
        // TRANSLATOR: Tdlib crash dialog, secondary content. Argument is a filesystem path. Please keep the space after it!
        _("The error may be caused by corrupt account data. "
          "If this is the case, it could be fixed by removing account data under {} . "
          "You will be required to log in into the account again.");

    // tdlib messages are untranslated, so can as well leave "tdlib error" untranslated as well
    std::string details = formatMessage("tdlib error: {}", std::string(message));
    details += '\n';
    details += formatMessage(dbMessage, PurpleTdClient::getBaseDatabasePath());

    // TRANSLATOR: Tdlib crash dialog, title
    purple_notify_error(getPluginInfo(), _("Fatal error encountered in telegram plugin"),
                        details.c_str(), nullptr);

    free(message);
    return FALSE; // this idle handler will not be called again
}

static void tdlibFatalErrorCallback(const char *message)
{
    g_idle_add(tdlibFatalErrorHandler, strdup(message));
    // The error must have come either from the poll thread or from one of the threads created by tdlib.
    // So, hang the thread to avoid crash. All other accounts will be unaffected until an attempt to
    // disconnect this account is made, because then TdTransceiver destructor will wait forever for
    // poll thread to terminate, and everything will hang.
    // However, it's still possible to disable auto-login on the problematic account using
    // purple_account_set_enabled (Account -> Disable in pidgin, etc.), because it will first disable
    // auto-login, and only then disconnect the account and hang.
    while (true) sleep(1000);
}

struct TdlibLogMessage {
    int         level;
    std::string text;
};

// TDLib's threads can log faster than the main loop goes idle, so the messages wait in a queue of
// bounded length, which one idle source at a time empties
enum { TDLIB_LOG_QUEUE_LENGTH = 1000 };
static std::mutex                  g_tdlibLogMutex;
static std::deque<TdlibLogMessage> g_tdlibLogQueue;
static unsigned                    g_tdlibLogDropped   = 0;
static bool                        g_tdlibLogScheduled = false;

static void showTdlibLogMessage(const TdlibLogMessage &message)
{
    // The text ends with a newline already
    if (message.level <= 1)
        purple_debug_error("tdlib", "%s", message.text.c_str());
    else if (message.level == 2)
        purple_debug_warning("tdlib", "%s", message.text.c_str());
    else if (message.level == 3)
        purple_debug_info("tdlib", "%s", message.text.c_str());
    else
        purple_debug_misc("tdlib", "%s", message.text.c_str());
}

static gboolean tdlibLogHandler(void *)
{
    std::deque<TdlibLogMessage> messages;
    unsigned                    dropped;
    {
        std::lock_guard<std::mutex> lock(g_tdlibLogMutex);
        messages.swap(g_tdlibLogQueue);
        dropped             = g_tdlibLogDropped;
        g_tdlibLogDropped   = 0;
        g_tdlibLogScheduled = false;
    }
    for (const TdlibLogMessage &message: messages)
        showTdlibLogMessage(message);
    if (dropped)
        purple_debug_warning(config::pluginId, "%u TDLib log messages dropped\n", dropped);
    return FALSE; // this idle handler will not be called again
}

static void tdlibLogCallback(int level, const char *message)
{
    if (level == 0) {
        tdlibFatalErrorCallback(message);
        return;
    }

    // Called on TDLib's threads, while libpurple's debug output, Pidgin's debug window included,
    // belongs to the main one
    std::lock_guard<std::mutex> lock(g_tdlibLogMutex);
    if (g_tdlibLogQueue.size() >= TDLIB_LOG_QUEUE_LENGTH)
        g_tdlibLogDropped++;
    else
        g_tdlibLogQueue.push_back(TdlibLogMessage{level, message});
    if (!g_tdlibLogScheduled) {
        g_tdlibLogScheduled = true;
        g_idle_add(tdlibLogHandler, nullptr);
    }
}

// In the account's settings, after those added before
static void addOption(PurpleAccountOption *option)
{
    prpl_info.protocol_options = g_list_append(prpl_info.protocol_options, option);
}

static void tgprpl_init (PurplePlugin *)
{
#ifndef NoTranslations
#ifndef _WIN32
    // libintl's default directory is ours only when we happen to share its prefix. On Windows
    // the installer puts the catalogues among Pidgin's own instead, wherever that lives.
    bindtextdomain(GETTEXT_PACKAGE, LOCALE_DIR);
#endif
    // Pidgin wants UTF-8, and gettext would otherwise convert to the encoding of the locale
    bind_textdomain_codeset(GETTEXT_PACKAGE, "UTF-8");
#endif

    if (purple_debug_is_verbose())
        // Log everything
        PurpleTdClient::setLogLevel(1024);
    else if (purple_debug_is_enabled())
        // Log up to info
        PurpleTdClient::setLogLevel(3);
    else
        // Log up to fatal errors and errors
        PurpleTdClient::setLogLevel(1);
    PurpleTdClient::setTdlibLogCallback(tdlibLogCallback);

#ifndef NoLottie
    rlottie::configureModelCacheSize(0);
#endif

    GList *choices = nullptr;
    if (!strcmp(AccountOptions::DownloadBehaviourDefault(), AccountOptions::DownloadBehaviourHyperlink)) {
        // TRANSLATOR: Account settings, value for file downloads (hyperlink link file:///tmp/asdf)
        addChoice(choices, _("Inline (hyperlinks in chat)"), AccountOptions::DownloadBehaviourHyperlink);
        // TRANSLATOR: Account settings, value for file downloads (file transfer dialog)
        addChoice(choices, _("Standard file transfers"), AccountOptions::DownloadBehaviourStandard);
    } else {
        addChoice(choices, _("Standard file transfers"), AccountOptions::DownloadBehaviourStandard);
        addChoice(choices, _("Inline (hyperlinks in chat)"), AccountOptions::DownloadBehaviourHyperlink);
    }
    
    // TRANSLATOR: Account settings, key (choice)
    PurpleAccountOption *opt = purple_account_option_list_new (_("File downloads"),
                                                               AccountOptions::DownloadBehaviour, choices);
    addOption(opt);

    // TRANSLATOR: Account settings, key (boolean)
    opt = purple_account_option_bool_new(_("Download media automatically (each conversation can override this)"),
                                         AccountOptions::DownloadMedia, AccountOptions::DownloadMediaDefault);
    addOption(opt);

    // TRANSLATOR: Account settings, key (boolean)
    opt = purple_account_option_bool_new(_("Keep pictures in the log too, copied beside it (each conversation can override this)"),
                                         AccountOptions::LogMedia, AccountOptions::LogMediaDefault);
    addOption(opt);

    // TRANSLATOR: Account settings, key (choice)
    opt = purple_account_option_string_new (_("Inline auto-download size limit, MB (0 for unlimited)"),
                                            AccountOptions::AutoDownloadLimit,
                                            AccountOptions::AutoDownloadLimitDefault);
    addOption(opt);

    // Telegram may have a video in several sizes, of which one can be downloaded beforehand, to be
    // played as soon as clicked; the default first
    choices = nullptr;
    // TRANSLATOR: Account settings, value for "Prefetch videos"; "the auto-download limit" is the option "Inline auto-download size limit".
    addChoice(choices, _("Highest resolution within the auto-download limit (if one is set)"),
              AccountOptions::PrefetchVideosLargestWithinLimit);
    // TRANSLATOR: Account settings, value for "Prefetch videos": the highest resolution, or nothing if that is above the auto-download limit.
    addChoice(choices, _("Highest resolution only"), AccountOptions::PrefetchVideosLargest);
    // TRANSLATOR: Account settings, value for "Prefetch videos"
    addChoice(choices, _("Smallest file"), AccountOptions::PrefetchVideosSmallest);
    // TRANSLATOR: Account settings, value for "Prefetch videos"
    addChoice(choices, _("Don't prefetch"), AccountOptions::PrefetchVideosNone);
    // TRANSLATOR: Account settings, key (choice). Videos are downloaded beforehand, so that they play as soon as clicked.
    opt = purple_account_option_list_new(_("Prefetch videos"), AccountOptions::PrefetchVideos, choices);
    addOption(opt);

    // TRANSLATOR: Account settings, check box label
    opt = purple_account_option_bool_new(_("Do not clean up inline downloads"),
                                         AccountOptions::KeepInlineDownloads,
                                         AccountOptions::KeepInlineDownloadsDefault);
    addOption(opt);

    static_assert(AccountOptions::BigDownloadHandlingDefault == AccountOptions::BigDownloadHandlingAsk,
                  "default choice must be first");
    choices = nullptr;
    // TRANSLATOR: Account settings, value for large file downloads
    addChoice(choices, _("Ask"), AccountOptions::BigDownloadHandlingAsk);
    // TRANSLATOR: Account settings, value for large file downloads
    addChoice(choices, _("Discard"), AccountOptions::BigDownloadHandlingDiscard);

    // TRANSLATOR: Account settings, key (choice)
    opt = purple_account_option_list_new (_("Bigger inline file downloads"), AccountOptions::BigDownloadHandling, choices);
    addOption(opt);

    // TRANSLATOR: Account settings, key (boolean). The password is the one of the account's settings, not Telegram's two-step verification password.
    opt = purple_account_option_bool_new(_("Encrypt the local database with the password (takes effect at reconnect)"),
                                         AccountOptions::EncryptDatabase, AccountOptions::EncryptDatabaseDefault);
    addOption(opt);

    // TRANSLATOR: Account settings, key (boolean)
    opt = purple_account_option_bool_new (_("Enable secret chats (takes effect at reconnect)"),
                                          AccountOptions::EnableSecretChats,
                                          AccountOptions::EnableSecretChatsDefault);
    addOption(opt);

#ifndef NoLottie
    // TRANSLATOR: Account settings, key (boolean)
    opt = purple_account_option_bool_new(_("Show animated stickers"), AccountOptions::AnimatedStickers,
                                         AccountOptions::AnimatedStickersDefault);
    addOption(opt);
#endif

    // TRANSLATOR: Account settings, key (boolean)
    opt = purple_account_option_bool_new(_("Show self-destructing messages anyway"), AccountOptions::ShowSelfDestruct,
                                         AccountOptions::ShowSelfDestructDefault);
    addOption(opt);

    // TRANSLATOR: Account settings, key (boolean)
    opt = purple_account_option_bool_new(_("Strike out deleted messages in Pidgin, rather than remove them"),
                                         AccountOptions::StrikeOutDeleted, AccountOptions::StrikeOutDeletedDefault);
    addOption(opt);

    // TRANSLATOR: Account settings, key (boolean). Their text is overwritten with blanks in Pidgin's log once Telegram says they are deleted.
    opt = purple_account_option_bool_new(_("Wipe my deleted messages from the log"),
                                         AccountOptions::WipeOwnDeleted, AccountOptions::WipeOwnDeletedDefault);
    addOption(opt);

    // TRANSLATOR: Account settings, key (boolean), and contact and conversation menu item, picked to turn it on. Follows "Wipe my deleted messages from the log": off, only those deleted in Pidgin are, not those deleted on the phone, say.
    opt = purple_account_option_bool_new(_("Wipe mine also when deleted on another device"),
                                         AccountOptions::WipeDeletedElsewhere, AccountOptions::WipeDeletedElsewhereDefault);
    addOption(opt);

    // TRANSLATOR: Account settings, key (boolean). Their text is overwritten with blanks in Pidgin's log once Telegram says they are deleted.
    opt = purple_account_option_bool_new(_("Wipe others' deleted messages from the log"),
                                         AccountOptions::WipeOthersDeleted, AccountOptions::WipeOthersDeletedDefault);
    addOption(opt);

    // TRANSLATOR: Account settings, key (boolean). Of a conversation's tab as it is opened, in Pidgin: on, it answers while the messages come; off, it stands still till all are there, but they are fewer.
    opt = purple_account_option_bool_new(_("Fill a tab a few messages at a time, up to 200, not up to 60 at once (each conversation can override this)"),
                                         AccountOptions::FillInPortions, AccountOptions::FillInPortionsDefault);
    addOption(opt);

    // TRANSLATOR: Account settings, key (boolean)
    opt = purple_account_option_bool_new(_("Show messages from channels and groups you have not joined"),
                                         AccountOptions::ShowUnjoinedChats,
                                         AccountOptions::ShowUnjoinedChatsDefault);
    addOption(opt);

    // TRANSLATOR: Account settings, key (boolean). Of a file sent by file transfer ("Send File..."): told by its content, as a pasted one is; otherwise it goes as a file.
    opt = purple_account_option_bool_new(_("Send a file as a picture, video or voice message when it is one"),
                                         AccountOptions::SendFilesByContent,
                                         AccountOptions::SendFilesByContentDefault);
    addOption(opt);

    // TRANSLATOR: Account settings, key (boolean). Custom emoji are pictures of their own, each standing for an ordinary emoji.
    opt = purple_account_option_bool_new(_("Show custom emoji in reactions as ordinary emoji"),
                                         AccountOptions::FoldCustomEmoji,
                                         AccountOptions::FoldCustomEmojiDefault);
    addOption(opt);

    if (canDisableReadReceipts()) {
        // TRANSLATOR: Account settings, key (boolean)
        opt = purple_account_option_bool_new (_("Send read receipts"),
                                              AccountOptions::ReadReceipts,
                                              AccountOptions::ReadReceiptsDefault);
        addOption(opt);
    }
}

static void setTwoFactorAuth(RequestData *data, PurpleRequestFields* fields);

static void requestTwoFactorAuth(PurpleConnection *gc, const char *primaryText, const char *email)
{
    PurpleRequestFields     *fields  = purple_request_fields_new();
    PurpleRequestFieldGroup *group   = purple_request_field_group_new(nullptr);

    // TRANSLATOR: 2FA settings, key
    addStringField(group, "oldpw", _("Current password"), nullptr, true);
    // TRANSLATOR: 2FA settings, key
    addStringField(group, "pw1", _("New password"), nullptr, true);
    // TRANSLATOR: 2FA settings, key
    addStringField(group, "pw2", _("Repeat password"), nullptr, true);
    // TRANSLATOR: 2FA settings, key
    addStringField(group, "hint", _("Password hint"));
    // TRANSLATOR: 2FA settings, key
    addStringField(group, "email", _("Recovery e-mail"), email);

    purple_request_fields_add_group (fields, group);

    RequestData *data = new RequestData(purple_connection_get_account(gc));
    // TRANSLATOR: 2FA settings, title
    purple_request_fields (gc, _("Two-factor authentication"), primaryText, nullptr, fields,
                           // TRANSLATOR: 2FA settings, alternative is "_Cancel". The underscore marks accelerator keys, they must be different!
                           _("_OK"), G_CALLBACK(setTwoFactorAuth),
                           // TRANSLATOR: 2FA settings, alternative is "_OK". The underscore marks accelerator keys, they must be different!
                           _("_Cancel"), G_CALLBACK(cancelRequest),
                           purple_connection_get_account(gc), nullptr, nullptr, data);
}

static int reRequestTwoFactorAuth(gpointer user_data)
{
    std::unique_ptr<RequestData> request(static_cast<RequestData *>(user_data));
    requestTwoFactorAuth(purple_account_get_connection(request->account),
                        // TRANSLATOR: 2FA settings, primary content (after mistype)
                        _("Please enter same password twice"), request->stringData.c_str());
    return FALSE; // this idle handler will not be called again
}

static void setTwoFactorAuth(RequestData *data, PurpleRequestFields* fields)
{
    std::unique_ptr<RequestData> request(data);
    PurpleTdClient *tdClient = getTdClient(request->account);

    if (tdClient) {
        const char *oldPass   = purple_request_fields_get_string(fields, "oldpw");
        const char *password1 = purple_request_fields_get_string(fields, "pw1");
        const char *password2 = purple_request_fields_get_string(fields, "pw2");
        const char *hint      = purple_request_fields_get_string(fields, "hint");
        const char *email     = purple_request_fields_get_string(fields, "email");

        if ((password1 != password2) && (!password1 || !password2 || strcmp(password1, password2))) {
            // Calling purple_request_fields synchronously causes glitch in pidgin
            RequestData *newRequest = new RequestData(request->account);
            if (email)
                newRequest->stringData = email;
            g_idle_add(reRequestTwoFactorAuth, newRequest);
        } else
            tdClient->setTwoFactorAuth(oldPass, password1, hint, email);
    }
}

static void configureTwoFactorAuth(PurplePluginAction *action)
{
    PurpleConnection *gc = static_cast<PurpleConnection *>(action->context);
    // TRANSLATOR: 2FA settings, primary content
    requestTwoFactorAuth(gc, _("Enter new password and recovery e-mail address"), nullptr);
}

static void requestDatabasePassword(PurpleConnection *gc, const char *primary);

static int reRequestDatabasePassword(gpointer user_data)
{
    std::unique_ptr<RequestData> request(static_cast<RequestData *>(user_data));
    PurpleConnection *gc = purple_account_get_connection(request->account);
    if (gc)
        // TRANSLATOR: Database password dialog, primary content (after mistype)
        requestDatabasePassword(gc, _("Please enter same password twice"));
    return FALSE;
}

static void setDatabasePassword(RequestData *data, PurpleRequestFields *fields)
{
    std::unique_ptr<RequestData> request(data);
    PurpleTdClient *tdClient  = getTdClient(request->account);
    const char     *password1 = purple_request_fields_get_string(fields, "pw1");
    const char     *password2 = purple_request_fields_get_string(fields, "pw2");
    if (!tdClient)
        return;
    if (!password1 || !*password1 || !password2 || strcmp(password1, password2))
        // Calling purple_request_fields synchronously causes glitch in pidgin
        g_idle_add(reRequestDatabasePassword, new RequestData(request->account));
    else
        tdClient->changeDatabasePassword(password1);
}

static void requestDatabasePassword(PurpleConnection *gc, const char *primary)
{
    PurpleRequestFields     *fields = purple_request_fields_new();
    PurpleRequestFieldGroup *group  = purple_request_field_group_new(nullptr);
    // TRANSLATOR: Database password dialog, key
    addStringField(group, "pw1", _("New password"), nullptr, true);
    // TRANSLATOR: Database password dialog, key
    addStringField(group, "pw2", _("Confirm password"), nullptr, true);
    purple_request_fields_add_group(fields, group);

    RequestData    *data      = new RequestData(purple_connection_get_account(gc));
    PurpleTdClient *tdClient  = getTdClient(purple_connection_get_account(gc));
    // TRANSLATOR: Database password dialog, secondary content
    std::string     secondary = _("The local database is encrypted with the new password, which becomes the account's.");
    if (tdClient)
        secondary += "\n\n" + tdClient->getDatabaseRewriteWarning();
    // TRANSLATOR: Database password dialog, title
    purple_request_fields(gc, _("Database password"), primary, secondary.c_str(), fields,
                          // TRANSLATOR: Database password dialog, alternative is "_Cancel". The underscore marks accelerator keys, they must be different!
                          _("_OK"), G_CALLBACK(setDatabasePassword),
                          // TRANSLATOR: Database password dialog, alternative is "_OK". The underscore marks accelerator keys, they must be different!
                          _("_Cancel"), G_CALLBACK(cancelRequest),
                          purple_connection_get_account(gc), nullptr, nullptr, data);
}

static void changeDatabasePassword(PurplePluginAction *action)
{
    // TRANSLATOR: Database password dialog, primary content
    requestDatabasePassword(static_cast<PurpleConnection *>(action->context), _("Change the local database's password"));
}

static void openDownloadsFolder(PurplePluginAction *action)
{
    PurpleTdClient *tdClient = getTdClient(purple_connection_get_account(static_cast<PurpleConnection *>(action->context)));
    if (tdClient)
        tdClient->openDownloadsFolder();
}

static GList *tgprpl_actions (PurplePlugin *, gpointer)
{
    GList *actionsList = nullptr;
    PurplePluginAction *action;

    // TRANSLATOR: 2FA settings, title
    action = purple_plugin_action_new(_("Configure two-factor authentication..."),
                                      configureTwoFactorAuth);
    actionsList = g_list_append(actionsList, action);
    // TRANSLATOR: Account action, opening the dialog of the database's password
    action = purple_plugin_action_new(_("Change the database password..."), changeDatabasePassword);
    actionsList = g_list_append(actionsList, action);
    // TRANSLATOR: Account action, opening the folder where Telegram's files are downloaded to, in the desktop's file manager
    action = purple_plugin_action_new(_("Open the folder of downloaded files"), openDownloadsFolder);
    actionsList = g_list_append(actionsList, action);

    return actionsList;
}

static PurplePluginInfo plugin_info = {
    .magic             = PURPLE_PLUGIN_MAGIC,
    .major_version     = PURPLE_MAJOR_VERSION,
    .minor_version     = PURPLE_MINOR_VERSION,
    .type              = PURPLE_PLUGIN_PROTOCOL,
    .ui_requirement    = nullptr,
    .flags             = 0,
    .dependencies      = nullptr,
    .priority          = PURPLE_PRIORITY_DEFAULT,
    .id                = config::pluginId,
    .name              = config::pluginName,
    .version           = config::versionString,
    .summary           = config::pluginSummary,
    .description       = _(config::pluginDesc),
    .author            = config::pluginAuthor,
    .homepage          = config::projectUrl,
    .load              = tgprpl_load,
    .unload            = tgprpl_unload,
    .destroy           = nullptr,
    .ui_info           = nullptr,
    .extra_info        = &prpl_info,
    .prefs_info        = nullptr,
    .actions           = tgprpl_actions,
    ._purple_reserved1 = nullptr,
    ._purple_reserved2 = nullptr,
    ._purple_reserved3 = nullptr,
    ._purple_reserved4 = nullptr,
};

extern "C" {
    PURPLE_INIT_PLUGIN (telegram_tdlib, tgprpl_init, plugin_info)
}

static PurplePluginInfo *getPluginInfo()
{
    return &plugin_info;
}
