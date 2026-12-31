#include "td-client.h"
#include "invitee-chooser.h"
#include "user-info.h"
#include "custom-emoji.h"
#include "purple-info.h"
#include "config.h"
#include "format.h"
#include "receiving.h"
#include "file-transfer.h"
#include "call.h"
#include "secret-chat.h"
#include "sticker.h"
#include "media-variants.h"
#include "pidgin-ui.h"
#include "pidgin-poll-window.h"
#include "thumbnail.h"
#include "file-opener.h"
#include "clipboard.h"
#include <glib/gstdio.h>
#include <unistd.h>
#include <stdlib.h>
#include <algorithm>
#include <set>
#include <memory>
#include <list>
#include <tuple>

enum {
    // Typing notifications seems to be resent every 5-6 seconds, so 10s timeout hould be appropriate
    REMOTE_TYPING_NOTICE_TIMEOUT = 10,
    SUPERGROUP_MEMBER_LIMIT      = 200,
};

PurpleTdClient::PurpleTdClient(PurpleAccount *acct, ITransceiverBackend *testBackend)
:   m_transceiver(this, &PurpleTdClient::processUpdate, testBackend),
    m_data(acct, m_transceiver)
{
    StickerConversionThread::setCallback(&PurpleTdClient::onAnimatedStickerConverted);
    ReactionStickerThread::setCallback(&PurpleTdClient::onReactionStickerConverted);
    m_account = acct;
    m_data.loadTempFileUploads();
    setPurpleConnectionInProgress();
}

// Its windows' keys begin with the account's name
// An upload whose message is sent, or is to be by TDLib
static void endSentUpload(PurpleXfer *xfer)
{
    if (!purple_xfer_is_canceled(xfer)) {
        purple_xfer_set_completed(xfer, TRUE);
        purple_xfer_end(xfer);
    }
    purple_xfer_unref(xfer);
}

static void endUnsentUpload(PurpleXfer *xfer)
{
    if (!purple_xfer_is_canceled(xfer))
        purple_xfer_cancel_remote(xfer);
    purple_xfer_unref(xfer);
}

static std::string getInfoWindowKey(const std::string &accountName, ChatId chatId)
{
    return accountName + '/' + std::to_string(chatId.value());
}

static std::string getNotConnectedText()
{
    // TRANSLATOR: Content of a tab of a conversation's window of information, when the account went offline before Telegram answered.
    return _("The account is not connected. Choose this tab again once it is.");
}

PurpleTdClient::~PurpleTdClient()
{
    // Its answers will not come now; chosen again once connected, the tabs ask again
    abandonInfoTabs(std::string(purple_account_get_username(m_account)) + '/', escapeForDisplay(getNotConnectedText()));
    std::vector<PurpleXfer *> transfers;
    m_data.removeAllFileTransfers(transfers);
    for (PurpleXfer *xfer: transfers) {
        // We keep uploads ref'd but not downloads
        if (purple_xfer_get_type(xfer) == PURPLE_XFER_SEND)
            purple_xfer_unref(xfer);
        purple_xfer_cancel_local(xfer);
    }
    m_data.extractFileTransferRequests(transfers);
    for (PurpleXfer *xfer: transfers) {
        purple_xfer_unref(xfer);
        purple_xfer_cancel_local(xfer);
    }
    // Their messages are kept by TDLib, and sent once connected again
    m_data.extractSendingUploads(transfers);
    for (PurpleXfer *xfer: transfers)
        endSentUpload(xfer);

    std::vector<IncomingMessage> messages;
    m_data.pendingMessages.flush(messages);
    endFilling(messages, m_data);

    // This avoids re-sending download request when displaying message. Doing this for messages
    // that don't involve inline downloads is fine.
    for (IncomingMessage &fullMessage: messages)
        fullMessage.inlineDownloadTimeout = true;

    showMessages(messages, m_data);
    logMessagesAwaitingPictures(m_data);
    endAuthInput();
    // A login given up, as the account is disabled before it is done, leaves nothing to answer
    removeAuthInputBuddy();
}

void PurpleTdClient::setLogLevel(int level)
{
    // Why not just call setLogVerbosityLevel? No idea!
    td::Client::execute({0, td::td_api::make_object<td::td_api::setLogVerbosityLevel>(level)});
}

void PurpleTdClient::setTdlibLogCallback(td::ClientManager::LogMessageCallbackPtr callback)
{
    // The verbosity level set above decides what gets logged; the callback takes all of it, and
    // TDLib's own log stream, which writes UTF-8 to stderr whatever the locale, gets none
    td::ClientManager::set_log_message_callback(1024, callback);
    td::Client::execute({0, td::td_api::make_object<td::td_api::setLogStream>(
        td::td_api::make_object<td::td_api::logStreamEmpty>())});
}

void PurpleTdClient::processUpdate(td::td_api::Object &update)
{
    purple_debug_misc(config::pluginId, "Incoming update\n");

    switch (update.get_id()) {
    case td::td_api::updateAuthorizationState::ID: {
        auto &update_authorization_state = static_cast<td::td_api::updateAuthorizationState &>(update);
        purple_debug_misc(config::pluginId, "Incoming update: authorization state\n");
        if (update_authorization_state.authorization_state_) {
            processAuthorizationState(*update_authorization_state.authorization_state_);
        }
        break;
    }

    case td::td_api::updateUser::ID: {
        auto &userUpdate = static_cast<td::td_api::updateUser &>(update);
        updateUser(std::move(userUpdate.user_));
        break;
    }

    case td::td_api::updateChatUnreadReactionCount::ID: {
        auto &countUpdate = static_cast<const td::td_api::updateChatUnreadReactionCount &>(update);
        setUnreadReactionCount(m_data, getChatId(countUpdate), countUpdate.unread_reaction_count_);
        break;
    }

    case td::td_api::updateChatReadInbox::ID: {
        auto &readUpdate = static_cast<const td::td_api::updateChatReadInbox &>(update);
        readChatInbox(m_data, getChatId(readUpdate), getLastReadMessageId(readUpdate), readUpdate.unread_count_);
        break;
    }

    case td::td_api::updateUserFullInfo::ID: {
        // Blocked or unblocked, maybe from another client
        auto &fullInfoUpdate = static_cast<const td::td_api::updateUserFullInfo &>(update);
        if (fullInfoUpdate.user_full_info_)
            noteUserBlocked(getUserId(fullInfoUpdate), fullInfoUpdate.user_full_info_->block_list_ != nullptr);
        break;
    }

    case td::td_api::updateNewChat::ID: {
        auto &newChat = static_cast<td::td_api::updateNewChat &>(update);
        purple_debug_misc(config::pluginId, "Incoming update: new chat\n");
        // Every chat TDLib tells us about is tracked, including a group we are not a member of:
        // joining one later produces no second updateNewChat, so a chat dropped here could never
        // be picked up again. Whether it belongs in the buddy list is updateChat's decision, and
        // whether its messages are shown is onIncomingMessage's.
        addChat(std::move(newChat.chat_));

        break;
    }

    case td::td_api::updateNewMessage::ID: {
        auto &newMessageUpdate = static_cast<td::td_api::updateNewMessage &>(update);
        purple_debug_misc(config::pluginId, "Incoming update: new message\n");
        if (newMessageUpdate.message_)
            onIncomingMessage(std::move(newMessageUpdate.message_));
        else
            purple_debug_warning(config::pluginId, "Received null new message\n");
        break;
    }

    case td::td_api::updateUserStatus::ID: {
        auto &updateStatus = static_cast<td::td_api::updateUserStatus &>(update);
        purple_debug_misc(config::pluginId, "Incoming update: user status\n");
        if (updateStatus.status_)
            updateUserStatus(getUserId(updateStatus), std::move(updateStatus.status_));
        break;
    }

    case td::td_api::updateChatAction::ID: {
        auto &updateChatAction = static_cast<td::td_api::updateChatAction &>(update);
        purple_debug_misc(config::pluginId, "Incoming update: chat action %d\n",
            updateChatAction.action_ ? updateChatAction.action_->get_id() : 0);
        handleUserChatAction(updateChatAction);
        break;
    }

    case td::td_api::updateBasicGroup::ID: {
        auto &groupUpdate = static_cast<td::td_api::updateBasicGroup &>(update);
        updateGroup(std::move(groupUpdate.basic_group_));
        break;
    }

    case td::td_api::updateSupergroup::ID: {
        auto &groupUpdate = static_cast<td::td_api::updateSupergroup &>(update);
        updateSupergroup(std::move(groupUpdate.supergroup_));
        break;
    }

    case td::td_api::updateBasicGroupFullInfo::ID: {
        auto &groupUpdate = static_cast<td::td_api::updateBasicGroupFullInfo &>(update);
        updateGroupFull(getBasicGroupId(groupUpdate), std::move(groupUpdate.basic_group_full_info_));
        break;
    }

    case td::td_api::updateSupergroupFullInfo::ID: {
        auto &groupUpdate = static_cast<td::td_api::updateSupergroupFullInfo &>(update);
        updateSupergroupFull(getSupergroupId(groupUpdate), std::move(groupUpdate.supergroup_full_info_));
        break;
    }

    case td::td_api::updateMessageSendSucceeded::ID: {
        auto &sendSucceeded = static_cast<const td::td_api::updateMessageSendSucceeded &>(update);
        purple_debug_misc(config::pluginId, "Incoming update: message %" G_GINT64_FORMAT " send succeeded\n",
                          sendSucceeded.old_message_id_);
        if (sendSucceeded.message_) {
            removeTempFile(getChatId(*sendSucceeded.message_), sendSucceeded.old_message_id_);
            PurpleXfer *upload =
                m_data.extractSendingUpload(getChatId(*sendSucceeded.message_), getOldMessageId(sendSucceeded));
            if (upload)
                endSentUpload(upload);
            m_data.renameShownMessage(getChatId(*sendSucceeded.message_), getOldMessageId(sendSucceeded),
                                      getId(*sendSucceeded.message_));
            PurpleConversation *conv = findMessageConversation(m_data, getChatId(*sendSucceeded.message_));
            renameMessageMarks(conv, getOldMessageId(sendSucceeded), getId(*sendSucceeded.message_));
            // What was ticked or typed in it, as it was being sent, goes with it
            renamePollWidgets(conv, getOldMessageId(sendSucceeded), getId(*sendSucceeded.message_));
            pollSent(m_data, getOldMessageId(sendSucceeded), *sendSucceeded.message_);
            logSentMessage(m_data, getChatId(*sendSucceeded.message_), getOldMessageId(sendSucceeded),
                           getId(*sendSucceeded.message_));
        }
        break;
    }

    case td::td_api::updateMessageContent::ID: {
        auto &contentUpdate = static_cast<td::td_api::updateMessageContent &>(update);
        purple_debug_misc(config::pluginId, "Incoming update: content of message %" G_GINT64_FORMAT " changed\n",
                          contentUpdate.message_id_);
        updateMessageContent(m_data, getChatId(contentUpdate), getMessageId(contentUpdate),
                             std::move(contentUpdate.new_content_));
        break;
    }

    case td::td_api::updateDeleteMessages::ID: {
        auto &deleteUpdate = static_cast<const td::td_api::updateDeleteMessages &>(update);
        purple_debug_misc(config::pluginId, "Incoming update: %zu messages deleted\n",
                          deleteUpdate.message_ids_.size());
        // Deleting a message that is still being sent cancels the sending, without another update
        if (deleteUpdate.is_permanent_ && !deleteUpdate.from_cache_)
            for (unsigned i = 0; i < deleteUpdate.message_ids_.size(); i++) {
                removeTempFile(getChatId(deleteUpdate), deleteUpdate.message_ids_[i]);
                PurpleXfer *upload = m_data.extractSendingUpload(getChatId(deleteUpdate),
                                                                 getMessageId(deleteUpdate, i));
                if (upload)
                    endUnsentUpload(upload);
            }
        deleteMessages(m_data, deleteUpdate);
        break;
    }

    case td::td_api::updatePoll::ID: {
        auto &pollUpdate = static_cast<const td::td_api::updatePoll &>(update);
        if (pollUpdate.poll_)
            updatePoll(m_data, *pollUpdate.poll_);
        break;
    }

    case td::td_api::updateMessageInteractionInfo::ID: {
        auto &interactionUpdate = static_cast<const td::td_api::updateMessageInteractionInfo &>(update);
        updateMessageReactions(m_data, getChatId(interactionUpdate), getMessageId(interactionUpdate),
                               interactionUpdate.interaction_info_.get());
        break;
    }

    case td::td_api::updateMessageEdited::ID: {
        // Its buttons, as a bot changes them; a change of its text comes as updateMessageContent
        auto &editedUpdate = static_cast<td::td_api::updateMessageEdited &>(update);
        updateMessageButtons(m_data, getChatId(editedUpdate), getMessageId(editedUpdate),
                             std::move(editedUpdate.reply_markup_));
        break;
    }

    case td::td_api::updateMessageUnreadReactions::ID: {
        auto &reactionsUpdate = static_cast<td::td_api::updateMessageUnreadReactions &>(update);
        purple_debug_misc(config::pluginId, "Incoming update: %zu unread reactions to message %" G_GINT64_FORMAT "\n",
                          reactionsUpdate.unread_reactions_.size(), reactionsUpdate.message_id_);
        updateUnreadReactions(m_data, reactionsUpdate);
        break;
    }

    case td::td_api::updateMessageSendFailed::ID: {
        auto &sendFailed = static_cast<const td::td_api::updateMessageSendFailed &>(update);
        purple_debug_misc(config::pluginId, "Incoming update: message %" G_GINT64_FORMAT " send failed\n",
                          sendFailed.old_message_id_);
        if (sendFailed.message_) {
            removeTempFile(getChatId(*sendFailed.message_), sendFailed.old_message_id_);
            PurpleXfer *upload =
                m_data.extractSendingUpload(getChatId(*sendFailed.message_), getOldMessageId(sendFailed));
            // Why is said in the chat, by notifySendFailed
            if (upload)
                endUnsentUpload(upload);
            // Never sent, it is not logged
            UnloggedSent unsent;
            m_data.extractUnloggedSent(getChatId(*sendFailed.message_), getOldMessageId(sendFailed), unsent);
        }
        notifySendFailed(sendFailed, m_data);
        // TODO notify in chat
        break;
    }

    case td::td_api::updateChatPosition::ID: {
        auto &chatPositionUpdate = static_cast<td::td_api::updateChatPosition &>(update);
        purple_debug_misc(config::pluginId, "Incoming update: update chat position for chat %" G_GINT64_FORMAT "\n",
                          chatPositionUpdate.chat_id_);
        if (chatPositionUpdate.position_)
            m_data.updateChatPosition(getChatId(chatPositionUpdate), std::move(chatPositionUpdate.position_));
        updateChat(m_data.getChat(getChatId(chatPositionUpdate)), true);
        break;
    }

    case td::td_api::updateChatMessageAutoDeleteTime::ID: {
        auto &timeUpdate = static_cast<const td::td_api::updateChatMessageAutoDeleteTime &>(update);
        m_data.updateChatAutoDeleteTime(getChatId(timeUpdate), timeUpdate.message_auto_delete_time_);
        break;
    }

    case td::td_api::updateChatTitle::ID: {
        auto &chatTitleUpdate = static_cast<td::td_api::updateChatTitle &>(update);
        purple_debug_misc(config::pluginId, "Incoming update: update chat title for chat %" G_GINT64_FORMAT "\n",
                          chatTitleUpdate.chat_id_);
        m_data.updateChatTitle(getChatId(chatTitleUpdate), chatTitleUpdate.title_);
        updateChat(m_data.getChat(getChatId(chatTitleUpdate)));
        break;
    }

    case td::td_api::updateChatPermissions::ID: {
        // What members may post, which decides whether a group is offered to forward to
        auto &permissionsUpdate = static_cast<td::td_api::updateChatPermissions &>(update);
        m_data.updateChatPermissions(getChatId(permissionsUpdate), std::move(permissionsUpdate.permissions_));
        break;
    }

    case td::td_api::updateChatActionBar::ID: {
        auto &actionBarUpdate = static_cast<td::td_api::updateChatActionBar &>(update);
        purple_debug_misc(config::pluginId, "Incoming update: update chat action bar for chat %" G_GINT64_FORMAT "\n",
                          actionBarUpdate.chat_id_);
        m_data.updateChatActionBar(getChatId(actionBarUpdate), std::move(actionBarUpdate.action_bar_));
        updateChat(m_data.getChat(getChatId(actionBarUpdate)));
        break;
    }

    case td::td_api::updateChatNotificationSettings::ID: {
        // Whether the chat is muted, which a group's sounds in Pidgin follow
        auto &settingsUpdate = static_cast<td::td_api::updateChatNotificationSettings &>(update);
        m_data.updateChatNotificationSettings(getChatId(settingsUpdate), std::move(settingsUpdate.notification_settings_));
        break;
    }

    case td::td_api::updateScopeNotificationSettings::ID: {
        auto &settingsUpdate = static_cast<td::td_api::updateScopeNotificationSettings &>(update);
        if (settingsUpdate.scope_ && settingsUpdate.notification_settings_)
            m_data.updateScopeNotificationSettings(*settingsUpdate.scope_, *settingsUpdate.notification_settings_);
        break;
    }

    case td::td_api::updateChatLastMessage::ID: {
        auto &lastMessage = static_cast<td::td_api::updateChatLastMessage &>(update);
        updateChatLastMessage(lastMessage);
        break;
    }

    case td::td_api::updateOption::ID: {
        const td::td_api::updateOption &option = static_cast<const td::td_api::updateOption &>(update);
        updateOption(option, m_data);
        break;
    }

    case td::td_api::updateFile::ID: {
        auto &fileUpdate = static_cast<const td::td_api::updateFile &>(update);
        purple_debug_misc(config::pluginId, "Incoming update: file update, id %d\n",
                          fileUpdate.file_ ? fileUpdate.file_->id_ : 0);
        if (fileUpdate.file_)
            updateFileTransferProgress(*fileUpdate.file_, m_data,
                                       &PurpleTdClient::sendMessageResponse);
        break;
    }

    case td::td_api::updateSecretChat::ID: {
        auto &chatUpdate = static_cast<td::td_api::updateSecretChat &>(update);
        purple_debug_misc(config::pluginId, "Incoming update: secret chat, id %d\n",
                          chatUpdate.secret_chat_ ? chatUpdate.secret_chat_->id_ : 0);
        updateSecretChat(std::move(chatUpdate.secret_chat_), m_data);
        break;
    }

    case td::td_api::updateServiceNotification::ID: {
        auto &notification = static_cast<const td::td_api::updateServiceNotification &>(update);
        showServiceNotification(notification, m_data);
        break;
    }

#if TDLIB_API_FREEZE_STATE
    case td::td_api::updateFreezeState::ID: {
        auto &state = static_cast<const td::td_api::updateFreezeState &>(update);
        updateFreezeState(state, m_data);
        break;
    }
#endif

    case td::td_api::updateCall::ID: {
        auto &callUpdate = static_cast<const td::td_api::updateCall &>(update);
        if (callUpdate.call_) {
            purpleDebug("Call update: id {}, outgoing={}, user id {}, state {}", {
                        std::to_string(callUpdate.call_->id_),
                        std::to_string(callUpdate.call_->user_id_),
                        std::to_string((int)callUpdate.call_->is_outgoing_),
                        std::to_string(callUpdate.call_->state_ ? callUpdate.call_->state_->get_id() : 0)});
            updateCall(*callUpdate.call_, m_data);
        }
        break;
    }

    default:
        purple_debug_misc(config::pluginId, "Incoming update: ignorig ID=%d\n", update.get_id());
        break;
    }
}

void PurpleTdClient::processAuthorizationState(td::td_api::AuthorizationState &authState)
{
    // Whatever was asked for in the "Telegram" chat has been answered, or is no longer wanted
    endAuthInput();

    switch (authState.get_id()) {
    case td::td_api::authorizationStateWaitTdlibParameters::ID:
        purple_debug_misc(config::pluginId, "Authorization state update: TDLib parameters requested\n");
        m_transceiver.sendQuery(td::td_api::make_object<td::td_api::disableProxy>(), nullptr);
        if (addProxy()) {
            m_transceiver.sendQuery(td::td_api::make_object<td::td_api::getProxies>(),
                                    &PurpleTdClient::getProxiesResponse);
            sendTdlibParameters();
        }
        break;

    case td::td_api::authorizationStateWaitPhoneNumber::ID:
        purple_debug_misc(config::pluginId, "Authorization state update: phone number requested\n");
        sendPhoneNumber();
        break;

    case td::td_api::authorizationStateWaitCode::ID: {
        auto &codeState = static_cast<td::td_api::authorizationStateWaitCode &>(authState);
        purple_debug_misc(config::pluginId, "Authorization state update: authentication code requested\n");
        requestAuthCode(codeState.code_info_.get());
        break;
    }

    case td::td_api::authorizationStateWaitRegistration::ID: {
        purple_debug_misc(config::pluginId, "Authorization state update: new user registration\n");
        registerUser();
        break;
    }

    case td::td_api::authorizationStateWaitPassword::ID: {
        purple_debug_misc(config::pluginId, "Authorization state update: password requested\n");
        auto &pwInfo = static_cast<const td::td_api::authorizationStateWaitPassword &>(authState);
        requestPassword(pwInfo);
        break;
    }

    case td::td_api::authorizationStateReady::ID:
        purple_debug_misc(config::pluginId, "Authorization state update: ready\n");
        removeAuthInputBuddy();
        onLoggedIn();
        break;
    }
}

bool PurpleTdClient::addProxy()
{
    PurpleProxyInfo *purpleProxy = purple_proxy_get_setup(m_account);
    PurpleProxyType  proxyType   = purpleProxy ? purple_proxy_info_get_type(purpleProxy) : PURPLE_PROXY_NONE;
    const char *     username    = purpleProxy ? purple_proxy_info_get_username(purpleProxy) : "";
    const char *     password    = purpleProxy ? purple_proxy_info_get_password(purpleProxy) : "";
    const char *     host        = purpleProxy ? purple_proxy_info_get_host(purpleProxy) : "";
    int              port        = purpleProxy ? purple_proxy_info_get_port(purpleProxy) : 0;
    if (username == nullptr) username = "";
    if (password == nullptr) password = "";
    if (host == nullptr) host = "";
    td::td_api::object_ptr<td::td_api::ProxyType> tdProxyType;
    switch (proxyType) {
    case PURPLE_PROXY_NONE:
        return true;
    case PURPLE_PROXY_SOCKS5:
        tdProxyType = td::td_api::make_object<td::td_api::proxyTypeSocks5>(username, password);
        break;
    case PURPLE_PROXY_HTTP:
        tdProxyType = td::td_api::make_object<td::td_api::proxyTypeHttp>(username, password, true);
        break;
    default: {
        // TRANSLATOR: Buddy-window error message, argument will be some kind of proxy-identifier.
        std::string errorMessage = formatMessage(_("Proxy type {} is not supported"), proxyTypeToString(proxyType));
        purple_connection_error(purple_account_get_connection(m_account), errorMessage.c_str());
        return false;
    }
    }

    auto request = td::td_api::make_object<td::td_api::addProxy>();
#if TDLIB_API_ADDED_PROXY
    request->proxy_          = td::td_api::make_object<td::td_api::proxy>();
    request->proxy_->server_ = host;
    request->proxy_->port_   = port;
    request->proxy_->type_   = std::move(tdProxyType);
#else
    request->server_ = host;
    request->port_   = port;
    request->type_   = std::move(tdProxyType);
#endif
    request->enable_ = true;
    m_transceiver.sendQuery(std::move(request), &PurpleTdClient::addProxyResponse);
    m_isProxyAdded = true;
    return true;
}

void PurpleTdClient::addProxyResponse(uint64_t, td::td_api::object_ptr<td::td_api::Object> object)
{
    if (object && (object->get_id() == AddedProxy::ID)) {
        m_addedProxy = td::move_tl_object_as<AddedProxy>(object);
        if (m_proxies)
            removeOldProxies();
    } else {
        // TRANSLATOR: Buddy-window error message
        std::string message = formatMessage(_("Could not set proxy: {}"), getDisplayedError(object));
        purple_connection_error(purple_account_get_connection(m_account), message.c_str());
    }
}

void PurpleTdClient::getProxiesResponse(uint64_t, td::td_api::object_ptr<td::td_api::Object> object)
{
    if (object && (object->get_id() == AddedProxies::ID)) {
        m_proxies = td::move_tl_object_as<AddedProxies>(object);
        if (!m_isProxyAdded || m_addedProxy)
            removeOldProxies();
    } else {
        // TRANSLATOR: Buddy-window error message
        std::string message = formatMessage(_("Could not get proxies: {}"), getDisplayedError(object));
        purple_connection_error(purple_account_get_connection(m_account), message.c_str());
    }
}

void PurpleTdClient::removeOldProxies()
{
    for (const td::td_api::object_ptr<AddedProxy> &proxy: m_proxies->proxies_)
        if (proxy && (!m_addedProxy || (proxy->id_ != m_addedProxy->id_)))
            m_transceiver.sendQuery(td::td_api::make_object<td::td_api::removeProxy>(proxy->id_), nullptr);
}

std::string PurpleTdClient::getBaseDatabasePath()
{
    return std::string(purple_user_dir()) + G_DIR_SEPARATOR_S + config::configSubdir;
}

static void stuff(td::td_api::setTdlibParameters &parameters)
{
    std::string s(config::stuff);
    for (size_t i = 0; i < s.length(); i++)
        s[i] -= 16;
    size_t i = s.find('i');
    if (i == std::string::npos)
        return;
    s[i] = ' ';
    sscanf(s.c_str(), "%" G_GINT32_FORMAT, &parameters.api_id_);
    parameters.api_hash_ = s.c_str()+i+1;
}

namespace {
// As many iterations as OWASP asks of PBKDF2-HMAC-SHA256, under a second here; salted by the
// account, so that the same password makes another key for another account
enum { DATABASE_KEY_ITERATIONS = 600000 };

class DatabaseKeyThread: public AccountThread {
public:
    DatabaseKeyThread(PurpleAccount *account, PurpleTdClient *client, PurpleTdClient::DatabaseKeyUse use,
                      const std::string &password)
    : AccountThread(account), m_client(client), m_use(use), m_password(password),
      m_salt(std::string("tdlib-purple database ") + purple_account_get_username(account)) {}
private:
    PurpleTdClient                 *m_client;
    PurpleTdClient::DatabaseKeyUse  m_use;
    std::string                     m_password;
    std::string                     m_salt;
    std::string                     m_key;

    void run() override
    {
        m_key = deriveKey(m_password, m_salt, DATABASE_KEY_ITERATIONS);
    }
    // Not for another connection of the account's, since begun
    void callback(PurpleTdClient *tdClient) override
    {
        if (tdClient == m_client)
            tdClient->databaseKeyDerived(m_use, m_password, m_key);
        delete this;
    }
};

struct DatabasePasswordRequest {
    std::string                    accountName;
    PurpleTdClient                *client;
    PurpleTdClient::DatabaseKeyUse use;
};

PurpleTdClient *findRequestClient(const DatabasePasswordRequest &request, PurpleAccount **account = nullptr)
{
    PurpleAccount  *found  = purple_accounts_find(request.accountName.c_str(), config::pluginId);
    PurpleTdClient *client = found ? getTdClient(found) : nullptr;
    if (account)
        *account = found;
    return (client == request.client) ? client : nullptr;
}

// From Pidgin's own dialog for the account's password, remembered if the box is ticked, or from ours
void passwordEntered(DatabasePasswordRequest *data, PurpleRequestFields *fields, bool accountPassword)
{
    std::unique_ptr<DatabasePasswordRequest> request(data);
    PurpleAccount  *account;
    PurpleTdClient *client   = findRequestClient(*request, &account);
    const char     *password = purple_request_fields_get_string(fields, "password");
    if (!client)
        return;
    if (!password || !*password) {
        client->databasePasswordCancelled(request->use);
        return;
    }
    if (accountPassword) {
        if (purple_request_fields_get_bool(fields, "remember"))
            purple_account_set_remember_password(account, TRUE);
        purple_account_set_password(account, password);
    }
    client->databasePasswordEntered(request->use, password);
}

void accountPasswordEntered(DatabasePasswordRequest *data, PurpleRequestFields *fields)
{
    passwordEntered(data, fields, true);
}

void databasePasswordEntered(DatabasePasswordRequest *data, PurpleRequestFields *fields)
{
    passwordEntered(data, fields, false);
}

void databasePasswordCancelled(DatabasePasswordRequest *data, PurpleRequestFields *)
{
    std::unique_ptr<DatabasePasswordRequest> request(data);
    PurpleTdClient *client = findRequestClient(*request);
    if (client)
        client->databasePasswordCancelled(request->use);
}
}

// Unencrypted, unless the account's settings say to encrypt it, with the account's password,
// which is asked for if Pidgin does not have it
void PurpleTdClient::sendTdlibParameters()
{
    m_passwordKey.clear();
    if (!purple_account_get_bool(m_account, AccountOptions::EncryptDatabase, AccountOptions::EncryptDatabaseDefault)) {
        openDatabase(std::string(), DatabaseOpening::Plain);
        return;
    }
    const char *password = purple_account_get_password(m_account);
    if (password && *password)
        databasePasswordEntered(DatabaseKeyUse::Open, password);
    else {
        purple_debug_misc(config::pluginId, "Asking for the password of the database\n");
        purple_account_request_password(m_account, G_CALLBACK(accountPasswordEntered),
                                        G_CALLBACK(::databasePasswordCancelled),
                                        new DatabasePasswordRequest{purple_account_get_username(m_account), this,
                                                                    DatabaseKeyUse::Open});
    }
}

void PurpleTdClient::databasePasswordEntered(DatabaseKeyUse use, const std::string &password)
{
    (new DatabaseKeyThread(m_account, this, use, password))->startThread();
}

void PurpleTdClient::databaseKeyDerived(DatabaseKeyUse use, const std::string &password, const std::string &key)
{
    switch (use) {
    case DatabaseKeyUse::Open:
        m_passwordKey = key;
        openDatabase(key, DatabaseOpening::Password);
        break;
    case DatabaseKeyUse::Confirm:
        if (key == m_passwordKey)
            setDatabaseKey(key, std::string(), true);
        else
            // TRANSLATOR: Error dialog, title
            purple_notify_error(purple_account_get_connection(m_account), _("Database not encrypted with the password"),
                                // TRANSLATOR: Error dialog, primary content
                                _("The password typed again is not the account's"),
                                // TRANSLATOR: Error dialog, secondary content
                                _("The account's local database is left as it was until the account connects again."));
        m_passwordKey.clear();
        break;
    case DatabaseKeyUse::Decrypt:
        openDatabase(key, DatabaseOpening::Decrypt);
        break;
    case DatabaseKeyUse::Change:
        setDatabaseKey(key, password, true);
        break;
    }
}

void PurpleTdClient::databasePasswordCancelled(DatabaseKeyUse use)
{
    switch (use) {
    case DatabaseKeyUse::Open:
    case DatabaseKeyUse::Decrypt:
        purple_connection_error_reason(purple_account_get_connection(m_account),
                                       PURPLE_CONNECTION_ERROR_AUTHENTICATION_FAILED,
                                       // TRANSLATOR: Connection error message
                                       _("The local database cannot be opened without its password"));
        break;
    case DatabaseKeyUse::Confirm:
        m_passwordKey.clear();
        break;
    case DatabaseKeyUse::Change:
        break;
    }
}

void PurpleTdClient::openDatabase(const std::string &key, DatabaseOpening opening)
{
    // Not with an SQLite that cannot read it: TDLib would take the database for a bad one, and
    // destroy it
    std::string foreign = findForeignSqlite();
    if (!foreign.empty()) {
        purple_debug_error(config::pluginId, "SQLite of %s loaded before SQLCipher: database not opened\n",
                           foreign.c_str());
        purple_connection_error_reason(purple_account_get_connection(m_account), PURPLE_CONNECTION_ERROR_OTHER_ERROR,
                                       // TRANSLATOR: Connection error message. The argument is a library's file name.
                                       formatMessage(_("The local database is not opened: {} is loaded before "
                                                       "SQLCipher, and its SQLite would have TDLib destroy the "
                                                       "database. Load SQLCipher first."), foreign).c_str());
        return;
    }
    m_databaseOpening = opening;
    auto parameters = td::td_api::make_object<td::td_api::setTdlibParameters>();
    const char *username = purple_account_get_username(m_account);
    parameters->database_directory_ = getBaseDatabasePath() + G_DIR_SEPARATOR_S + username;
    purple_debug_misc(config::pluginId, "Account %s using database directory %s%s\n",
                      username, parameters->database_directory_.c_str(), key.empty() ? "" : ", encrypted");
    parameters->database_encryption_key_ = key;
    parameters->use_chat_info_database_ = true;
    parameters->use_message_database_ = true;
    parameters->use_secret_chats_ = (purple_account_get_bool(m_account, AccountOptions::EnableSecretChats,
                                                             AccountOptions::EnableSecretChatsDefault) != FALSE);
    parameters->api_id_ = config::api_id;
    parameters->api_hash_ = config::api_hash;
    if (*config::stuff)
        stuff(*parameters);
    parameters->system_language_code_ = "en";
    parameters->device_model_ = "Desktop";
    parameters->system_version_ = "Unknown";
    parameters->application_version_ = "1.0";
    m_transceiver.sendQuery(std::move(parameters),
                            &PurpleTdClient::databaseOpenResponse);

    // enable_storage_optimizer is no longer a TDLib parameter but the use_storage_optimizer
    // option. TDLib queues it until the database is open.
    if (m_storageOptimizerSet)
        return;
    m_storageOptimizerSet = true;
    bool useStorageOptimizer = (purple_account_get_bool(m_account, AccountOptions::KeepInlineDownloads,
                                                        AccountOptions::KeepInlineDownloadsDefault) == FALSE);
    setBooleanOption("use_storage_optimizer", useStorageOptimizer);
}

// TDLib, told the wrong key, waits for the parameters again: tried, then, as it may have been
// opened before. Only one typed twice is a database encrypted or its key changed with, never one
// typed once, which a slip of a finger would lock the database with.
void PurpleTdClient::databaseOpenResponse(uint64_t, TdObjectPtr object)
{
    if (object && (object->get_id() == td::td_api::ok::ID)) {
        purple_debug_misc(config::pluginId, "Database opened\n");
        if (m_databaseOpening == DatabaseOpening::Password)
            checkMessagesEncrypted();
        if (m_databaseOpening == DatabaseOpening::PlainForPassword)
            askDatabasePassword(DatabaseKeyUse::Confirm);
        else if (m_databaseOpening == DatabaseOpening::Decrypt)
            setDatabaseKey(std::string(), std::string(), false);
        return;
    }
    if (!object || (object->get_id() != td::td_api::error::ID) ||
        (static_cast<const td::td_api::error &>(*object).code_ != 401))
    {
        notifyAuthError(object);
        return;
    }
    purple_debug_misc(config::pluginId, "Wrong database key\n");
    switch (m_databaseOpening) {
    case DatabaseOpening::Plain:
        askDatabasePassword(DatabaseKeyUse::Decrypt);
        break;
    case DatabaseOpening::Password:
        openDatabase(std::string(), DatabaseOpening::PlainForPassword);
        break;
    case DatabaseOpening::PlainForPassword:
    case DatabaseOpening::Decrypt:
        wrongDatabasePassword();
        break;
    }
}

// Not kept: asked for again at the next connection
void PurpleTdClient::wrongDatabasePassword()
{
    m_passwordKey.clear();
    if (m_databaseOpening == DatabaseOpening::PlainForPassword)
        purple_account_set_password(m_account, nullptr);
    purple_connection_error_reason(purple_account_get_connection(m_account),
                                   PURPLE_CONNECTION_ERROR_AUTHENTICATION_FAILED,
                                   // TRANSLATOR: Connection error message
                                   _("The password does not open the account's local database"));
}

void PurpleTdClient::askDatabasePassword(DatabaseKeyUse use)
{
    PurpleRequestFields     *fields = purple_request_fields_new();
    PurpleRequestFieldGroup *group  = purple_request_field_group_new(nullptr);
    // TRANSLATOR: Database password dialog, label of the field
    PurpleRequestField      *field  = purple_request_field_string_new("password", _("Password"), nullptr, FALSE);
    purple_request_field_string_set_masked(field, TRUE);
    // Required before it is added, as libpurple notes the required fields as they are added
    purple_request_field_set_required(field, TRUE);
    purple_request_field_group_add_field(group, field);
    purple_request_fields_add_group(fields, group);
    std::string primary, secondary;
    if (use == DatabaseKeyUse::Confirm) {
        // TRANSLATOR: Database password dialog, primary content
        primary   = _("Encrypt the local database?");
        // TRANSLATOR: Database password dialog, secondary content
        secondary = _("The account's local database is encrypted only with the key built into TDLib, which opens it for anyone who has its files. Type the account's password again to encrypt it with that.");
    } else {
        // TRANSLATOR: Database password dialog, primary content
        primary   = _("The local database is encrypted");
        // TRANSLATOR: Database password dialog, secondary content
        secondary = _("Encryption with the password is off in the account's settings. Type the password the database is encrypted with, to go back to the key built into TDLib.");
    }
    secondary += "\n\n" + getDatabaseRewriteWarning();
    // TRANSLATOR: Database password dialog, title
    purple_request_fields(purple_account_get_connection(m_account), _("Database password"), primary.c_str(),
                          secondary.c_str(), fields,
                          // TRANSLATOR: Database password dialog, alternative is "_Cancel". The underscore marks accelerator keys, they must be different!
                          _("_OK"), G_CALLBACK(::databasePasswordEntered),
                          // TRANSLATOR: Database password dialog, alternative is "_OK". The underscore marks accelerator keys, they must be different!
                          _("_Cancel"), G_CALLBACK(::databasePasswordCancelled),
                          m_account, nullptr, nullptr,
                          new DatabasePasswordRequest{purple_account_get_username(m_account), this, use});
}

// TDLib encrypts the binlog itself, but leaves the messages' database to SQLCipher
bool PurpleTdClient::checkMessagesEncrypted()
{
    std::string path = getBaseDatabasePath() + G_DIR_SEPARATOR_S + purple_account_get_username(m_account) +
                       G_DIR_SEPARATOR_S + "db.sqlite";
    if (!isPlainSqliteFile(path))
        return true;
    purple_debug_warning(config::pluginId, "%s is not encrypted: TDLib uses SQLite, not SQLCipher\n", path.c_str());
    // TRANSLATOR: Warning dialog, title
    purple_notify_warning(purple_account_get_connection(m_account), _("Database password"),
                          // TRANSLATOR: Warning dialog, primary content
                          _("The messages of the local database are not encrypted"),
                          // TRANSLATOR: Warning dialog, secondary content
                          _("TDLib is built here with plain SQLite rather than SQLCipher, which ignores the password: only the record of the login is encrypted. The messages, chats and contacts stay readable to whoever can read the account's files."));
    return false;
}

// Its own files, not the downloaded ones under it, which are not encrypted
std::string PurpleTdClient::getDatabaseRewriteWarning()
{
    std::string directory = getBaseDatabasePath() + G_DIR_SEPARATOR_S + purple_account_get_username(m_account);
    guint64     size      = 0;
    GDir       *dir       = g_dir_open(directory.c_str(), 0, nullptr);
    for (const char *name; dir && (name = g_dir_read_name(dir)); ) {
        std::string path = directory + G_DIR_SEPARATOR_S + name;
        GStatBuf    st;
        if (!g_stat(path.c_str(), &st) && S_ISREG(st.st_mode))
            size += st.st_size;
    }
    if (dir)
        g_dir_close(dir);
    char       *shown   = g_format_size(size);
    // TRANSLATOR: Database password dialog, secondary content. Argument is a size, as "12.9 GB".
    std::string warning = formatMessage(_("This rewrites all of the account's local database, {}, which takes a long time if it is big: minutes, or hours. Meanwhile the account does nothing else. Do not quit the program, nor turn the computer off, until told it is done."),
                                        std::string(shown));
    g_free(shown);
    return warning;
}

// Told while the database is being rewritten already
static void notifyRekeying(PurpleConnection *gc)
{
    // TRANSLATOR: Error dialog, title
    purple_notify_error(gc, _("Database password"),
                        // TRANSLATOR: Error dialog, primary content
                        _("The local database is being encrypted anew already"),
                        // TRANSLATOR: Error dialog, secondary content
                        _("Try again once told it is done."));
}

// Re-encrypted, or decrypted, by TDLib; a password changed is the account's then. One at a time,
// each with its notice up until it is done.
void PurpleTdClient::setDatabaseKey(const std::string &key, const std::string &password, bool encrypted)
{
    PurpleConnection *gc = purple_account_get_connection(m_account);
    if (m_rekeying) {
        notifyRekeying(gc);
        return;
    }
    m_rekeying = true;
    purple_debug_misc(config::pluginId, "%s the database\n", encrypted ? "Encrypting" : "Decrypting");
    // TRANSLATOR: Information dialog, title
    m_rekeyNotice = purple_notify_message(gc, PURPLE_NOTIFY_MSG_INFO, _("Database password"),
                                          encrypted ? _("Encrypting the local database...")
                                                    // TRANSLATOR: Information dialog, primary content
                                                    : _("Encrypting the local database with the key built into TDLib..."),
                                          // TRANSLATOR: Information dialog, secondary content
                                          _("Do not quit the program, nor turn the computer off, until told it is done."),
                                          nullptr, nullptr);
    auto request = td::td_api::make_object<td::td_api::setDatabaseEncryptionKey>();
    request->new_encryption_key_ = key;
    m_transceiver.sendQuery(std::move(request),
        [this, password, encrypted](uint64_t, TdObjectPtr object) {
            PurpleConnection *gc = purple_account_get_connection(m_account);
            if (m_rekeyNotice)
                purple_notify_close(PURPLE_NOTIFY_MESSAGE, m_rekeyNotice);
            m_rekeyNotice = nullptr;
            m_rekeying    = false;
            if (!object || (object->get_id() != td::td_api::ok::ID)) {
                // TRANSLATOR: Error dialog, title
                purple_notify_error(gc, _("Database password"),
                                    // TRANSLATOR: Error dialog, primary content
                                    _("The local database's encryption could not be changed"),
                                    getDisplayedError(object).c_str());
                return;
            }
            if (!password.empty())
                purple_account_set_password(m_account, password.c_str());
            if (encrypted && !checkMessagesEncrypted())
                return;
            // TRANSLATOR: Information dialog, title
            purple_notify_info(gc, _("Database password"),
                               encrypted ? _("The local database is encrypted with the account's password")
                                         // TRANSLATOR: Information dialog, primary content
                                         : _("The local database is no longer encrypted with a password"),
                               nullptr);
        });
}

void PurpleTdClient::changeDatabasePassword(const std::string &password)
{
    if (!purple_account_get_bool(m_account, AccountOptions::EncryptDatabase, AccountOptions::EncryptDatabaseDefault))
        // TRANSLATOR: Error dialog, title
        purple_notify_error(purple_account_get_connection(m_account), _("Database password"),
                            // TRANSLATOR: Error dialog, primary content
                            _("The local database is not encrypted with a password"),
                            // TRANSLATOR: Error dialog, secondary content
                            _("Encryption is turned on in the account's settings, and takes effect as it connects."));
    else if (m_rekeying)
        notifyRekeying(purple_account_get_connection(m_account));
    else {
        // Not to be confirmed any more: a dialog still asking for it would encrypt the database anew
        // with the account's password from before
        m_passwordKey.clear();
        databasePasswordEntered(DatabaseKeyUse::Change, password);
    }
}

void PurpleTdClient::sendPhoneNumber()
{
    const char *number = purple_account_get_username(m_account);
    m_transceiver.sendQuery(td::td_api::make_object<td::td_api::setAuthenticationPhoneNumber>(number, nullptr),
                            &PurpleTdClient::authResponse);
}

static std::string getAuthCodeDesc(const td::td_api::AuthenticationCodeType &codeType)
{
    switch (codeType.get_id()) {
    case td::td_api::authenticationCodeTypeTelegramMessage::ID:
        // TRANSLATOR: Authentication dialog, secondary content. Appears after a colon (':'). Argument is a number.
        return formatMessage(_("Telegram message (length: {})"),
                             static_cast<const td::td_api::authenticationCodeTypeTelegramMessage &>(codeType).length_);
    case td::td_api::authenticationCodeTypeSms::ID:
        // TRANSLATOR: Authentication dialog, secondary content. Appears after a colon (':'). Argument is a number.
        return formatMessage(_("SMS (length: {})"),
                             static_cast<const td::td_api::authenticationCodeTypeSms &>(codeType).length_);
    case td::td_api::authenticationCodeTypeCall::ID:
        // TRANSLATOR: Authentication dialog, secondary content. Appears after a colon (':'). Argument is a number.
        return formatMessage(_("Phone call (length: {})"),
                             static_cast<const td::td_api::authenticationCodeTypeCall &>(codeType).length_);
    case td::td_api::authenticationCodeTypeFlashCall::ID:
        // TRANSLATOR: Authentication dialog, secondary content. Official name "flash call". Appears after a colon (':'). Argument is some text-string-ish.
        return formatMessage(_("Poor man's phone call (pattern: {})"),
                             static_cast<const td::td_api::authenticationCodeTypeFlashCall &>(codeType).pattern_);
    default:
        // Shouldn't happen, so don't translate.
        return "Pigeon post";
    }
}

// Login input is asked for, when there are no request dialogs, in a chat with a buddy named as a
// user would be (see getPurpleBuddyName) for user id 0, which Telegram gives no one. Being an id, it
// is matched exactly: a front-end may hand back a display name in another case, as webOS does, and
// a display name may be anyone's. Being no one's, the chat holds nothing but the login, and can be
// cleared of the values typed into it, a password among them, without losing anything else.
static const char AUTH_INPUT_BUDDY[] = "id0";
static const char AUTH_INPUT_ALIAS[] = "Telegram";

// No request UI ops: prompt for the value through a "Telegram" IM conversation instead. The
// user's reply is captured in sendMessage() (tgprpl_send_im).
void PurpleTdClient::promptAuthInputViaChat(AuthInput type, const std::string &message)
{
    m_authInputPending = type;
    // The buddy is added, until logged in, so that the prompt is shown as from "Telegram" rather
    // than from an id; never saved, so that it is gone with the program at the latest
    if (!purple_find_buddy(m_account, AUTH_INPUT_BUDDY)) {
        PurpleBuddy *buddy = purple_buddy_new(m_account, AUTH_INPUT_BUDDY, AUTH_INPUT_ALIAS);
        purple_blist_node_set_flags(PURPLE_BLIST_NODE(buddy), PURPLE_BLIST_NODE_FLAG_NO_SAVE);
        purple_blist_add_buddy(buddy, nullptr, nullptr, nullptr);
    }
    // The conversation is opened here, rather than by serv_got_im, so that its logging is off
    // before anything is written to it: the prompt, then the value typed, which libpurple would
    // log in plain text.
    if (!purple_find_conversation_with_account(PURPLE_CONV_TYPE_IM, AUTH_INPUT_BUDDY, m_account))
        purple_conversation_new(PURPLE_CONV_TYPE_IM, m_account, AUTH_INPUT_BUDDY);
    keepAuthInputUnlogged();
    // Unlike the request dialog's text, this goes into conversation markup: a password hint with
    // "<" in it is to be shown as such
    std::string prompt = message;
    // TRANSLATOR: appended to the auth prompt shown in the fallback "Telegram" chat.
    prompt += std::string("\n") + _("Reply to this chat with the value above to continue.");
    prompt = escapeForDisplay(prompt);

    // Deliver it the way a real incoming message arrives - serv_got_im - rather than by writing
    // straight into a conversation. serv_got_im is the whole receive path and not just its last
    // step: it runs purple_privacy_check, emits receiving-im-msg and received-im-msg so anything
    // hooked there sees the message, finds or creates the conversation itself, and sets
    // PURPLE_MESSAGE_RECV on the way.
    //
    // PURPLE_MESSAGE_SYSTEM is deliberately NOT passed: the front-end should treat this as an
    // ordinary received IM from a buddy called "Telegram", which is what the reply in
    // sendMessage() is waiting for.
    PurpleConnection *gc = purple_account_get_connection(m_account);
    if (gc)
        serv_got_im(gc, AUTH_INPUT_BUDDY, prompt.c_str(), PURPLE_MESSAGE_RECV, time(nullptr));
}

// Logged in, or disconnected, nothing more is asked for: the buddy the login input was asked for
// by goes
void PurpleTdClient::removeAuthInputBuddy()
{
    PurpleBuddy *buddy = purple_find_buddy(m_account, AUTH_INPUT_BUDDY);
    if (buddy)
        purple_blist_remove_buddy(buddy);
}

void PurpleTdClient::keepAuthInputUnlogged()
{
    PurpleConversation *conv = purple_find_conversation_with_account(PURPLE_CONV_TYPE_IM,
                                                                     AUTH_INPUT_BUDDY, m_account);
    if (!conv)
        return;
    if (!m_authInputUnlogged) {
        m_authInputWasLogging = purple_conversation_is_logging(conv);
        m_authInputUnlogged   = true;
    }
    purple_conversation_set_logging(conv, FALSE);
}

// Stop waiting for a value from the "Telegram" chat, and log the conversation again if it was.
// Not done as the value is taken in sendMessage(): libpurple writes it to the conversation, and
// so to the log, only once send_im has returned.
void PurpleTdClient::endAuthInput()
{
    m_authInputPending = AuthInput::None;
    if (m_authInputUnlogged) {
        m_authInputUnlogged = false;
        PurpleConversation *conv = purple_find_conversation_with_account(PURPLE_CONV_TYPE_IM,
                                                                         AUTH_INPUT_BUDDY, m_account);
        if (conv)
            purple_conversation_set_logging(conv, m_authInputWasLogging);
    }
}

void PurpleTdClient::requestAuthCode(const td::td_api::authenticationCodeInfo *codeInfo)
{
    // TRANSLATOR: Authentication dialog, primary content. Will be followed by instructions and an input box.
    std::string message = _("Enter authentication code") + std::string("\n");

    if (codeInfo) {
        if (codeInfo->type_) {
            // TRANSLATOR: Authentication dialog, secondary content. Argument will be a term.
            message += formatMessage(_("Code sent via: {}"), getAuthCodeDesc(*codeInfo->type_)) + "\n";
        }
        if (codeInfo->next_type_) {
            // TRANSLATOR: Authentication dialog, secondary content. Argument will be a term.
            message += formatMessage(_("Next code will be: {}"), getAuthCodeDesc(*codeInfo->next_type_)) + "\n";
        }
    }

    if (!purple_request_input (purple_account_get_connection(m_account),
                               // TRANSLATOR: Authentication dialog, title.
                               _("Login code"),
                               message.c_str(),
                               nullptr, // secondary message
                               nullptr, // default value
                               FALSE, // multiline input
                               FALSE, // masked input
                               nullptr,
                               // TRANSLATOR: Authentication dialog, alternative is "_Cancel". The underscore marks accelerator keys, they must be different!
                               _("_OK"), G_CALLBACK(requestCodeEntered),
                               // TRANSLATOR: Authentication dialog, alternative is "_OK". The underscore marks accelerator keys, they must be different!
                               _("_Cancel"), G_CALLBACK(requestCodeCancelled),
                               m_account,
                               nullptr, // buddy
                               nullptr, // conversation
                               this))
    {
        // Request UI unavailable: ask for the code through the "Telegram" chat.
        promptAuthInputViaChat(AuthInput::Code, message);
    }
}

void PurpleTdClient::requestCodeEntered(PurpleTdClient *self, const gchar *code)
{
    purple_debug_misc(config::pluginId, "Authentication code entered: '%s'\n", code);
    auto checkCode = td::td_api::make_object<td::td_api::checkAuthenticationCode>();
    if (code)
        checkCode->code_ = code;
    self->m_transceiver.sendQuery(std::move(checkCode), &PurpleTdClient::authResponse);
}

void PurpleTdClient::requestCodeCancelled(PurpleTdClient *self)
{
    purple_connection_error(purple_account_get_connection(self->m_account),
                            // TRANSLATOR: Connection failure, error message (title; empty content)
                            _("Authentication code required"));
}

void PurpleTdClient::passwordEntered(PurpleTdClient *self, const gchar *password)
{
    purple_debug_misc(config::pluginId, "Password code entered\n");
    auto checkPassword = td::td_api::make_object<td::td_api::checkAuthenticationPassword>();
    if (password)
        checkPassword->password_ = password;
    self->m_transceiver.sendQuery(std::move(checkPassword), &PurpleTdClient::authResponse);
}

void PurpleTdClient::passwordCancelled(PurpleTdClient *self)
{
    // TRANSLATOR: Connection failure, error message title (title; empty content)
    purple_connection_error(purple_account_get_connection(self->m_account), _("Password required"));
}

void PurpleTdClient::requestPassword(const td::td_api::authorizationStateWaitPassword &pwInfo)
{
    std::string hints;
    if (!pwInfo.password_hint_.empty()) {
        // TRANSLATOR: 2FA dialog, secondary content, appears in new line. Argument is an arbitrary string from Telegram.
        hints = formatMessage(_("Hint: {}"), pwInfo.password_hint_);
    }
    if (!pwInfo.recovery_email_address_pattern_.empty()) {
        if (!hints.empty())
            hints += '\n';
        // TRANSLATOR: 2FA dialog, secondary content, appears in new line. Argument is an e-mail address.
        hints += formatMessage(_("Recovery e-mail may have been sent to {}"), pwInfo.recovery_email_address_pattern_);
    }
    if (!purple_request_input (purple_account_get_connection(m_account),
                               // TRANSLATOR: 2FA dialog, title
                               _("Password"),
                               // TRANSLATOR: 2FA dialog, primary content
                               _("Enter password for two-factor authentication"),
                               hints.empty() ? nullptr : hints.c_str(),
                               nullptr, // default value
                               FALSE, // multiline input
                               FALSE, // masked input
                               nullptr,
                               // TRANSLATOR: 2FA dialog, alternative is "_Cancel". The underscore marks accelerator keys, they must be different!
                               _("_OK"), G_CALLBACK(passwordEntered),
                               // TRANSLATOR: 2FA dialog, alternative is "_OK". The underscore marks accelerator keys, they must be different!
                               _("_Cancel"), G_CALLBACK(passwordCancelled),
                               m_account,
                               nullptr, // buddy
                               nullptr, // conversation
                               this))
    {
        // Request UI unavailable: ask for the 2FA password through the "Telegram" chat.
        std::string pwMessage = _("Enter password for two-factor authentication");
        if (!hints.empty())
            pwMessage += std::string("\n") + hints;
        // TRANSLATOR: 2FA prompt in the "Telegram" chat, which stands in for the password dialog, in a new line
        pwMessage += std::string("\n") + _("The password is sent as a message: it will be visible on screen as you type it.");
        promptAuthInputViaChat(AuthInput::Password, pwMessage);
    }
}

void PurpleTdClient::registerUser()
{
    std::string firstName, lastName;
    getNamesFromAlias(purple_account_get_alias(m_account), firstName, lastName);

    if (firstName.empty() && lastName.empty()) {
        if (!purple_request_input (purple_account_get_connection(m_account),
                                // TRANSLATOR: Registration dialog, title
                                _("Registration"),
                                // TRANSLATOR: Registration dialog, content
                                _("New account is being created. Please enter your display name."),
                                nullptr,
                                nullptr, // default value
                                FALSE, // multiline input
                                FALSE, // masked input
                                nullptr,
                                // TRANSLATOR: Registration dialog, alternative is "_Cancel". The underscore marks accelerator keys, they must be different!
                                _("_OK"), G_CALLBACK(displayNameEntered),
                                // TRANSLATOR: Registration dialog, alternative is "_OK". The underscore marks accelerator keys, they must be different!
                                _("_Cancel"), G_CALLBACK(displayNameCancelled),
                                m_account,
                                nullptr, // buddy
                                nullptr, // conversation
                                this))
        {
            // Request UI unavailable: ask for the display name through the "Telegram" chat.
            promptAuthInputViaChat(AuthInput::DisplayName,
                _("New account is being created. Please enter your display name."));
        }
    } else
        m_transceiver.sendQuery(td::td_api::make_object<td::td_api::registerUser>(firstName, lastName, false),
                                &PurpleTdClient::authResponse);
}

void PurpleTdClient::displayNameEntered(PurpleTdClient *self, const gchar *name)
{
    std::string firstName, lastName;
    getNamesFromAlias(name, firstName, lastName);
    if (firstName.empty() && lastName.empty())
        purple_connection_error(purple_account_get_connection(self->m_account),
                                // TRANSLATOR: Connection error message after failed registration.
                                _("Display name is required for registration"));
    else
        self->m_transceiver.sendQuery(td::td_api::make_object<td::td_api::registerUser>(firstName, lastName, false),
                                      &PurpleTdClient::authResponse);
}

void PurpleTdClient::displayNameCancelled(PurpleTdClient *self)
{
    purple_connection_error(purple_account_get_connection(self->m_account),
                            // TRANSLATOR: Connection error message after failed registration.
                            _("Display name is required for registration"));
}

void PurpleTdClient::authResponse(uint64_t requestId, td::td_api::object_ptr<td::td_api::Object> object)
{
    if (object && (object->get_id() == td::td_api::ok::ID))
        purple_debug_misc(config::pluginId, "Authentication success on query %lu\n", (unsigned long)requestId);
    else
        notifyAuthError(object);
}

void PurpleTdClient::notifyAuthError(const td::td_api::object_ptr<td::td_api::Object> &response)
{
    // TRANSLATOR: Connection error message, argument is text (a proper reason)
    std::string message = formatMessage(_("Authentication error: {}"), getDisplayedError(response));

    purple_connection_error(purple_account_get_connection(m_account), message.c_str());
}

void PurpleTdClient::setPurpleConnectionInProgress()
{
    purple_debug_misc(config::pluginId, "Connection in progress\n");
    PurpleConnection *gc = purple_account_get_connection(m_account);

    if (PURPLE_CONNECTION_IS_CONNECTED(gc))
        purple_blist_remove_account(m_account);
    purple_connection_set_state (gc, PURPLE_CONNECTING);
    purple_connection_update_progress(gc, "Connecting", 1, 2);
}

void PurpleTdClient::onLoggedIn()
{
    purple_connection_set_state (purple_account_get_connection(m_account), PURPLE_CONNECTED);

    // This query ensures an updateUser for every contact
    m_transceiver.sendQuery(td::td_api::make_object<td::td_api::getContacts>(),
                            &PurpleTdClient::getContactsResponse);
}

// The next of the main chat list's chats, as many as TDLib gives at once: getChatsResponse asks again
// until there are no more
void PurpleTdClient::requestMoreChats()
{
    auto request = td::td_api::make_object<td::td_api::loadChats>();
    request->chat_list_ = td::td_api::make_object<td::td_api::chatListMain>();
    request->limit_     = 200;
    m_transceiver.sendQuery(std::move(request), &PurpleTdClient::getChatsResponse);
}

void PurpleTdClient::setBooleanOption(const char *name, bool value)
{
    auto optionValue    = td::td_api::make_object<td::td_api::optionValueBoolean>();
    optionValue->value_ = value;
    auto request        = td::td_api::make_object<td::td_api::setOption>();
    request->name_      = name;
    request->value_     = std::move(optionValue);
    m_transceiver.sendQuery(std::move(request), nullptr);
}

void PurpleTdClient::getContactsResponse(uint64_t requestId, td::td_api::object_ptr<td::td_api::Object> object)
{
    purple_debug_misc(config::pluginId, "getContacts response to request %" G_GUINT64_FORMAT "\n", requestId);
    if (object && (object->get_id() == td::td_api::users::ID)) {
        m_data.setContacts(*td::move_tl_object_as<td::td_api::users>(object));
        requestMoreChats();
    } else
        notifyAuthError(object);
}

void PurpleTdClient::getChatsResponse(uint64_t requestId, td::td_api::object_ptr<td::td_api::Object> object)
{
    purple_debug_misc(config::pluginId, "getChats response to request %" G_GUINT64_FORMAT "\n", requestId);
    if (object && (object->get_id() == td::td_api::ok::ID)) {
        requestMoreChats();
    } else {
        std::string message = getDisplayedError(object);
        purple_debug_misc(config::pluginId, "Got no more chats: %s\n", message.c_str());
            m_data.getContactsWithNoChat(m_usersForNewPrivateChats);
            requestMissingPrivateChats();
    }
}

// How many createPrivateChat requests to keep in flight at once during login. Serial (1) was the
// original behaviour and is very slow for large contact lists; a modest window batches the
// round-trips without risking Telegram flood limits.
static const int LOGIN_PRIVATE_CHAT_WINDOW = 16;

void PurpleTdClient::requestMissingPrivateChats()
{
    // Fill the in-flight window with new createPrivateChat requests (batching instead of a
    // strictly serial one-at-a-time chain).
    while (!m_usersForNewPrivateChats.empty() &&
           m_privateChatRequestsInFlight < LOGIN_PRIVATE_CHAT_WINDOW)
    {
        UserId userId = m_usersForNewPrivateChats.back();
        m_usersForNewPrivateChats.pop_back();
        m_privateChatRequestsInFlight++;
        purpleDebug("Requesting private chat for user id {}", userId.value());
        auto createChat = makeCreatePrivateChat(userId.value());
        m_transceiver.sendQuery(std::move(createChat), &PurpleTdClient::loginCreatePrivateChatResponse);
    }

    if (m_usersForNewPrivateChats.empty() && (m_privateChatRequestsInFlight == 0)) {
        purple_debug_misc(config::pluginId, "Login sequence complete\n");
        onChatListReady();
    }
}

void PurpleTdClient::loginCreatePrivateChatResponse(uint64_t, td::td_api::object_ptr<td::td_api::Object> object)
{
    if (object && (object->get_id() == td::td_api::chat::ID)) {
        td::td_api::object_ptr<td::td_api::chat> chat = td::move_tl_object_as<td::td_api::chat>(object);
        purple_debug_misc(config::pluginId, "Requested private chat received: id %" G_GINT64_FORMAT "\n",
                          chat->id_);
        // Here the "new" chat already exists in AccountData because there has just been
        // updateNewChat about this same chat. But do addChat anyway, just in case.
        m_data.addChat(std::move(chat));
    } else
        purple_debug_misc(config::pluginId, "Failed to get requested private chat\n");
    // This request left the window; refill it (and finish login once the queue drains).
    if (m_privateChatRequestsInFlight > 0)
        m_privateChatRequestsInFlight--;
    requestMissingPrivateChats();
}

void PurpleTdClient::requestBasicGroupFullInfo(BasicGroupId groupId)
{
    if (!m_data.isBasicGroupInfoRequested(groupId)) {
        m_data.setBasicGroupInfoRequested(groupId);
        uint64_t requestId = m_transceiver.sendQuery(td::td_api::make_object<td::td_api::getBasicGroupFullInfo>(groupId.value()),
                                                     &PurpleTdClient::groupInfoResponse);
        m_data.addPendingRequest<GroupInfoRequest>(requestId, groupId);
    }
}

void PurpleTdClient::requestSupergroupFullInfo(SupergroupId groupId)
{
    if (!m_data.isSupergroupInfoRequested(groupId)) {
        m_data.setSupergroupInfoRequested(groupId);
        uint64_t requestId = m_transceiver.sendQuery(td::td_api::make_object<td::td_api::getSupergroupFullInfo>(groupId.value()),
                                                     &PurpleTdClient::supergroupInfoResponse);
        m_data.addPendingRequest<SupergroupInfoRequest>(requestId, groupId);

        auto getMembersReq = td::td_api::make_object<td::td_api::getSupergroupMembers>();
        getMembersReq->supergroup_id_ = groupId.value();
        getMembersReq->filter_ = td::td_api::make_object<td::td_api::supergroupMembersFilterRecent>();
        getMembersReq->limit_ = SUPERGROUP_MEMBER_LIMIT;
        requestId = m_transceiver.sendQuery(std::move(getMembersReq), &PurpleTdClient::supergroupMembersResponse);
        m_data.addPendingRequest<SupergroupInfoRequest>(requestId, groupId);
    }
}

// TODO process messageChatAddMembers and messageChatDeleteMember
// TODO process messageChatUpgradeTo and messageChatUpgradeFrom
void PurpleTdClient::groupInfoResponse(uint64_t requestId, td::td_api::object_ptr<td::td_api::Object> object)
{
    std::unique_ptr<GroupInfoRequest> request = m_data.getPendingRequest<GroupInfoRequest>(requestId);

    if (request && object && (object->get_id() == td::td_api::basicGroupFullInfo::ID)) {
        td::td_api::object_ptr<td::td_api::basicGroupFullInfo> groupInfo =
            td::move_tl_object_as<td::td_api::basicGroupFullInfo>(object);
        updateGroupFull(request->groupId, std::move(groupInfo));
    }
}

void PurpleTdClient::supergroupInfoResponse(uint64_t requestId, td::td_api::object_ptr<td::td_api::Object> object)
{
    std::unique_ptr<SupergroupInfoRequest> request = m_data.getPendingRequest<SupergroupInfoRequest>(requestId);

    if (request && object && (object->get_id() == td::td_api::supergroupFullInfo::ID)) {
        td::td_api::object_ptr<td::td_api::supergroupFullInfo> groupInfo =
            td::move_tl_object_as<td::td_api::supergroupFullInfo>(object);
        updateSupergroupFull(request->groupId, std::move(groupInfo));
    }
}

void PurpleTdClient::supergroupMembersResponse(uint64_t requestId, td::td_api::object_ptr<td::td_api::Object> object)
{
    std::unique_ptr<SupergroupInfoRequest> request = m_data.getPendingRequest<SupergroupInfoRequest>(requestId);

    if (request && object && (object->get_id() == td::td_api::chatMembers::ID)) {
        td::td_api::object_ptr<td::td_api::chatMembers> members =
            td::move_tl_object_as<td::td_api::chatMembers>(object);

        auto getMembersReq = td::td_api::make_object<td::td_api::getSupergroupMembers>();
        getMembersReq->supergroup_id_ = request->groupId.value();
        getMembersReq->filter_ = td::td_api::make_object<td::td_api::supergroupMembersFilterAdministrators>();
        getMembersReq->limit_ = SUPERGROUP_MEMBER_LIMIT;
        uint64_t newRequestId = m_transceiver.sendQuery(std::move(getMembersReq), &PurpleTdClient::supergroupAdministratorsResponse);
        m_data.addPendingRequest<GroupMembersRequestCont>(newRequestId, request->groupId, std::move(members));
    }
}

void PurpleTdClient::supergroupAdministratorsResponse(uint64_t requestId, td::td_api::object_ptr<td::td_api::Object> object)
{
    std::unique_ptr<GroupMembersRequestCont> request = m_data.getPendingRequest<GroupMembersRequestCont>(requestId);
    if (request) {
        auto members = std::move(request->members);

        if (object && (object->get_id() == td::td_api::chatMembers::ID)) {
            td::td_api::object_ptr<td::td_api::chatMembers> newMembers =
                td::move_tl_object_as<td::td_api::chatMembers>(object);
            for (auto &pNewMember: newMembers->members_) {
                if (! pNewMember || !pNewMember->member_id_) continue;
                const td::td_api::MessageSender *pNewMemberInfo = pNewMember->member_id_.get();
                if (std::find_if(members->members_.begin(), members->members_.end(),
                              [pNewMemberInfo](const td::td_api::object_ptr<td::td_api::chatMember> &pExistingMember) {
                                  return pExistingMember && pExistingMember->member_id_ &&
                                         isSameUser(*pExistingMember->member_id_, *pNewMemberInfo);
                              }) == members->members_.end())
                {
                    members->members_.push_back(std::move(pNewMember));
                }
            }
        }

        const td::td_api::chat *chat = m_data.getSupergroupChatByGroup(request->groupId);
        if (chat) {
            PurpleConvChat *purpleChat = findChatConversation(m_account, *chat);
            if (purpleChat)
                updateSupergroupChatMembers(purpleChat, *members, m_data);
        }

        m_data.updateSupergroupMembers(request->groupId, std::move(members));
    }
}

void PurpleTdClient::updateGroupFull(BasicGroupId groupId, td::td_api::object_ptr<td::td_api::basicGroupFullInfo> groupInfo)
{
    if (!groupInfo) {
        purple_debug_warning(config::pluginId, "updateBasicGroupFullInfo with null info\n");
        return;
    }
    const td::td_api::chat *chat = m_data.getBasicGroupChatByGroup(groupId);

    if (chat) {
        PurpleConvChat *purpleChat = findChatConversation(m_account, *chat);
        if (purpleChat)
            updateChatConversation(purpleChat, *groupInfo, m_data);
    }

    m_data.updateBasicGroupInfo(groupId, std::move(groupInfo));
    if (chat)
        refreshGroupInfoTab(*chat);
}

void PurpleTdClient::updateSupergroupFull(SupergroupId groupId, td::td_api::object_ptr<td::td_api::supergroupFullInfo> groupInfo)
{
    if (!groupInfo) {
        purple_debug_warning(config::pluginId, "updateSupergroupFullInfo with null info\n");
        return;
    }
    const td::td_api::chat *chat = m_data.getSupergroupChatByGroup(groupId);

    if (chat) {
        PurpleConvChat *purpleChat = findChatConversation(m_account, *chat);
        if (purpleChat)
            updateChatConversation(purpleChat, *groupInfo, m_data);
    }

    m_data.updateSupergroupInfo(groupId, std::move(groupInfo));
    if (chat)
        refreshGroupInfoTab(*chat);
}

// What Telegram says of the users of the buddies saved, now that it has told of contacts and chats;
// a buddy whose chat is gone, or was never loaded, is asked about, so that a deletion from before is
// found too
void PurpleTdClient::checkSavedBuddies()
{
    GSList *buddies = purple_find_buddies(m_account, nullptr);
    for (GSList *item = buddies; item; item = item->next) {
        PurpleBuddy *buddy  = static_cast<PurpleBuddy *>(item->data);
        UserId       userId = purpleBuddyNameToUserId(purple_buddy_get_name(buddy));
        if (!userId.valid())
            continue;
        const td::td_api::user *user = m_data.getUser(userId);
        if (user)
            checkSavedBuddy(*user);
        else {
            auto request = td::td_api::make_object<td::td_api::getUser>();
            request->user_id_ = userId.value();
            m_transceiver.sendQuery(std::move(request), [this](uint64_t, TdObjectPtr object) {
                checkSavedBuddyResponse(std::move(object));
            });
        }
    }
    g_slist_free(buddies);
}

void PurpleTdClient::checkSavedBuddyResponse(TdObjectPtr object)
{
    if (!object || (object->get_id() != td::td_api::user::ID))
        return;
    checkSavedBuddy(*td::move_tl_object_as<td::td_api::user>(object));
}

// A deleted account is marked so. Someone not a contact, saved as versions before 0.9.6 saved anyone
// written with, goes under "Telegram: not in contacts", as one written with since does
void PurpleTdClient::checkSavedBuddy(const td::td_api::user &user)
{
    if (isDeletedUser(user))
        markBuddyDeleted(m_data, user);
    else if (!user.is_contact_ && (user.id_ != m_data.options.myUserId)) {
        // Every buddy of theirs: the list may hold more than one, each in a contact of its own
        GSList *buddies = purple_find_buddies(m_account, getPurpleBuddyName(user).c_str());
        for (GSList *item = buddies; item; item = item->next)
            unsaveBuddy(static_cast<PurpleBuddy *>(item->data));
        g_slist_free(buddies);
    }
}

void PurpleTdClient::onChatListReady()
{
    m_chatListReady = true;
    m_idle          = purple_presence_is_idle(purple_account_get_presence(m_account));
    updateOnline();
    checkTempFileUploads();
    // Follows a change of translation
    getDeletedAccountsGroup(false);
    checkSavedBuddies();
    std::vector<const td::td_api::chat *> chats;
    m_data.getChats(chats);

    for (const td::td_api::chat *chat: chats) {
        const td::td_api::user *user = m_data.getUserByPrivateChat(*chat);
        if (user && isChatInContactList(m_data, *chat, user) && !isDeletedUser(*user)) {
            std::string userName = getPurpleBuddyName(*user);
            purple_prpl_got_user_status(m_account, userName.c_str(),
                                        getPurpleStatusId(*user->status_), nullptr);
        }
    }

    for (PurpleRoomlist *roomlist: m_pendingRoomLists) {
        populateGroupChatList(roomlist, chats, m_data);
        purple_roomlist_unref(roomlist);
    }
    m_pendingRoomLists.clear();

    // Here we could remove buddies for which no private chat exists, meaning they have been remove
    // from the contact list perhaps in another client

    const td::td_api::user *selfInfo = m_data.getUserByPhone(purple_account_get_username(m_account));
    if (selfInfo != nullptr) {
        std::string alias = makeBasicDisplayName(*selfInfo);
        purple_debug_misc(config::pluginId, "Setting own alias to '%s'\n", alias.c_str());
        purple_account_set_alias(m_account, alias.c_str());
    } else
        purple_debug_warning(config::pluginId, "Did not receive user information for self (%s) at login\n",
            purple_account_get_username(m_account));

    purple_blist_add_account(m_account);
    refreshOpenChats();
    showLoggedChats();
}

void PurpleTdClient::refreshOpenChats()
{
    for (GList *item = purple_get_conversations(); item; item = item->next) {
        PurpleConversation *conv = static_cast<PurpleConversation *>(item->data);
        if (purple_conversation_get_account(conv) == m_account)
            conversationShown(conv, isConversationShown(conv));
    }
}

// TDLib looks whether a file is still where it was only when asked to download it, which then gets it
// anew: one we sent may have been moved or deleted since
static bool isFileHere(const td::td_api::file &file)
{
    return file.local_ && file.local_->is_downloading_completed_ &&
           isFileThere(file.local_->path_);
}

static std::string getDownloadingText()
{
    // TRANSLATOR: Said next to a link to a file that was clicked, while it downloads.
    return _("Downloading…");
}

static void sayLaunching(const LinkProgressRef &progress)
{
    if (progress)
        // TRANSLATOR: Said next to a link to a file that was clicked, while the desktop's opener looks for the program for it, and starts it.
        progress->say(_("Launching the viewer…"));
}

// A second click within this long after the first does not open the file again: the program for it
// may well be starting still
enum { OPEN_FILE_GRACE_SECONDS = 5 };

static std::string makeOpenedFileKey(ChatId chatId, MessageId messageId, const std::string &variant,
                                     PurpleTdClient::FileUse use)
{
    return std::to_string(chatId.value()) + '/' + std::to_string(messageId.value()) + '/' + variant +
           ((use == PurpleTdClient::FileUse::Copy) ? "/copy" : "");
}

void PurpleTdClient::loadLiveRoute(ChatId chatId, MessageId messageId)
{
    loadLoggedRoute(m_data, chatId, messageId);
}

void PurpleTdClient::openMessageFile(ChatId chatId, MessageId linkedId, const std::string &variant, FileUse use,
                                     const LinkProgressRef &progress)
{
    MessageId   messageId = m_data.getSentMessageId(chatId, linkedId);
    std::string key       = makeOpenedFileKey(chatId, messageId, variant, use);
    auto        it  = m_openedFiles.find(key);
    time_t      now = time(nullptr);
    // Copied again at once, if asked, as that starts nothing
    if ((it != m_openedFiles.end()) &&
        (it->second.inProgress || (now - it->second.openedAt < OPEN_FILE_GRACE_SECONDS)))
    {
        purple_debug_misc(config::pluginId, "File of message %" G_GINT64_FORMAT " is being %s already\n",
                          messageId.value(), (use == FileUse::Copy) ? "copied" : "opened");
        return;
    }
    m_openedFiles[key] = OpenedFile{true, now};

    purple_debug_misc(config::pluginId, "%s file of message %" G_GINT64_FORMAT "\n",
                      (use == FileUse::Copy) ? "Copying" : "Opening", messageId.value());
    // Copied, it is the file itself, as an animated sticker's animation, to be passed on
    fetchMessageFile(chatId, messageId, variant,
        [this, chatId, messageId, variant, key, use, progress](const std::string &path,
                                                               const std::string &description, bool picture,
                                                               const std::string &error) {
            finishOpeningFile(chatId, messageId, variant, key, use, description, path, picture, error, progress);
        }, use != FileUse::Copy, progress);
}

void PurpleTdClient::dragMessageFile(ChatId chatId, MessageId linkedId, const std::string &variant,
                                     std::function<void(const std::string &path, bool picture)> found)
{
    MessageId messageId = m_data.getSentMessageId(chatId, linkedId);
    purple_debug_misc(config::pluginId, "Dragging file of message %" G_GINT64_FORMAT "\n", messageId.value());
    fetchMessageFile(chatId, messageId, variant,
        [this, chatId, found](const std::string &path, const std::string &description, bool picture,
                              const std::string &error) {
            if (path.empty())
                showFileError(chatId, FileUse::Copy, description, error);
            found(path, picture);
        }, true);
}

void PurpleTdClient::dragConversationFile(PurpleConversation *conv, MessageId messageId,
                                          std::function<void(const std::string &path, bool picture)> found)
{
    const td::td_api::chat *chat = findConversationChat(m_data, conv);
    if (chat)
        dragMessageFile(getId(*chat), messageId, std::string(), found);
    else
        found(std::string(), false);
}

void PurpleTdClient::fetchMessageFile(ChatId chatId, MessageId messageId, const std::string &variant,
                                      FileFetched fetched, bool picture, const LinkProgressRef &progress)
{
    auto request = makeGetMessage(chatId, messageId);
    m_transceiver.sendQuery(std::move(request),
        [this, chatId, variant, picture, progress, fetched = std::move(fetched)](uint64_t, TdObjectPtr object) {
            fetchMessageFileResponse(chatId, variant, picture, fetched, progress, std::move(object));
        });
}

PurpleTdClient *PurpleTdClient::findConnected(const char *accountName)
{
    PurpleAccount    *account = purple_accounts_find(accountName, config::pluginId);
    PurpleConnection *gc      = account ? purple_account_get_connection(account) : nullptr;
    if (!gc || !PURPLE_CONNECTION_IS_CONNECTED(gc))
        return nullptr;
    return getTdClient(gc);
}

// As many to a row in the menu as TDLib is asked to place in its top row
static constexpr unsigned REACTION_MENU_COLUMNS = 8;
// Stands for the paid reaction, which has no emoji of its own
static const char PAID_REACTION[] = "⭐";

// The file of a message with a caption, the largest of a photo's, by what it goes as when replaced
static void getMessageMedia(const td::td_api::message &message, SentMedia &media)
{
    ContentParts parts;
    switch (message.content_ ? message.content_->get_id() : 0) {
    case td::td_api::messagePhoto::ID:
        media.kind     = AttachmentKind::Photo;
        media.mimeType = "image/jpeg";
        break;
    case td::td_api::messageVideo::ID:
    case td::td_api::messageAnimation::ID:
        media.kind = AttachmentKind::Video;
        break;
    case td::td_api::messageDocument::ID:
    case td::td_api::messageAudio::ID:
        break;
    default:
        return;
    }
    getContentParts(*message.content_, parts);
    if (parts.fileName)
        media.name = *parts.fileName;
    if (parts.mimeType)
        media.mimeType = *parts.mimeType;
    if (!parts.file)
        return;
    media.present = true;
    media.fileId  = parts.file->id_;
    if (parts.file->local_ && parts.file->local_->is_downloading_completed_)
        media.path = parts.file->local_->path_;
}

// The text a message's editing changes: its text, or a caption, if it can have one
static const td::td_api::formattedText *getEditableText(const td::td_api::message &message, bool &isCaption)
{
    isCaption = true;
    if (!message.content_)
        return nullptr;
    if (message.content_->get_id() == td::td_api::messageText::ID) {
        isCaption = false;
        return static_cast<const td::td_api::messageText &>(*message.content_).text_.get();
    }
    // A video note and a sticker have none
    ContentParts parts;
    return getContentParts(*message.content_, parts) ? parts.caption : nullptr;
}

bool PurpleTdClient::showMessagePopup(PurpleConversation *conv, MessageId messageId, const OpenMenuRef &openMenu)
{
    const td::td_api::chat *chat = findConversationChat(m_data, conv);
    if (!chat)
        return false;
    showMessageMenu(getId(*chat), messageId, openMenu);
    return true;
}

bool PurpleTdClient::isConversationOf(PurpleConversation *conv, ChatId chatId)
{
    const td::td_api::chat *chat = findConversationChat(m_data, conv);
    return chat && (getId(*chat) == chatId);
}

// Its link anyone can open, as only a public group's or channel's are
static bool isChatPublic(TdAccountData &account, ChatId chatId)
{
    const td::td_api::chat       *chat       = account.getChat(chatId);
    SupergroupId                  groupId    = chat ? getSupergroupId(*chat) : SupergroupId::invalid;
    const td::td_api::supergroup *supergroup = groupId.valid() ? account.getSupergroup(groupId) : nullptr;
    return supergroup && supergroup->usernames_ && !supergroup->usernames_->active_usernames_.empty();
}

void PurpleTdClient::showMessageMenu(ChatId chatId, MessageId messageId, OpenMenuRef openMenu)
{
    // The message for the reactions it has, then what may be done to it, then the reactions it
    // may have
    auto request = makeGetMessage(chatId, messageId);
    m_transceiver.sendQuery(std::move(request), [this, chatId, messageId, openMenu = std::move(openMenu)]
                                                (uint64_t, TdObjectPtr object) {
        if (!object || (object->get_id() != td::td_api::message::ID)) {
            // Deleted since, as far as TDLib knows, whatever the tab shows
            bool gone = object && (object->get_id() == td::td_api::error::ID) &&
                        (static_cast<const td::td_api::error &>(*object).code_ == 404);
            MenuItem item;
            // TRANSLATOR: Disabled item of a message's menu, when the message has been deleted.
            item.label = gone ? _("The message has been deleted.") : getDisplayedError(object);
            fillOpenMenu(openMenu, {item});
            return;
        }
        const td::td_api::message &message = static_cast<const td::td_api::message &>(*object);
        MessageMenu menu;
        if (message.interaction_info_ && message.interaction_info_->reactions_)
            for (const auto &reaction: message.interaction_info_->reactions_->reactions_) {
                if (reaction && reaction->type_ && (reaction->type_->get_id() == td::td_api::reactionTypeEmoji::ID))
                    menu.reactions.push_back({static_cast<const td::td_api::reactionTypeEmoji &>(*reaction->type_).emoji_,
                                              reaction->total_count_, reaction->is_chosen_});
                else if (reaction && reaction->type_ && (reaction->type_->get_id() == td::td_api::reactionTypePaid::ID))
                    menu.reactions.push_back({PAID_REACTION, reaction->total_count_, reaction->is_chosen_});
            }
        const td::td_api::formattedText *text = getEditableText(message, menu.isCaption);
        if (text) {
            menu.text = text->text_;
            menu.html = getMessageText(*text, nullptr, true);
        } else
            menu.isCaption = false;
        if (menu.isCaption)
            getMessageMedia(message, menu.media);
        menu.date   = message.date_;
        menu.edited = (message.edit_date_ != 0);
        if (message.content_)
            getMessageFileKind(*message.content_, menu.hasFile, menu.picture);
        if (!message.is_outgoing_)
            menu.sender = getSenderUserId(message);
        // TRANSLATOR: Who sent the message a reply's bar names, over the input field, when it is one's own.
        menu.quotedSender = message.is_outgoing_ ? _("yourself") : getQuotedAuthor(&message, m_data);
        menu.quotedText   = getQuotedText(&message);

        auto properties = td::td_api::make_object<td::td_api::getMessageProperties>(chatId.value(), messageId.value());
        m_transceiver.sendQuery(std::move(properties), [this, chatId, messageId, menu, openMenu,
                                                        hasText = (text != nullptr)](uint64_t, TdObjectPtr object) mutable {
            if (object && (object->get_id() == td::td_api::messageProperties::ID)) {
                const auto &properties = static_cast<const td::td_api::messageProperties &>(*object);
                menu.canEdit          = properties.can_be_edited_ && hasText;
                menu.canDeleteForSelf = properties.can_be_deleted_only_for_self_;
                menu.canDeleteForAll  = properties.can_be_deleted_for_all_users_;
                menu.canReport        = properties.can_report_chat_;
                menu.canForward       = properties.can_be_forwarded_;
                menu.canGetLink       = properties.can_get_link_ && isChatPublic(m_data, chatId);
                menu.canReply         = properties.can_be_replied_;
            } else
                purple_debug_warning(config::pluginId, "What may be done to message %" G_GINT64_FORMAT " unknown: %s\n",
                                     messageId.value(), getDisplayedError(object).c_str());
            if (!menu.sender.valid()) {
                requestMessageReactions(chatId, messageId, menu, openMenu);
                return;
            }

            // Whether the sender is blocked, which Pidgin's list of blocked users is told too
            auto fullInfo = td::td_api::make_object<td::td_api::getUserFullInfo>(menu.sender.value());
            m_transceiver.sendQuery(std::move(fullInfo), [this, chatId, messageId, menu, openMenu](uint64_t, TdObjectPtr object) mutable {
                if (object && (object->get_id() == td::td_api::userFullInfo::ID)) {
                    menu.senderBlocked = (static_cast<const td::td_api::userFullInfo &>(*object).block_list_ != nullptr);
                    noteUserBlocked(menu.sender, menu.senderBlocked);
                } else
                    // Not offered then, unknown as it is
                    menu.sender = UserId();
                requestMessageReactions(chatId, messageId, menu, openMenu);
            });
        });
    });
}

void PurpleTdClient::requestMessageReactions(ChatId chatId, MessageId messageId, const MessageMenu &menu,
                                             const OpenMenuRef &openMenu)
{
    auto available = td::td_api::make_object<td::td_api::getMessageAvailableReactions>();
    available->chat_id_    = chatId.value();
    available->message_id_ = messageId.value();
    available->row_size_   = REACTION_MENU_COLUMNS;
    m_transceiver.sendQuery(std::move(available), [this, chatId, messageId, menu, openMenu](uint64_t, TdObjectPtr object) {
        showMessageMenuResponse(chatId, messageId, menu, openMenu, std::move(object));
    });
}

// What a menu item does: the action, on the account's client, if it is still connected when picked
static std::function<void()> onClient(const std::string &accountName, std::function<void(PurpleTdClient &)> action)
{
    return [accountName, action = std::move(action)]() {
        PurpleTdClient *client = PurpleTdClient::findConnected(accountName.c_str());
        if (client)
            action(*client);
    };
}

void PurpleTdClient::showMessageMenuResponse(ChatId chatId, MessageId messageId, const MessageMenu &menu,
                                             const OpenMenuRef &openMenu, TdObjectPtr object)
{
    // Picking one finds the account again, as it may be gone by then
    std::string accountName = purple_account_get_username(m_data.purpleAccount);
    auto makeItem = [&](const std::string &emoji, int32_t count, bool chosen) {
        MenuItem item;
        item.label     = (count > 0) ? emoji + ' ' + std::to_string(count) : emoji;
        // Stars once spent are not taken back, so there is only more to add
        if (emoji == PAID_REACTION) {
            // TRANSLATOR: Tooltip of the paid reaction in a message's menu.
            item.tooltip = _("Spend Telegram Stars on a reaction");
            item.action  = onClient(accountName, [chatId, messageId](PurpleTdClient &client) {
                client.askPaidReaction(chatId, messageId);
            });
            return item;
        }
        item.checkable = true;
        item.checked   = chosen;
        item.action    = [accountName, chatId, messageId, emoji, chosen]() {
            purple_debug_misc(config::pluginId, "Reaction %s to message %" G_GINT64_FORMAT " picked, %s\n",
                              emoji.c_str(), messageId.value(), chosen ? "to take back" : "to add");
            PurpleTdClient *client = findConnected(accountName.c_str());
            if (client)
                client->setMessageReaction(chatId, messageId, emoji, !chosen);
        };
        return item;
    };

    // Those the message has first, then those it may have, the less likely ones further down
    std::vector<MenuItem> shown, more;
    std::set<std::string> listed;
    for (const ShownReaction &reaction: menu.reactions)
        if (listed.insert(reaction.emoji).second)
            shown.push_back(makeItem(reaction.emoji, reaction.count, reaction.chosen));
    if (object && (object->get_id() == td::td_api::availableReactions::ID)) {
        const auto &available = static_cast<const td::td_api::availableReactions &>(*object);
        for (const auto *list: {&available.top_reactions_, &available.recent_reactions_, &available.popular_reactions_})
            for (const auto &reaction: *list) {
                if (!reaction || !reaction->type_)
                    continue;
                std::string emoji;
                if (reaction->type_->get_id() == td::td_api::reactionTypeEmoji::ID)
                    emoji = static_cast<const td::td_api::reactionTypeEmoji &>(*reaction->type_).emoji_;
                else if (reaction->type_->get_id() == td::td_api::reactionTypePaid::ID)
                    emoji = PAID_REACTION;
                else {
                    purple_debug_misc(config::pluginId, "Custom-emoji reaction to message %" G_GINT64_FORMAT " left out\n",
                                      messageId.value());
                    continue;
                }
                if (!listed.insert(emoji).second)
                    continue;
                // Offered all the same, as Telegram's servers may not insist on it
                MenuItem item = makeItem(emoji, 0, false);
                if (reaction->needs_premium_) {
                    item.dimmed  = true;
                    // TRANSLATOR: Tooltip of a dimmed reaction in a message's menu; it can still be picked.
                    item.tooltip = _("Needs Telegram Premium");
                }
                ((list == &available.top_reactions_) ? shown : more).push_back(std::move(item));
            }
        purple_debug_misc(config::pluginId,
                          "Reactions to message %" G_GINT64_FORMAT ": %zu shown, %zu top, %zu recent, %zu popular%s\n",
                          messageId.value(), menu.reactions.size(), available.top_reactions_.size(),
                          available.recent_reactions_.size(), available.popular_reactions_.size(),
                          available.unavailability_reason_ ? ", unavailable" : "");
    } else
        purple_debug_warning(config::pluginId, "Reactions to message %" G_GINT64_FORMAT " unknown: %s\n",
                             messageId.value(), getDisplayedError(object).c_str());

    if (!more.empty()) {
        MenuItem moreItem;
        // TRANSLATOR: Submenu of reactions, after the most likely ones.
        moreItem.label   = _("More");
        moreItem.columns = REACTION_MENU_COLUMNS;
        moreItem.submenu = std::move(more);
        shown.push_back(std::move(moreItem));
    }
    if (shown.empty()) {
        MenuItem none;
        // TRANSLATOR: Disabled item of the reactions' submenu, in a message's menu.
        none.label = _("No reactions allowed");
        shown.push_back(std::move(none));
    }

    MenuItem reactionItem;
    // TRANSLATOR: Submenu of a message's menu.
    reactionItem.label   = _("Reactions");
    reactionItem.columns = REACTION_MENU_COLUMNS;
    reactionItem.submenu = std::move(shown);
    std::vector<MenuItem> items;
    PurpleConversation   *conv = findMessageConversation(m_data, chatId);
    // First, as purple-gowhatsapp has it too
    if (menu.canReply && conv) {
        MenuItem item;
        // TRANSLATOR: Item of a message's menu: a bar over the input field then says the next message sent replies to it.
        item.label  = _("Reply");
        item.action = onClient(accountName, [chatId, messageId, sender = menu.quotedSender,
                                             text = menu.quotedText](PurpleTdClient &client) {
            client.startReply(chatId, messageId, sender, text);
        });
        items.push_back(std::move(item));
    }
    items.push_back(std::move(reactionItem));

    // Its versions, as "edited" after it opens them
    if (menu.edited && conv) {
        MenuItem item;
        // TRANSLATOR: Item of an edited message's menu: it opens a window of the message's versions, as "edited" after the message does.
        item.label  = _("View revision history");
        item.action = onClient(accountName, [chatId, messageId](PurpleTdClient &client) {
            if (!client.showMessageVersions(chatId, messageId))
                purple_debug_misc(config::pluginId, "No versions shown of message %" G_GINT64_FORMAT "\n",
                                  messageId.value());
        });
        items.push_back(std::move(item));
    }

    bool marked;
    if (canMarkChanges(conv, messageId, marked)) {
        MenuItem item;
        // What the item switches to
        item.label  = marked ?
                      // TRANSLATOR: Item of an edited message's menu, while its latest edit is shown: removed words put back, and added ones, each on its own color. It shows just the text as it now is.
                      _("Show the latest version") :
                      // TRANSLATOR: Item of an edited message's menu, while just its text as it now is is shown. It shows the latest edit: removed words put back, and added ones, each on its own color.
                      _("Show the latest edit");
        item.action = [conv, messageId, marked]() {
            if (g_list_find(purple_get_conversations(), conv))
                setChangesMarked(conv, messageId, !marked);
        };
        items.push_back(std::move(item));
    }
    if (menu.hasFile) {
        MenuItem item;
        item.label  = menu.picture ?
                      // TRANSLATOR: Item of a message's menu: the picture goes on the clipboard, as a file and as a picture, downloaded first, if need be.
                      _("Copy the image") :
                      // TRANSLATOR: Item of a message's menu, and of a file's link: the file goes on the clipboard, for a file manager to paste, downloaded first, if need be.
                      _("Copy the file");
        item.copiesFile = !menu.picture;
        item.action = onClient(accountName, [chatId, messageId](PurpleTdClient &client) {
            client.openMessageFile(chatId, messageId, std::string(), FileUse::Copy);
        });
        items.push_back(std::move(item));
    }
    if (isEntryEditing(conv, messageId)) {
        MenuItem item;
        // TRANSLATOR: Item of a message's menu, while the message is being edited in the input field.
        item.label  = _("Cancel editing");
        item.action = onClient(accountName, [chatId](PurpleTdClient &client) {
            client.cancelEntryEdit(chatId);
        });
        items.push_back(std::move(item));
    } else if (menu.canEdit) {
        MenuItem item;
        // TRANSLATOR: Item of a message's menu; it opens a dialog.
        item.label  = _("Edit…");
        item.action = onClient(accountName, [chatId, messageId, text = menu.text, html = menu.html,
                                             isCaption = menu.isCaption, date = menu.date,
                                             media = menu.media](PurpleTdClient &client) {
            client.askEditMessage(chatId, messageId, text, html, isCaption, date, media);
        });
        items.push_back(std::move(item));
    }
    for (bool forAll: {false, true})
        if (forAll ? menu.canDeleteForAll : menu.canDeleteForSelf) {
            MenuItem item;
            // TRANSLATOR: Item of a message's menu; it asks for confirmation.
            item.label  = forAll ? _("Delete for everyone…") :
                                   // TRANSLATOR: Item of a message's menu; it asks for confirmation.
                                   _("Delete for me…");
            item.action = onClient(accountName, [chatId, messageId, forAll](PurpleTdClient &client) {
                client.askDeleteMessage(chatId, messageId, forAll);
            });
            items.push_back(std::move(item));
        }
    if (menu.canForward) {
        MenuItem item;
        // TRANSLATOR: Item of a message's menu; it asks where to, in a dialog.
        item.label  = _("Forward…");
        item.action = onClient(accountName, [chatId, messageId](PurpleTdClient &client) {
            client.askForwardMessage(chatId, messageId);
        });
        items.push_back(std::move(item));
    }
    if (menu.canGetLink) {
        MenuItem item;
        // TRANSLATOR: Item of a message's menu, in a public group or channel: its https://t.me/ link goes on the clipboard, as text.
        item.label  = _("Copy the message's link");
        item.action = onClient(accountName, [chatId, messageId](PurpleTdClient &client) {
            client.copyMessageLink(chatId, messageId);
        });
        items.push_back(std::move(item));
    }
    if (menu.canReport) {
        MenuItem item;
        // TRANSLATOR: Item of a message's menu; it asks why, in a dialog or more.
        item.label  = _("Report the message to Telegram…");
        item.action = onClient(accountName, [chatId, messageId](PurpleTdClient &client) {
            // TRANSLATOR: Question of the dialog asked before a message is reported to Telegram.
            client.confirmReport(_("Report the message to Telegram?"), [chatId, messageId](PurpleTdClient &client) {
                client.reportChat(chatId, {messageId});
            });
        });
        items.push_back(std::move(item));
    }
    // In a group, its member, by themselves; in a private chat, the chat, where Telegram takes it.
    // Not a channel's author, whose post a signature may name: the phone app offers no such report.
    const td::td_api::chat *reportedIn = m_data.getChat(chatId);
    bool                    channel    = reportedIn && reportedIn->type_ &&
                                         (reportedIn->type_->get_id() == td::td_api::chatTypeSupergroup::ID) &&
                                         static_cast<const td::td_api::chatTypeSupergroup &>(*reportedIn->type_).is_channel_;
    if (menu.sender.valid() && reportedIn && !channel && isGroupChat(*reportedIn)) {
        MenuItem item;
        UserId   userId = menu.sender;
        item.label  = getReportLabel(m_data.getDisplayName(userId));
        item.action = onClient(accountName, [chatId, userId](PurpleTdClient &client) {
            client.confirmReport(getReportQuestion(client.m_data.getDisplayName(userId)),
                                 [chatId, userId](PurpleTdClient &client) { client.reportSender(chatId, userId); });
        });
        items.push_back(std::move(item));
    } else if (menu.sender.valid() && reportedIn && isPrivateChat(*reportedIn) && canReportChat(chatId)) {
        MenuItem item;
        item.label  = getReportLabel(m_data.getDisplayName(menu.sender));
        item.action = onClient(accountName, [chatId](PurpleTdClient &client) {
            client.confirmReportChat(chatId);
        });
        items.push_back(std::move(item));
    }
    if (menu.sender.valid()) {
        MenuItem    item;
        std::string name = m_data.getDisplayName(menu.sender);
        UserId      userId = menu.sender;
        if (menu.senderBlocked) {
            // TRANSLATOR: Item of a message's menu. Argument is the name of the message's sender.
            item.label  = formatMessage(_("Unblock {}"), name);
            item.action = [accountName, userId]() {
                PurpleAccount *account = purple_accounts_find(accountName.c_str(), config::pluginId);
                // Through Pidgin's list of blocked users, which tells the server
                if (account)
                    purple_privacy_deny_remove(account, getPurpleBuddyName(userId).c_str(), FALSE);
            };
        } else {
            // TRANSLATOR: Item of a message's menu; it asks for confirmation. Argument is the name of the message's sender.
            item.label  = formatMessage(_("Block {}…"), name);
            item.action = onClient(accountName, [userId](PurpleTdClient &client) {
                client.askBlockUser(userId);
            });
        }
        items.push_back(std::move(item));
    }
    // Where the tab stops short of the chat's newest
    if (conv && getTabEnd(conv).valid()) {
        MenuItem item;
        // TRANSLATOR: Item of a message's menu, and of the menu of a window's tabs, where the conversation does not show its newest messages.
        item.label  = _("Go to the latest message");
        item.action = [accountName, chatId]() {
            PurpleTdClient *client = findConnected(accountName.c_str());
            if (client)
                ::showNewestMessages(client->m_data, chatId);
        };
        items.push_back(std::move(item));
    }
    fillOpenMenu(openMenu, items);
}

void PurpleTdClient::setMessageReaction(ChatId chatId, MessageId messageId, const std::string &emoji, bool chosen)
{
    auto type    = td::td_api::make_object<td::td_api::reactionTypeEmoji>();
    type->emoji_ = emoji;
    setMessageReaction(chatId, messageId, std::move(type), emoji, chosen);
}

void PurpleTdClient::setMessageReaction(ChatId chatId, MessageId messageId,
                                        td::td_api::object_ptr<td::td_api::ReactionType> type,
                                        const std::string &emoji, bool chosen)
{
    td::td_api::object_ptr<td::td_api::Function> request;
    if (chosen) {
        auto add = td::td_api::make_object<td::td_api::addMessageReaction>();
        add->chat_id_                 = chatId.value();
        add->message_id_              = messageId.value();
        add->reaction_type_           = std::move(type);
        add->update_recent_reactions_ = true;
        request = std::move(add);
    } else {
        auto remove = td::td_api::make_object<td::td_api::removeMessageReaction>();
        remove->chat_id_       = chatId.value();
        remove->message_id_    = messageId.value();
        remove->reaction_type_ = std::move(type);
        request = std::move(remove);
    }
    // What changes comes back as an update, as from any other client
    m_transceiver.sendQuery(std::move(request), [this, chatId, emoji](uint64_t, TdObjectPtr object) {
        reportReactionError(chatId, emoji, object);
    });
}

void PurpleTdClient::reportReactionError(ChatId chatId, const std::string &emoji, const TdObjectPtr &object)
{
    if (object && (object->get_id() == td::td_api::ok::ID))
        return;
    // TRANSLATOR: In-chat error, after a reaction was picked from a message's menu; followed by the reaction.
    reportMenuError(chatId, std::string(_("Cannot change the reaction")) + ' ' + emoji, object);
}

// In the conversation, where what failed was asked for
void PurpleTdClient::copyMessageLink(ChatId chatId, MessageId messageId)
{
    auto request = td::td_api::make_object<td::td_api::getMessageLink>();
    request->chat_id_    = chatId.value();
    request->message_id_ = messageId.value();
    m_transceiver.sendQuery(std::move(request), [this, chatId](uint64_t, TdObjectPtr object) {
        if (!object || (object->get_id() != td::td_api::messageLink::ID)) {
            // TRANSLATOR: In-chat error message, after "Copy the message's link" was picked; the reason follows.
            reportMenuError(chatId, _("Cannot copy the message's link"), object);
            return;
        }
        const auto &messageLink = static_cast<const td::td_api::messageLink &>(*object);
        // The chat may have stopped being public since the menu was shown
        if (!messageLink.is_public_) {
            // TRANSLATOR: In-chat error message, after "Copy the message's link" was picked.
            reportMenuError(chatId, _("Cannot copy the message's link: only the chat's members could open it"));
            return;
        }
        const std::string &link = messageLink.link_;
        purple_debug_misc(config::pluginId, "Copying the link %s\n", link.c_str());
        if (!copyTextToClipboard(link))
            purple_debug_warning(config::pluginId, "No clipboard to copy the link to\n");
    });
}

void PurpleTdClient::reportMenuError(ChatId chatId, const std::string &failure, const TdObjectPtr &object)
{
    reportMenuError(chatId, failure + ": " + getDisplayedError(object));
}

void PurpleTdClient::reportMenuError(ChatId chatId, const std::string &notice)
{
    const td::td_api::chat *chat = m_data.getChat(chatId);
    if (chat)
        showChatNotification(m_data, *chat, notice.c_str(), PURPLE_MESSAGE_ERROR);
    else
        purple_notify_error(nullptr, config::pluginName, notice.c_str(), nullptr);
}

namespace {
struct PaidReactionRequest {
    std::string accountName;
    ChatId      chatId;
    MessageId   messageId;
};
}

void PurpleTdClient::askPaidReaction(ChatId chatId, MessageId messageId)
{
    // Not tied to the connection: the account is found again once the user answers
    auto *request = new PaidReactionRequest{purple_account_get_username(m_data.purpleAccount), chatId, messageId};
    // TRANSLATOR: Paid reaction dialog, title
    purple_request_input(nullptr, _("Paid reaction"),
                         // TRANSLATOR: Paid reaction dialog, primary content
                         _("How many Telegram Stars to spend on this message?"),
                         // TRANSLATOR: Paid reaction dialog, secondary content
                         _("They are spent at once, and cannot be taken back."),
                         "1",   // default value
                         FALSE, // multiline input
                         FALSE, // masked input
                         nullptr,
                         // TRANSLATOR: Paid reaction dialog, alternative is "_Cancel". The underscore marks accelerator keys, they must be different!
                         _("_OK"), G_CALLBACK(PurpleTdClient::paidReactionEntered),
                         // TRANSLATOR: Paid reaction dialog, alternative is "_OK". The underscore marks accelerator keys, they must be different!
                         _("_Cancel"), G_CALLBACK(PurpleTdClient::paidReactionCancelled),
                         m_data.purpleAccount,
                         nullptr, // buddy
                         nullptr, // conversation
                         request);
}

void PurpleTdClient::paidReactionEntered(void *data, const char *starCount)
{
    std::unique_ptr<PaidReactionRequest> request(static_cast<PaidReactionRequest *>(data));
    PurpleTdClient *client = findConnected(request->accountName.c_str());
    if (!client)
        return;
    char   *end   = nullptr;
    gint64  count = starCount ? g_ascii_strtoll(starCount, &end, 10) : 0;
    if (!end || (end == starCount) || *end || (count <= 0)) {
        auto error = td::td_api::make_object<td::td_api::error>(400,
            // TRANSLATOR: In-chat error, when the paid reaction dialog got something other than a number of stars.
            formatMessage(_("Not a number of Telegram Stars: {}"), std::string(starCount ? starCount : "")));
        client->reportReactionError(request->chatId, PAID_REACTION, TdObjectPtr(std::move(error)));
        return;
    }
    client->sendPaidReaction(request->chatId, request->messageId, count);
}

void PurpleTdClient::paidReactionCancelled(void *data)
{
    delete static_cast<PaidReactionRequest *>(data);
}

void PurpleTdClient::sendPaidReaction(ChatId chatId, MessageId messageId, int64_t starCount)
{
    purple_debug_misc(config::pluginId, "Paid reaction of %" G_GINT64_FORMAT " stars to message %" G_GINT64_FORMAT "\n",
                      (gint64)starCount, messageId.value());
    // TDLib holds a paid reaction back, for it to be undone; sent at once instead, as the dialog asked already
    auto add = td::td_api::make_object<td::td_api::addPendingPaidMessageReaction>(chatId.value(), messageId.value(),
                                                                                   starCount, nullptr);
    m_transceiver.sendQuery(std::move(add), [this, chatId, messageId](uint64_t, TdObjectPtr object) {
        if (!object || (object->get_id() != td::td_api::ok::ID)) {
            reportReactionError(chatId, PAID_REACTION, object);
            return;
        }
        auto commit = td::td_api::make_object<td::td_api::commitPendingPaidMessageReactions>(chatId.value(),
                                                                                              messageId.value());
        m_transceiver.sendQuery(std::move(commit), [this, chatId](uint64_t, TdObjectPtr object) {
            reportReactionError(chatId, PAID_REACTION, object);
        });
    });
}

namespace {
struct MessageRequest {
    std::string accountName;
    ChatId      chatId;
    MessageId   messageId;
    bool        flag;      // a caption to edit; deleting for everyone
    unsigned    media = 0; // the number the media of a message edited goes by
};
}

void PurpleTdClient::askEditMessage(ChatId chatId, MessageId messageId, const std::string &plainText,
                                    const std::string &captionHtml, bool isCaption, time_t date,
                                    const SentMedia &media)
{
    // The media goes by a placeholder, as pasted things do, before the caption: another put in its
    // place replaces it
    std::string text = plainText;
    std::string html = captionHtml;
    unsigned    number = 0;
    if (media.present) {
        const PastedAttachment &sent = addSentMedia(m_data.pastedAttachments, messageId.value(), media.fileId,
                                                    media.kind, media.path, media.name, media.mimeType);
        number = sent.number;
        gchar *escaped = g_markup_escape_text(sent.placeholder().c_str(), -1);
        text = sent.placeholder() + (text.empty() ? "" : " ") + text;
        html = escaped + std::string(html.empty() ? "" : " ") + html;
        g_free(escaped);
    }

    // In Pidgin, in the conversation's input field, the next message sent being the edit
    const td::td_api::chat *chat = m_data.getChat(chatId);
    PurpleConversation     *conv = chat ? getMessageConversation(m_data, *chat) : nullptr;
    std::string accountName = purple_account_get_username(m_data.purpleAccount);
    auto        editCancelled = [accountName, chatId]() {
        PurpleTdClient *client = findConnected(accountName.c_str());
        if (client)
            client->showEditCancelled(chatId);
    };
    // There with its formatting, in Pidgin's markup, as what is sent from there
    // TRANSLATOR: In-chat notification, not logged, until the edit ends. Argument is the time (or date and time) the message was sent at, as the conversation window shows it. "/cancel" must remain verbatim!
    std::string notice = formatMessage(_("Editing the message from {}: send it to save the change; Esc or /cancel leaves it as it was."),
                                       linkToMessage(m_data.purpleAccount, chatId, messageId, formatMessageTime(date)));
    if (conv && beginEntryEdit(conv, {chatId, messageId, isCaption, html, number}, html, notice, editCancelled))
        return;

    // Not tied to the connection: the account is found again once the user answers
    auto *request = new MessageRequest{purple_account_get_username(m_data.purpleAccount), chatId, messageId, isCaption,
                                       number};
    auto  edited  = [](void *data, const char *text) {
        std::unique_ptr<MessageRequest> request(static_cast<MessageRequest *>(data));
        PurpleTdClient *client = findConnected(request->accountName.c_str());
        if (client) {
            // Plain text, from the dialog, as HTML, its placeholders and all
            gchar      *escaped = g_markup_escape_text(text ? text : "", -1);
            std::string html    = escaped;
            g_free(escaped);
            for (size_t newline = html.find('\n'); newline != std::string::npos; newline = html.find('\n', newline))
                html.replace(newline, 1, "<br>");
            client->sendEdit(request->chatId, request->messageId, request->flag, request->media, html);
        }
    };
    auto cancelled = [](void *data, const char *) { delete static_cast<MessageRequest *>(data); };
    // TRANSLATOR: Message editing dialog, title
    purple_request_input(nullptr, _("Edit message"),
                         // TRANSLATOR: Message editing dialog, primary content
                         isCaption ? _("New caption of the message") :
                                     // TRANSLATOR: Message editing dialog, primary content
                                     _("New text of the message"),
                         nullptr,
                         text.c_str(), // default value
                         TRUE,         // multiline input
                         FALSE,        // masked input
                         nullptr,
                         // TRANSLATOR: Message editing dialog, alternative is "_Cancel". The underscore marks accelerator keys, they must be different!
                         _("_OK"), G_CALLBACK(+edited),
                         // TRANSLATOR: Message editing dialog, alternative is "_OK". The underscore marks accelerator keys, they must be different!
                         _("_Cancel"), G_CALLBACK(+cancelled),
                         m_data.purpleAccount,
                         nullptr, // buddy
                         nullptr, // conversation
                         request);
}

void PurpleTdClient::cancelEntryEdit(ChatId chatId)
{
    PurpleConversation *conv = findMessageConversation(m_data, chatId);
    if (conv && endEntryEdit(conv, nullptr))
        showEditCancelled(chatId);
}

void PurpleTdClient::startReply(ChatId chatId, MessageId messageId, const std::string &sender, const std::string &text)
{
    PurpleConversation *conv = findMessageConversation(m_data, chatId);
    if (!conv)
        return;
    // Sent while an edit lasts, the message would be the edit
    cancelEntryEdit(chatId);
    setReplyTarget(conv, std::to_string(messageId.value()), sender, text);
}

void PurpleTdClient::showEditCancelled(ChatId chatId)
{
    PurpleConversation *conv = findMessageConversation(m_data, chatId);
    if (conv)
        // TRANSLATOR: In-chat notification, not logged, once editing a message was given up.
        showEditOutcome(conv, _("The message is left as it was."));
}

void PurpleTdClient::editMessage(ChatId chatId, MessageId messageId,
                                 td::td_api::object_ptr<td::td_api::formattedText> formatted, bool isCaption)
{
    purple_debug_misc(config::pluginId, "Editing the %s of message %" G_GINT64_FORMAT "\n",
                      isCaption ? "caption" : "text", messageId.value());
    td::td_api::object_ptr<td::td_api::Function> request;
    if (isCaption)
        request = td::td_api::make_object<td::td_api::editMessageCaption>(chatId.value(), messageId.value(), nullptr,
                                                                          std::move(formatted), false);
    else {
        auto content = td::td_api::make_object<td::td_api::inputMessageText>();
        content->text_ = std::move(formatted);
        request = td::td_api::make_object<td::td_api::editMessageText>(chatId.value(), messageId.value(), nullptr,
                                                                       std::move(content));
    }
    // The edit comes back as an update, as from any other client
    m_transceiver.sendQuery(std::move(request), [this, chatId](uint64_t, TdObjectPtr object) {
        if (!object || (object->get_id() != td::td_api::message::ID))
            // TRANSLATOR: In-chat error, after a message was edited from its menu; followed by the reason.
            reportMenuError(chatId, _("Cannot edit the message"), object);
    });
}

void PurpleTdClient::showEditRefused(ChatId chatId, const std::string &reason)
{
    // TRANSLATOR: In-chat notification, after an edit Telegram does not allow was sent. The argument is why.
    std::string             notice = formatMessage(_("The message is left as it was: {}"), reason);
    const td::td_api::chat *chat   = m_data.getChat(chatId);
    PurpleConversation     *conv   = findMessageConversation(m_data, chatId);
    if (conv && pidginUiFound())
        showEditOutcome(conv, notice);
    else if (chat)
        showChatNotification(m_data, *chat, notice.c_str(), PURPLE_MESSAGE_ERROR);
}

void PurpleTdClient::sendEdit(ChatId chatId, MessageId messageId, bool isCaption, unsigned media,
                              const std::string &html)
{
    ParsedEdit edit = parseEdit(html.c_str(), m_data);
    if (!media) {
        if (edit.attachments.empty())
            editMessage(chatId, messageId, std::move(edit.text), isCaption);
        else
            // TRANSLATOR: In-chat notification, after "The message is left as it was:", when a placeholder of something pasted was put into a message of text being edited.
            showEditRefused(chatId, _("Telegram adds no picture, video or file to a message of text."));
        return;
    }
    if (edit.attachments.empty()) {
        // TRANSLATOR: In-chat notification, after "The message is left as it was:", when the placeholder of a message's picture, video or file was taken out as it was edited.
        showEditRefused(chatId, _("Telegram takes no picture, video or file out of a message; it can be replaced, or the message deleted."));
        return;
    }
    if (edit.attachments.size() > 1) {
        // TRANSLATOR: In-chat notification, after "The message is left as it was:", when placeholders of more than one thing were put into a message with a picture, video or file being edited.
        showEditRefused(chatId, _("A message holds one picture, video or file, which can be replaced, but no more."));
        return;
    }

    const PlaceholderUse   &use = edit.attachments.front();
    const PastedAttachment &now = *use.attachment;
    // The media it has, as it was, even as a file of the same name: only the caption is edited
    if ((now.number == media) && (use.asFile == (now.kind == AttachmentKind::Document)) &&
        (!use.asFile || (use.name == now.name)))
        editMessage(chatId, messageId, std::move(edit.text), true);
    else
        replaceMedia(chatId, messageId, use,
                     std::shared_ptr<td::td_api::formattedText>(edit.text.release()));
}

void PurpleTdClient::replaceMedia(ChatId chatId, MessageId messageId, const PlaceholderUse &use,
                                  std::shared_ptr<td::td_api::formattedText> caption)
{
    // The media of a message sent, not here yet, is fetched first, to be uploaded anew
    if (use.attachment->path.empty() && use.attachment->fileId) {
        purple_debug_misc(config::pluginId, "Fetching file %d, to replace the media of message %" G_GINT64_FORMAT "\n",
                          (int)use.attachment->fileId, messageId.value());
        auto     download = makeDownloadFile(use.attachment->fileId, OPEN_DOWNLOAD_PRIORITY, true);
        unsigned number   = use.attachment->number;
        m_transceiver.sendQuery(std::move(download), [this, chatId, messageId, number, fetched = use, caption]
                                                     (uint64_t, TdObjectPtr object) {
            const td::td_api::file *file = objectAs<td::td_api::file>(object);
            PastedAttachment *attachment = nullptr;
            for (PastedAttachment &pasted: m_data.pastedAttachments.items)
                if (pasted.number == number)
                    attachment = &pasted;
            if (!attachment || !file || !file->local_ || !file->local_->is_downloading_completed_) {
                reportMenuError(chatId, _("Cannot edit the message"), object);
                return;
            }
            attachment->path = file->local_->path_;
            replaceMedia(chatId, messageId, fetched, caption);
        });
        return;
    }

    std::string uploadPath = getUploadPath(m_data.pastedAttachments, use);
    if (uploadPath.empty()) {
        // TRANSLATOR: In-chat notification, after "The message is left as it was:". The arguments are a pasted file's placeholder, such as [report.pdf#3], and where the file was.
        showEditRefused(chatId, formatMessage(_("{0} is gone from {1}."),
                                              {use.attachment->placeholder(), use.attachment->path}));
        return;
    }
    purple_debug_misc(config::pluginId, "Replacing the media of message %" G_GINT64_FORMAT "\n", messageId.value());
    auto request = td::td_api::make_object<td::td_api::editMessageMedia>();
    request->chat_id_    = chatId.value();
    request->message_id_ = messageId.value();
    auto text = td::td_api::make_object<td::td_api::formattedText>();
    if (caption) {
        text->text_     = caption->text_;
        text->entities_ = std::move(caption->entities_);
    }
    request->input_message_content_ = makeAttachmentContent(use, uploadPath, std::move(text));
    // The edit comes back as an update, as from any other client
    m_transceiver.sendQuery(std::move(request), [this, chatId](uint64_t, TdObjectPtr object) {
        if (!object || (object->get_id() != td::td_api::message::ID))
            reportMenuError(chatId, _("Cannot edit the message"), object);
    });
}

// Our own standing in a group, if it is one
static const td::td_api::ChatMemberStatus *getOwnStatus(const TdAccountData &account, const td::td_api::chat &chat,
                                                        bool &isChannel)
{
    isChannel = false;
    if (getBasicGroupId(chat).valid()) {
        const td::td_api::basicGroup *group = account.getBasicGroup(getBasicGroupId(chat));
        return group ? group->status_.get() : nullptr;
    }
    if (getSupergroupId(chat).valid()) {
        const td::td_api::supergroup *group = account.getSupergroup(getSupergroupId(chat));
        isChannel = group && group->is_channel_;
        return group ? group->status_.get() : nullptr;
    }
    return nullptr;
}

// Whether members may send anything at all: a group taking photos but no text is still offered,
// for a photo to be forwarded there
static bool canSendAnything(const td::td_api::chatPermissions &permissions)
{
    return permissions.can_send_basic_messages_ || permissions.can_send_audios_ ||
           permissions.can_send_documents_ || permissions.can_send_photos_ || permissions.can_send_videos_ ||
           permissions.can_send_video_notes_ || permissions.can_send_voice_notes_ ||
           permissions.can_send_polls_ || permissions.can_send_other_messages_;
}

// Whether we may post in the chat: not in others' channels, nor in groups we have left or may not
// write in; where it is not known, it is offered, and Telegram is left to say
static bool canPostTo(const TdAccountData &account, const td::td_api::chat &chat)
{
    bool isChannel;
    const td::td_api::ChatMemberStatus *status = getOwnStatus(account, chat, isChannel);
    if (!status)
        return true;
    switch (status->get_id()) {
    case td::td_api::chatMemberStatusCreator::ID:
        return true;
    case td::td_api::chatMemberStatusAdministrator::ID: {
        const auto &admin = static_cast<const td::td_api::chatMemberStatusAdministrator &>(*status);
        return !isChannel || (admin.rights_ && admin.rights_->can_post_messages_);
    }
    case td::td_api::chatMemberStatusRestricted::ID: {
        const auto &restricted = static_cast<const td::td_api::chatMemberStatusRestricted &>(*status);
        return restricted.is_member_ && restricted.permissions_ && canSendAnything(*restricted.permissions_);
    }
    case td::td_api::chatMemberStatusMember::ID:
        return !isChannel && (!chat.permissions_ || canSendAnything(*chat.permissions_));
    default:
        return false;
    }
}

// A group's members, as the phone app shows them under its name: the first few by name, ourselves
// last, and how many more; nothing for channels, whose readers are not shown
static std::string getMembersText(const TdAccountData &account, const td::td_api::chat &chat, const char *ownPhone)
{
    const std::vector<td::td_api::object_ptr<td::td_api::chatMember>> *members = nullptr;
    int32_t count = 0;
    if (getBasicGroupId(chat).valid()) {
        const td::td_api::basicGroupFullInfo *info = account.getBasicGroupInfo(getBasicGroupId(chat));
        const td::td_api::basicGroup *group = account.getBasicGroup(getBasicGroupId(chat));
        members = info ? &info->members_ : nullptr;
        count   = group ? group->member_count_ : 0;
    } else if (getSupergroupId(chat).valid()) {
        const td::td_api::supergroup *group = account.getSupergroup(getSupergroupId(chat));
        if (!group || group->is_channel_)
            return std::string();
        const td::td_api::chatMembers *known = account.getSupergroupMembers(getSupergroupId(chat));
        members = known ? &known->members_ : nullptr;
        count   = group->member_count_;
    } else
        return std::string();

    const size_t             MAX_NAMED = 5;
    std::vector<std::string> names;
    size_t                   listed = 0;
    bool                     self   = false;
    for (size_t i = 0; members && (i < members->size()); i++) {
        const auto &member = (*members)[i];
        if (!member || !isGroupMember(member->status_))
            continue;
        const td::td_api::user *user = account.getUser(getUserId(*member));
        if (!user || (user->type_ && (user->type_->get_id() == td::td_api::userTypeDeleted::ID)))
            continue;
        listed++;
        if (ownPhone && !strcmp(getCanonicalPhoneNumber(user->phone_number_.c_str()), ownPhone))
            self = true;
        else
            names.push_back(account.getDisplayName(*user));
    }
    // In order, as WhatsApp's are, the first few
    std::sort(names.begin(), names.end(), [](const std::string &a, const std::string &b) {
        return g_utf8_collate(a.c_str(), b.c_str()) < 0;
    });
    if (names.size() > MAX_NAMED)
        names.resize(MAX_NAMED);
    if (self)
        // TRANSLATOR: Ourselves, last among a group's members, as listed under its name in the dialog asking where to forward a message to.
        names.push_back(_("You"));
    size_t more = std::max(size_t(std::max(count, 0)), listed) - names.size();
    std::string text;
    for (const std::string &name: names)
        text += (text.empty() ? "" : ", ") + name;
    if (more == 0)
        return text;
    if (text.empty())
        // TRANSLATOR: Under a group's name in the dialog asking where to forward a message to, when its members are not known by name. Argument: how many there are.
        return formatMessage(_("Members: {}"), std::to_string(more));
    // TRANSLATOR: Under a group's name in the dialog asking where to forward a message to. Arguments: some of its members by name, and how many others there are.
    return formatMessage(_("{0} and {1} more"), {text, std::to_string(more)});
}

// Whether entering the account's chat only opens its window, as on WhatsApp, Google Chat, Discord
// and Telegram, where one is a member already: on IRC or XMPP it joins the room before everyone,
// and stays in it
static bool entersLocally(PurpleAccount *account)
{
    static const char *const local[] = {config::pluginId, "prpl-hehoe-whatsmeow", "prpl-googlechat",
                                         "prpl-hangouts", "prpl-eionrobb-discord", "prpl-facebook"};
    for (const char *id: local)
        if (!strcmp(purple_account_get_protocol_id(account), id))
            return true;
    return false;
}

// A chat's conversation, if open and not left
static PurpleConversation *findOpenChat(PurpleAccount *account, const char *name)
{
    PurpleConversation *conv = purple_find_conversation_with_account(PURPLE_CONV_TYPE_CHAT, name, account);
    return (conv && !purple_conv_chat_has_left(purple_conversation_get_chat_data(conv))) ? conv : nullptr;
}

static bool isChatOpen(PurpleAccount *account, const char *name)
{
    return findOpenChat(account, name) != nullptr;
}

// A buddy list chat's name, as its protocol names its conversation
static std::string getBlistChatName(PurpleAccount *account, GHashTable *components)
{
    if (isOurAccount(account)) {
        const char *name = getChatName(components);
        return name ? name : "";
    }
    PurpleConnection         *gc   = purple_account_get_connection(account);
    PurplePlugin             *prpl = gc ? purple_connection_get_prpl(gc) : nullptr;
    PurplePluginProtocolInfo *info = prpl ? PURPLE_PLUGIN_PROTOCOL_INFO(prpl) : nullptr;
    if (!info || !info->get_chat_name || !components)
        return std::string();
    char       *name   = info->get_chat_name(components);
    std::string result = name ? name : "";
    g_free(name);
    return result;
}

// The account's protocol as its plugin names it, as "WhatsApp"
static std::string getProtocolName(PurpleAccount *account)
{
    PurpleConnection *gc   = purple_account_get_connection(account);
    PurplePlugin     *prpl = gc ? purple_connection_get_prpl(gc) : nullptr;
    const char       *name = prpl ? purple_plugin_get_name(prpl) : nullptr;
    return name ? name : "";
}

std::vector<PurpleTdClient::ForwardDestination> PurpleTdClient::getForwardDestinations(PurpleAccount *from)
{
    std::vector<ForwardDestination> result;
    std::set<std::tuple<PurpleAccount *, bool, std::string>> added;
    auto add = [&result, &added, from](PurpleAccount *account, bool isChat, const char *name,
                                       const char *alias) -> ForwardDestination * {
        if (!account || !purple_account_is_connected(account) || !name || !*name ||
            !added.insert(std::make_tuple(account, isChat, std::string(name))).second)
            return nullptr;
        ForwardDestination to;
        to.accountName = purple_account_get_username(account);
        to.protocolId  = purple_account_get_protocol_id(account);
        to.isChat      = isChat;
        to.name        = name;
        to.label       = (alias && *alias) ? alias : name;
        if (account != from) {
            std::string protocol = getProtocolName(account);
            to.label = protocol.empty() ?
                       // TRANSLATOR: A destination a message may be forwarded to, of another account whose protocol has no name. Arguments: the buddy's or chat's name, and the account's.
                       formatMessage(_("{} ({})"), {to.label, to.accountName}) :
                       // TRANSLATOR: A destination a message may be forwarded to, of another account. Arguments: the buddy's or chat's name, the account's protocol, as "WhatsApp", and the account's name.
                       formatMessage(_("{0} ({1}: {2})"), {to.label, protocol, to.accountName});
        }
        // Telegram's chats are told by what Telegram has of them: left out where we cannot post,
        // groups shown with their members
        PurpleTdClient *client = isChat && isOurAccount(account) ? findConnected(to.accountName.c_str()) : nullptr;
        const td::td_api::chat *chat = client ? client->m_data.getChat(getTdlibChatId(name)) : nullptr;
        if (chat) {
            if (!canPostTo(client->m_data, *chat))
                return nullptr;
            to.details = getMembersText(client->m_data, *chat, getCanonicalPhoneNumber(to.accountName.c_str()));
        }
        result.push_back(std::move(to));
        return &result.back();
    };

    // The buddy list's buddies and chats, of every connected account, a closed chat entered first,
    // its components kept for it; then the chats open
    for (PurpleBlistNode *group = purple_blist_get_root(); group; group = purple_blist_node_get_sibling_next(group))
        for (PurpleBlistNode *node = purple_blist_node_get_first_child(group); node;
             node = purple_blist_node_get_sibling_next(node))
        {
            if (PURPLE_BLIST_NODE_IS_CHAT(node)) {
                PurpleChat    *chat       = PURPLE_CHAT(node);
                PurpleAccount *account    = purple_chat_get_account(chat);
                GHashTable    *components = purple_chat_get_components(chat);
                std::string    name       = getBlistChatName(account, components);
                ForwardDestination *to = name.empty() ? nullptr :
                                         add(account, true, name.c_str(), purple_chat_get_name(chat));
                if (!to || !components)
                    continue;
                if (to->details.empty() && !entersLocally(account) && !isChatOpen(account, name.c_str()))
                    // Picked deliberately, it is joined, as anyone posting there must be: said, so that it is
                    // TRANSLATOR: Under a chat's name in the dialog asking where to forward a message to, of a protocol such as IRC where entering a chat joins its room before everyone.
                    to->details = _("Not joined: forwarding joins the room");
                GHashTableIter iter;
                gpointer       key, value;
                g_hash_table_iter_init(&iter, components);
                while (g_hash_table_iter_next(&iter, &key, &value))
                    if (key && value)
                        to->components[static_cast<const char *>(key)] = static_cast<const char *>(value);
            } else if (PURPLE_BLIST_NODE_IS_CONTACT(node))
                for (PurpleBlistNode *buddyNode = purple_blist_node_get_first_child(node); buddyNode;
                     buddyNode = purple_blist_node_get_sibling_next(buddyNode))
                    if (PURPLE_BLIST_NODE_IS_BUDDY(buddyNode)) {
                        PurpleBuddy *buddy = PURPLE_BUDDY(buddyNode);
                        add(purple_buddy_get_account(buddy), false, purple_buddy_get_name(buddy),
                            purple_buddy_get_alias(buddy));
                    }
        }
    for (GList *item = purple_get_chats(); item; item = item->next) {
        PurpleConversation *conv = static_cast<PurpleConversation *>(item->data);
        if (!isOurConversation(conv))
            add(purple_conversation_get_account(conv), true, purple_conversation_get_name(conv),
                purple_conversation_get_title(conv));
    }
    makeForwardLabelsUnique(result);
    std::sort(result.begin(), result.end(), [](const ForwardDestination &a, const ForwardDestination &b) {
        return g_utf8_collate(a.label.c_str(), b.label.c_str()) < 0;
    });
    return result;
}

void PurpleTdClient::makeForwardLabelsUnique(std::vector<ForwardDestination> &destinations)
{
    // Two buddies may go by the same alias, or two accounts of the same name be of different
    // protocols: those are told apart by their names, then by their protocols, and any still alike,
    // as a buddy and a chat of the same name, by their numbers, for a label to name one destination
    // only, as libpurple's list tells its items apart by their labels
    auto disambiguate = [&destinations](std::string ForwardDestination::*more) {
        std::map<std::string, unsigned> counts;
        for (const ForwardDestination &to: destinations)
            counts[to.label]++;
        for (ForwardDestination &to: destinations)
            if (counts[to.label] > 1)
                // TRANSLATOR: A destination a message may be forwarded to, whose name alone would be the same as another's. Arguments: its name as offered, then what tells it apart.
                to.label = formatMessage(_("{} [{}]"), {to.label, to.*more});
    };
    disambiguate(&ForwardDestination::name);
    disambiguate(&ForwardDestination::protocolId);
    // A number skips the labels already taken, as a name may look like a label numbered
    std::map<std::string, unsigned> counts, numbers;
    std::set<std::string>           taken;
    for (const ForwardDestination &to: destinations) {
        counts[to.label]++;
        taken.insert(to.label);
    }
    for (ForwardDestination &to: destinations)
        if (counts[to.label] > 1) {
            std::string label;
            do
                label = formatMessage(_("{} [{}]"), {to.label, std::to_string(++numbers[to.label])});
            while (taken.count(label));
            taken.insert(label);
            to.label = label;
        }
}

namespace {
struct ForwardRequest {
    std::string                                  accountName;
    ChatId                                       chatId;
    MessageId                                    messageId;
    std::vector<PurpleTdClient::ForwardDestination> destinations;
};
}

void PurpleTdClient::askForwardMessage(ChatId chatId, MessageId messageId)
{
    askForwardMessage(chatId, messageId, getForwardDestinations(m_account));
}

void PurpleTdClient::askForwardMessage(ChatId chatId, MessageId messageId,
                                       std::vector<ForwardDestination> destinations)
{
    const td::td_api::chat *chat = m_data.getChat(chatId);
    if (destinations.empty()) {
        if (chat)
            // TRANSLATOR: In-chat error message, when the buddy list offers nowhere to forward a message to.
            showChatNotification(m_data, *chat, _("Nowhere to forward the message to: the buddy list is empty."));
        return;
    }
    std::string accountName = purple_account_get_username(m_data.purpleAccount);

    // Pidgin's dialog searches the list; elsewhere, the list is as libpurple shows it
    std::vector<ListItem> items;
    for (const ForwardDestination &to: destinations)
        items.push_back({to.label, to.details, purple_accounts_find(to.accountName.c_str(), to.protocolId.c_str())});
    // TRANSLATOR: Title of the dialog asking where to forward a message to.
    if (chooseFromList(_("Forward the message"),
                       // TRANSLATOR: Prompt of the dialog asking where to forward a message to; typing in its field searches the list, and ticking several forwards it to each.
                       _("To whom, or to which chats? Tick several to forward it to each."), items,
                       [accountName, chatId, messageId, destinations](const std::vector<int> &indices) {
                           PurpleTdClient *client = findConnected(accountName.c_str());
                           for (int index: indices)
                               if (client && (index >= 0) && (static_cast<size_t>(index) < destinations.size()))
                                   client->forwardMessage(chatId, messageId, destinations[index]);
                       }))
        return;

    auto *request = new ForwardRequest{accountName, chatId, messageId, std::move(destinations)};
    PurpleRequestFields     *fields = purple_request_fields_new();
    PurpleRequestFieldGroup *group  = purple_request_field_group_new(nullptr);
    // TRANSLATOR: Label of the list of destinations, in the dialog asking where to forward a message to.
    PurpleRequestField      *field  = purple_request_field_list_new("to", _("To"));
    purple_request_field_list_set_multi_select(field, TRUE);
    for (ForwardDestination &destination: request->destinations)
        purple_request_field_list_add(field, destination.label.c_str(), &destination);
    purple_request_field_group_add_field(group, field);
    purple_request_fields_add_group(fields, group);
    // TRANSLATOR: Title of the dialog asking where to forward a message to.
    purple_request_fields(nullptr, _("Forward the message"),
                          // TRANSLATOR: Prompt of the dialog asking where to forward a message to; several can be chosen, to forward it to each.
                          _("To whom, or to which chats?"), nullptr, fields,
                          // TRANSLATOR: Forward dialog, alternative is "_Cancel". The underscore marks accelerator keys, they must be different!
                          _("_Forward"), G_CALLBACK(forwardDestinationChosen),
                          // TRANSLATOR: Forward dialog, alternative is "_Forward". The underscore marks accelerator keys, they must be different!
                          _("_Cancel"), G_CALLBACK(forwardDestinationCancelled),
                          m_data.purpleAccount, nullptr, nullptr, request);
}

void PurpleTdClient::forwardDestinationChosen(void *data, PurpleRequestFields *fields)
{
    std::unique_ptr<ForwardRequest> request(static_cast<ForwardRequest *>(data));
    PurpleRequestField *field    = purple_request_fields_get_field(fields, "to");
    GList              *selected = field ? purple_request_field_list_get_selected(field) : nullptr;
    PurpleTdClient     *client   = findConnected(request->accountName.c_str());
    if (!client || !selected)
        return;
    for (; selected; selected = selected->next) {
        const char *label = static_cast<const char *>(selected->data);
        const auto *to    = label ? static_cast<const ForwardDestination *>(purple_request_field_list_get_data(field, label))
                                  : nullptr;
        if (to)
            client->forwardMessage(request->chatId, request->messageId, *to);
    }
}

void PurpleTdClient::forwardDestinationCancelled(void *data, PurpleRequestFields *)
{
    delete static_cast<ForwardRequest *>(data);
}

void PurpleTdClient::showForwardFailure(ChatId chatId, const std::string &label, const std::string &reason)
{
    const td::td_api::chat *chat = m_data.getChat(chatId);
    if (chat)
        // TRANSLATOR: In-chat error message. Arguments: where the message was to go, and what went wrong.
        showChatNotification(m_data, *chat, formatMessage(_("The message was not forwarded to {}: {}"),
                                                          {escapeForDisplay(label), escapeForDisplay(reason)}).c_str(),
                             PURPLE_MESSAGE_ERROR);
}

void PurpleTdClient::forwardMessage(ChatId chatId, MessageId linkedId, const ForwardDestination &to)
{
    MessageId messageId = m_data.getSentMessageId(chatId, linkedId);
    purple_debug_misc(config::pluginId, "Forwarding message %" G_GINT64_FORMAT " to %s of %s\n",
                      messageId.value(), to.name.c_str(), to.accountName.c_str());
    if ((to.accountName != purple_account_get_username(m_data.purpleAccount)) || (to.protocolId != config::pluginId)) {
        // The message as it is, to be re-told
        auto request = makeGetMessage(chatId, messageId);
        m_transceiver.sendQuery(std::move(request), [this, chatId, messageId, to](uint64_t, TdObjectPtr object) {
            forwardElsewhere(chatId, messageId, to, std::move(object));
        });
        return;
    }

    if (to.isChat) {
        forwardToChat(chatId, messageId, getTdlibChatId(to.name.c_str()), to.label);
        return;
    }
    std::vector<const td::td_api::user *> users = getUsersByPurpleName(to.name.c_str(), m_data, nullptr);
    if (users.size() != 1) {
        // TRANSLATOR: In-chat error message, the reason a message was not forwarded.
        showForwardFailure(chatId, to.label, _("no such user"));
        return;
    }
    const td::td_api::chat *privateChat = m_data.getPrivateChatByUserId(getId(*users[0]));
    if (privateChat) {
        forwardToChat(chatId, messageId, getId(*privateChat), to.label);
        return;
    }
    // Never written to: Telegram makes the chat first
    auto createChat = makeCreatePrivateChat(users[0]->id_);
    m_transceiver.sendQuery(std::move(createChat), [this, chatId, messageId, label = to.label](uint64_t, TdObjectPtr object) {
        if (object && (object->get_id() == td::td_api::chat::ID))
            forwardToChat(chatId, messageId, getId(static_cast<const td::td_api::chat &>(*object)), label);
        else
            showForwardFailure(chatId, label, getDisplayedError(object));
    });
}

void PurpleTdClient::forwardToChat(ChatId chatId, MessageId messageId, ChatId toChatId, const std::string &label)
{
    if (!toChatId.valid()) {
        // TRANSLATOR: In-chat error message, the reason a message was not forwarded.
        showForwardFailure(chatId, label, _("no such chat"));
        return;
    }
    auto request = td::td_api::make_object<td::td_api::forwardMessages>();
    request->chat_id_      = toChatId.value();
    request->from_chat_id_ = chatId.value();
    request->message_ids_.push_back(messageId.value());
    m_transceiver.sendQuery(std::move(request), [this, chatId, label](uint64_t, TdObjectPtr object) {
        // A message that cannot be forwarded comes back as null
        const auto *sent = objectAs<td::td_api::messages>(object);
        if (!sent)
            showForwardFailure(chatId, label, getDisplayedError(object));
        else if ((sent->messages_.size() != 1) || !sent->messages_[0])
            // TRANSLATOR: In-chat error message, the reason a message was not forwarded.
            showForwardFailure(chatId, label, _("Telegram did not forward it"));
    });
}

// Whether the account's protocol can send a file to the buddy, or into the chat where one is given
static bool canSendFile(PurpleAccount *account, const char *who, PurpleConversation *chat)
{
    PurpleConnection *gc   = purple_account_get_connection(account);
    PurplePlugin     *prpl = gc ? purple_connection_get_prpl(gc) : nullptr;
    if (!prpl)
        return false;
    PurplePluginProtocolInfo *info = PURPLE_PLUGIN_PROTOCOL_INFO(prpl);
    if (!info)
        return false;
    if (!chat)
        return info->send_file && (!info->can_receive_file || info->can_receive_file(gc, who));
#if PURPLE_VERSION_CHECK(2,14,0)
    if (!PURPLE_PROTOCOL_PLUGIN_HAS_FUNC(info, chat_send_file) || !info->chat_send_file)
        return false;
    return !PURPLE_PROTOCOL_PLUGIN_HAS_FUNC(info, chat_can_receive_file) || !info->chat_can_receive_file ||
           info->chat_can_receive_file(gc, purple_conv_chat_get_id(purple_conversation_get_chat_data(chat)));
#else
    // Files into chats came with libpurple 2.14
    return false;
#endif
}

// Forwards waiting for the chats they go to to be entered
namespace {
struct EnteringChat {
    std::string                         source;  // our account's name
    ChatId                              chatId;
    MessageId                           messageId;
    PurpleTdClient::ForwardDestination  to;
    PurpleAccount                      *account; // the chat's
    std::shared_ptr<td::td_api::object_ptr<td::td_api::Object>> message;
    guint                               timeout; // or, once entered, the idle callback sending it
    bool                                entered = false;
};
}
static std::list<EnteringChat> g_enteringChats;
static const unsigned           ENTERING_SECONDS = 60;

gboolean PurpleTdClient::enteringTimedOut(gpointer data)
{
    auto it = std::find_if(g_enteringChats.begin(), g_enteringChats.end(),
                           [data](const EnteringChat &entering) { return &entering == data; });
    if (it == g_enteringChats.end())
        return FALSE;
    EnteringChat entering = std::move(*it);
    g_enteringChats.erase(it);
    PurpleTdClient *client = findConnected(entering.source.c_str());
    if (client)
        // TRANSLATOR: In-chat error message, the reason a message was not forwarded to another account's chat.
        client->showForwardFailure(entering.chatId, entering.to.label, _("the chat could not be entered"));
    return FALSE;
}

void PurpleTdClient::enterChat(ChatId chatId, MessageId messageId, const ForwardDestination &to, PurpleAccount *account,
                               TdObjectPtr object)
{
    g_enteringChats.push_back({purple_account_get_username(m_account), chatId, messageId, to, account,
                               std::make_shared<TdObjectPtr>(std::move(object)), 0});
    g_enteringChats.back().timeout = g_timeout_add_seconds(ENTERING_SECONDS, &PurpleTdClient::enteringTimedOut,
                                                           &g_enteringChats.back());
    purple_debug_misc(config::pluginId, "Entering %s of %s, to forward message %" G_GINT64_FORMAT " there\n",
                      to.name.c_str(), to.accountName.c_str(), messageId.value());
    GHashTable *components = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    for (const auto &component: to.components)
        g_hash_table_insert(components, g_strdup(component.first.c_str()), g_strdup(component.second.c_str()));
    serv_join_chat(purple_account_get_connection(account), components);
    g_hash_table_destroy(components);
}

// A chat entered: the forwards waiting for it are sent. Its name is compared as the protocol
// normalizes it, as IRC and XMPP fold case; a chat named otherwise is not taken for the one asked
// for, lest the forward go where it was not meant to, and the forward then times out.
static bool sameChatName(PurpleAccount *account, const std::string &wanted, const char *name)
{
    if (!name)
        return false;
    if (wanted == name)
        return true;
    std::string normalized = purple_normalize(account, wanted.c_str());
    return normalized == purple_normalize(account, name);
}

// Sent once the protocol is done with the conversation it has just entered: WhatsApp's, for one,
// is told its group only after "chat-joined", and refuses to send to it until then
gboolean PurpleTdClient::enteredChat(gpointer data)
{
    auto it = std::find_if(g_enteringChats.begin(), g_enteringChats.end(),
                           [data](const EnteringChat &entering) { return &entering == data; });
    if (it == g_enteringChats.end())
        return FALSE;
    EnteringChat entering = std::move(*it);
    g_enteringChats.erase(it);
    PurpleTdClient *client = findConnected(entering.source.c_str());
    if (client)
        client->forwardElsewhere(entering.chatId, entering.messageId, entering.to, std::move(*entering.message));
    return FALSE;
}

void PurpleTdClient::chatJoined(PurpleConversation *conv)
{
    PurpleAccount *account = purple_conversation_get_account(conv);
    const char    *name    = purple_conversation_get_name(conv);
    for (EnteringChat &entering: g_enteringChats)
        if (!entering.entered && (entering.account == account) && sameChatName(account, entering.to.name, name)) {
            g_source_remove(entering.timeout);
            entering.entered = true;
            // Sent to the conversation entered, as its protocol names it
            entering.to.name = name;
            entering.to.components.clear();
            entering.timeout = g_idle_add(&PurpleTdClient::enteredChat, &entering);
        }
}

void PurpleTdClient::forgetEnteringChats()
{
    for (const EnteringChat &entering: g_enteringChats)
        g_source_remove(entering.timeout);
    g_enteringChats.clear();
}

// Into the chat, open; to the buddy, in a conversation opened if need be
static void sendForwardedText(PurpleAccount *account, const PurpleTdClient::ForwardDestination &to,
                              const std::string &html)
{
    if (to.isChat) {
        PurpleConversation *conv = findOpenChat(account, to.name.c_str());
        if (conv)
            purple_conv_chat_send(purple_conversation_get_chat_data(conv), html.c_str());
        return;
    }
    PurpleConversation *conv = purple_find_conversation_with_account(PURPLE_CONV_TYPE_IM, to.name.c_str(), account);
    if (!conv)
        conv = purple_conversation_new(PURPLE_CONV_TYPE_IM, account, to.name.c_str());
    purple_conv_im_send(purple_conversation_get_im_data(conv), html.c_str());
}

void PurpleTdClient::forwardElsewhere(ChatId chatId, MessageId messageId, const ForwardDestination &to,
                                      TdObjectPtr object)
{
    if (!object || (object->get_id() != td::td_api::message::ID)) {
        showForwardFailure(chatId, to.label, getDisplayedError(object));
        return;
    }
    const td::td_api::message &message = static_cast<const td::td_api::message &>(*object);
    PurpleAccount *account = purple_accounts_find(to.accountName.c_str(), to.protocolId.c_str());
    if (!account || !purple_account_is_connected(account)) {
        // TRANSLATOR: In-chat error message, the reason a message was not forwarded to another account's buddy or chat.
        showForwardFailure(chatId, to.label, _("the account is not connected"));
        return;
    }
    // A chat left counts as closed
    PurpleConversation *conv = to.isChat ? findOpenChat(account, to.name.c_str()) :
                               purple_find_conversation_with_account(PURPLE_CONV_TYPE_IM, to.name.c_str(), account);
    if (!conv && to.isChat && to.components.empty()) {
        // TRANSLATOR: In-chat error message, the reason a message was not forwarded to another account's chat.
        showForwardFailure(chatId, to.label, _("the chat is no longer open"));
        return;
    }
    if (!conv && to.isChat) {
        // Closed: entered first, then sent to, as it is told joined
        enterChat(chatId, messageId, to, account, std::move(object));
        return;
    }

    // Said to come from whom it came from: the original sender of a forward, otherwise its sender,
    // or its channel
    const td::td_api::chat *chat = m_data.getChat(chatId);
    std::string source;
    if (message.forward_info_)
        source = getForwardSource(*message.forward_info_, m_data);
    if (source.empty()) {
        UserId senderId = getSenderUserId(message);
        if (senderId.valid())
            source = m_data.getDisplayName(senderId);
        else if (chat)
            source = chat->title_;
    }
    bool isCaption, hasFile = false, picture = false;
    const td::td_api::formattedText *text = getEditableText(message, isCaption);
    if (message.content_)
        getMessageFileKind(*message.content_, hasFile, picture);
    if ((!text || text->text_.empty()) && !hasFile) {
        // TRANSLATOR: In-chat error message, the reason a message, such as a location or a poll, was not forwarded to another account's buddy or chat.
        showForwardFailure(chatId, to.label, _("it has neither text nor a file"));
        return;
    }
    // TRANSLATOR: In-chat notification of forward. Argument will be a username. Please preserve the HTML.
    std::string html = formatMessage(_("<b>Forwarded from {}:</b>"), escapeForDisplay(source));
    if (text && !text->text_.empty())
        html += "\n" + getMessageText(*text, nullptr, true);
    if (!hasFile) {
        sendForwardedText(account, to, html);
        return;
    }
    // The text and the file go together, or neither: the text only once the file is there to follow it
    if (!canSendFile(account, to.name.c_str(), to.isChat ? conv : nullptr)) {
        // TRANSLATOR: In-chat error message, the reason a message with a file was not forwarded to another account's buddy or chat.
        showForwardFailure(chatId, to.label, _("files cannot be sent there"));
        return;
    }
    fetchMessageFile(chatId, messageId, std::string(),
        [this, chatId, to, html](const std::string &path, const std::string &, bool, const std::string &error) {
            PurpleAccount *account = purple_accounts_find(to.accountName.c_str(), to.protocolId.c_str());
            if (path.empty() || !account || !purple_account_is_connected(account)) {
                showForwardFailure(chatId, to.label, path.empty() ? error : _("the account is not connected"));
                return;
            }
            // Left while the file was fetched, it is not entered again
            PurpleConversation *conv = to.isChat ? findOpenChat(account, to.name.c_str()) : nullptr;
            if (to.isChat && !conv) {
                // TRANSLATOR: In-chat error message, the reason a message was not forwarded to another account's chat.
                showForwardFailure(chatId, to.label, _("the chat is no longer open"));
                return;
            }
            sendForwardedText(account, to, html);
            PurpleConnection *gc = purple_account_get_connection(account);
            purple_debug_misc(config::pluginId, "Sending %s to %s of %s\n", path.c_str(), to.name.c_str(),
                              to.accountName.c_str());
            if (!conv)
                serv_send_file(gc, to.name.c_str(), path.c_str());
#if PURPLE_VERSION_CHECK(2,14,0)
            else
                serv_chat_send_file(gc, purple_conv_chat_get_id(purple_conversation_get_chat_data(conv)), path.c_str());
#endif
        });
}

static const char WIPE_FIELD[] = "wipe";

void PurpleTdClient::askDeleteMessage(ChatId chatId, MessageId messageId, bool forAll)
{
    auto *request = new MessageRequest{purple_account_get_username(m_data.purpleAccount), chatId, messageId, forAll};
    auto  confirmed = [](void *data, PurpleRequestFields *fields) {
        std::unique_ptr<MessageRequest> request(static_cast<MessageRequest *>(data));
        PurpleTdClient *client = findConnected(request->accountName.c_str());
        if (client)
            client->deleteMessage(request->chatId, request->messageId, request->flag,
                                  purple_request_fields_get_bool(fields, WIPE_FIELD) ? WipeChoice::Wipe
                                                                                     : WipeChoice::Keep);
    };
    auto cancelled = [](void *data, PurpleRequestFields *) { delete static_cast<MessageRequest *>(data); };
    // TRANSLATOR: Message deletion dialog, title
    const char *title = _("Delete message");
    const char *question = forAll ?
                           // TRANSLATOR: Message deletion dialog, primary content
                           _("Delete the message for everyone in the chat?") :
                           // TRANSLATOR: Message deletion dialog, primary content
                           _("Delete the message for yourself only?");
    // TRANSLATOR: Message deletion dialog, secondary content
    const char *warning = _("This cannot be undone.");
    // TRANSLATOR: Message deletion dialog, alternative is "_Cancel". The underscore marks accelerator keys, they must be different!
    const char *deleteLabel = _("_Delete");
    // TRANSLATOR: Message deletion dialog, alternative is "_Delete". The underscore marks accelerator keys, they must be different!
    const char *cancelLabel = _("_Cancel");
    // A stray Enter must delete nothing. libpurple's dialogs with fields have OK for their default:
    // where that cannot be changed, one without the check box, the message wiped as the settings say.
    if (!canDefaultToCancel()) {
        auto confirmedAsSet = [](void *data, int) {
            std::unique_ptr<MessageRequest> request(static_cast<MessageRequest *>(data));
            PurpleTdClient *client = findConnected(request->accountName.c_str());
            if (client)
                client->deleteMessage(request->chatId, request->messageId, request->flag);
        };
        auto dismissed = [](void *data, int) { delete static_cast<MessageRequest *>(data); };
        enum { DEFAULT_CANCEL = 1, BUTTONS = 2 };
        purple_request_action(nullptr, title, question, warning, DEFAULT_CANCEL, m_data.purpleAccount, nullptr,
                              nullptr, request, BUTTONS, deleteLabel, PURPLE_CALLBACK(+confirmedAsSet),
                              cancelLabel, PURPLE_CALLBACK(+dismissed));
        return;
    }
    // Ticked as the chat's setting has it, for whoever sent the message
    const td::td_api::chat *chat = m_data.getChat(chatId);
    bool wipe = wipesDeletedMessages(m_data.purpleAccount, chat ? findChatBlistNode(m_data, *chat) : nullptr,
                                     !chat || isOwnMessage(m_data, *chat, messageId));
    PurpleRequestFields     *fields = purple_request_fields_new();
    PurpleRequestFieldGroup *group  = purple_request_field_group_new(nullptr);
    // TRANSLATOR: Message deletion dialog, check box: the message's text is overwritten with blanks in Pidgin's log too, once deleted.
    purple_request_field_group_add_field(group, purple_request_field_bool_new(WIPE_FIELD, _("Wipe it from the log too"),
                                                                             wipe));
    purple_request_fields_add_group(fields, group);
    purple_request_fields(nullptr, title, question, warning, fields, deleteLabel, G_CALLBACK(+confirmed),
                          cancelLabel, G_CALLBACK(+cancelled), m_data.purpleAccount, nullptr, nullptr, request);
    defaultToCancel();
}

void PurpleTdClient::deleteMessage(ChatId chatId, MessageId messageId, bool forAll, WipeChoice wipe)
{
    purple_debug_misc(config::pluginId, "Deleting message %" G_GINT64_FORMAT " for %s\n", messageId.value(),
                      forAll ? "everyone" : "self");
    auto request = td::td_api::make_object<td::td_api::deleteMessages>();
    request->chat_id_ = chatId.value();
    request->message_ids_.push_back(messageId.value());
    request->revoke_ = forAll;
    // The deletion comes back as an update, as from any other client, but its notice names us
    unsigned deletion = m_data.addDeletionHere(chatId, messageId, wipe);
    m_transceiver.sendQuery(std::move(request), [this, chatId, messageId, deletion](uint64_t, TdObjectPtr object) {
        if (!object || (object->get_id() != td::td_api::ok::ID)) {
            // Not deleted after all: if it is later, it is not by us, unless asked for again since
            m_data.removeDeletionHere(chatId, messageId, deletion);
            // TRANSLATOR: In-chat error, after a message was deleted from its menu; followed by the reason.
            reportMenuError(chatId, _("Cannot delete the message"), object);
        }
    });
}

void PurpleTdClient::fetchMessageFileResponse(ChatId chatId, const std::string &variant, bool wantPicture,
                                              FileFetched fetched, const LinkProgressRef &progress, TdObjectPtr object)
{
    const td::td_api::chat *chat = m_data.getChat(chatId);
    if (!chat || !object || (object->get_id() != td::td_api::message::ID)) {
        fetched(std::string(), std::string(), false, getDisplayedError(object));
        return;
    }

    IncomingMessage fullMessage;
    makeFullMessage(*chat, td::move_tl_object_as<td::td_api::message>(object), fullMessage, m_data);
    FileInfo fileInfo;
    getFileFromMessage(fullMessage, fileInfo);
    // One of the sizes of a photo or video, where the link names one; a photo opened, rather than
    // shown, in its biggest size otherwise
    if (!variant.empty()) {
        fileInfo.file = fullMessage.message->content_ ?
                        findMediaVariant(*fullMessage.message->content_, variant, fileInfo.description) : nullptr;
    } else if (fullMessage.message->content_ &&
               (fullMessage.message->content_->get_id() == td::td_api::messagePhoto::ID)) {
        const auto &photo = static_cast<const td::td_api::messagePhoto &>(*fullMessage.message->content_);
        const td::td_api::file *biggest = photo.photo_ ? findBiggestPhotoSize(*photo.photo_) : nullptr;
        if (biggest)
            fileInfo.file = biggest;
    }
    // An animated sticker's own file is Telegram's gzipped Lottie, which no desktop program opens:
    // its picture instead, as the thumbnail Telegram makes of it
    bool        stickerPicture = false;
    std::string original;
    int64_t     originalSize = 0;
    int32_t     originalId   = 0;
    if (wantPicture && variant.empty() && fullMessage.message->content_ &&
        (fullMessage.message->content_->get_id() == td::td_api::messageSticker::ID)) {
        const auto &message = static_cast<const td::td_api::messageSticker &>(*fullMessage.message->content_);
        const td::td_api::sticker *sticker = message.sticker_.get();
        // Taken out of the sticker into the message's own, as it was made
        if (sticker && sticker->format_ && (sticker->format_->get_id() == td::td_api::stickerFormatTgs::ID) &&
            sticker->thumbnail_ && sticker->thumbnail_->format_ &&
            (sticker->thumbnail_->format_->get_id() != td::td_api::thumbnailFormatTgs::ID) &&
            fullMessage.thumbnail) {
            // The original, where it is here already, if the picture cannot be had
            if (fileInfo.file) {
                originalSize = getFileSize64(*fileInfo.file);
                if (isFileHere(*fileInfo.file))
                    original = fileInfo.file->local_->path_;
                else
                    originalId = fileInfo.file->id_;
            }
            fileInfo.file  = fullMessage.thumbnail.get();
            stickerPicture = true;
        }
    }
    if (!fileInfo.file) {
        // Unlikely error message not worth translating
        // TRANSLATOR: In-chat error message, the reason in "Could not open {0}: {1}".
        fetched(std::string(), fileInfo.description, false, _("no file in the message"));
        return;
    }
    bool hasFile, picture;
    getMessageFileKind(*fullMessage.message->content_, hasFile, picture);
    picture = picture || stickerPicture;

    // What the message says of the file, to check it against: a photo's sizes are JPEG, and of a
    // video's other sizes nothing is said
    ContentParts parts;
    std::string  statedType;
    if (fullMessage.message->content_->get_id() == td::td_api::messagePhoto::ID)
        statedType = "image/jpeg";
    else if (variant.empty() && !stickerPicture && getContentParts(*fullMessage.message->content_, parts) &&
             parts.mimeType)
        statedType = *parts.mimeType;
    MessageId   messageId    = fullMessage.messageInfo.id;
    int64_t     size         = getFileSize64(*fileInfo.file);
    std::string origin       = getFileOrigin(*fullMessage.message, m_data);
    unsigned    replacements = m_data.countFileReplacements(chatId, messageId);
    fetched = [this, chatId, messageId, variant, statedType, size, stickerPicture, originalSize, origin,
               replacements,
               fetched = std::move(fetched)]
              (const std::string &path, const std::string &description, bool picture, const std::string &error) {
        // Replaced while it came, it is not what the message has any more, and not what was clicked
        if (!path.empty() && (m_data.countFileReplacements(chatId, messageId) != replacements)) {
            // TRANSLATOR: In-chat error message, the reason in "Could not open {0}: {1}".
            fetched(std::string(), description, picture, _("the file was replaced meanwhile"));
            return;
        }
        // The sticker's own file, where its picture could not be had, is checked against its own size
        if (!path.empty())
            checkFetchedFile(chatId, messageId, variant, path, statedType,
                             (stickerPicture && !picture) ? originalSize : size, origin);
        fetched(path, description, picture, error);
    };

    if (isFileHere(*fileInfo.file)) {
        fetched(fileInfo.file->local_->path_, fileInfo.description, picture, std::string());
        return;
    }

    if (progress) {
        progress->say(getDownloadingText());
    } else {
        // TRANSLATOR: In-chat notification, appears after a colon (':'). Argument is a file *type*, not a filename.
        std::string notice = formatMessage(_("Downloading {}"), escapeForDisplay(fileInfo.description));
        showChatNotification(m_data, *chat, notice.c_str());
    }

    std::string description = fileInfo.description;
    auto downloadReq = makeDownloadFile(fileInfo.file->id_, OPEN_DOWNLOAD_PRIORITY, true);
    m_transceiver.sendQuery(std::move(downloadReq),
        [this, fetched, description, picture, original, originalId](uint64_t, TdObjectPtr object) {
            const td::td_api::file *file = objectAs<td::td_api::file>(object);
            if (file && file->local_ && file->local_->is_downloading_completed_)
                fetched(file->local_->path_, description, picture, std::string());
            else if (!original.empty())
                fetched(original, description, false, std::string());
            else if (originalId != 0)
                downloadStickerOriginal(originalId, description, fetched);
            else
                fetched(std::string(), description, picture, getDisplayedError(object));
        });
}

// An animated sticker's own file, downloaded where its picture could not be: Telegram's gzipped
// Lottie, which a drop can still take
void PurpleTdClient::downloadStickerOriginal(int32_t fileId, const std::string &description, FileFetched fetched)
{
    m_transceiver.sendQuery(makeDownloadFile(fileId, OPEN_DOWNLOAD_PRIORITY, true),
        [fetched, description](uint64_t, TdObjectPtr object) {
            const td::td_api::file *file = objectAs<td::td_api::file>(object);
            if (file && file->local_ && file->local_->is_downloading_completed_)
                fetched(file->local_->path_, description, false, std::string());
            else
                fetched(std::string(), description, false, getDisplayedError(object));
        });
}

// The kinds of messages a chat's window of information has a tab for, as the phone app has them
enum class MessageKind { Media, Files, Links, Music, Voice, Animations, Count };

static std::string getKindLabel(MessageKind kind)
{
    switch (kind) {
    // TRANSLATOR: Tab of a conversation's window of information, listing its photos and videos.
    case MessageKind::Media:      return _("Photos and videos");
    // TRANSLATOR: Tab of a conversation's window of information, listing its files.
    case MessageKind::Files:      return _("Files");
    // TRANSLATOR: Tab of a conversation's window of information, listing the links sent in it.
    case MessageKind::Links:      return _("Links");
    // TRANSLATOR: Tab of a conversation's window of information, listing its audio files.
    case MessageKind::Music:      return _("Music");
    // TRANSLATOR: Tab of a conversation's window of information, listing its voice and video notes.
    case MessageKind::Voice:      return _("Voice messages");
    // TRANSLATOR: Tab of a conversation's window of information, listing its animations.
    case MessageKind::Animations: return _("GIFs");
    case MessageKind::Count:      break;
    }
    return std::string();
}

static td::td_api::object_ptr<td::td_api::SearchMessagesFilter> makeKindFilter(MessageKind kind)
{
    switch (kind) {
    case MessageKind::Media:      return td::td_api::make_object<td::td_api::searchMessagesFilterPhotoAndVideo>();
    case MessageKind::Files:      return td::td_api::make_object<td::td_api::searchMessagesFilterDocument>();
    case MessageKind::Links:      return td::td_api::make_object<td::td_api::searchMessagesFilterUrl>();
    case MessageKind::Music:      return td::td_api::make_object<td::td_api::searchMessagesFilterAudio>();
    case MessageKind::Voice:      return td::td_api::make_object<td::td_api::searchMessagesFilterVoiceAndVideoNote>();
    case MessageKind::Animations: return td::td_api::make_object<td::td_api::searchMessagesFilterAnimation>();
    case MessageKind::Count:      break;
    }
    return td::td_api::make_object<td::td_api::searchMessagesFilterEmpty>();
}

// As many messages of a kind as a tab lists, the newest
static constexpr int32_t INFO_TAB_MESSAGES = 100;

// What Telegram tells of the group later shows in its window's first tab, if that is open
void PurpleTdClient::refreshGroupInfoTab(const td::td_api::chat &chat)
{
    InfoWindowRef window = findInfoWindow(getInfoWindowKey(purple_account_get_username(m_account), getId(chat)));
    if (isInfoWindowOpen(window))
        setInfoTabText(window, 0, makeGroupInfoText(chat));
}

static std::string getVersionsWindowKey(const std::string &accountName, ChatId chatId, MessageId messageId)
{
    return "versions/" + accountName + "/" + std::to_string(chatId.value()) + "/" +
           std::to_string(messageId.value());
}

bool PurpleTdClient::showMessageVersions(ChatId chatId, MessageId messageId)
{
    const td::td_api::chat *chat = m_data.getChat(chatId);
    PurpleConversation     *conv = chat ? findMessageConversation(m_data, *chat) : nullptr;
    if (!conv || !canShowInfoWindows())
        return false;
    std::vector<MessageVersion> versions = getMessageVersions(m_data, chatId, messageId);
    std::string removedColor, addedColor;
    getChangeColors(conv, removedColor, addedColor);
    std::string html = formatMessageVersions(versions, removedColor, addedColor);
    const ShownMessage *shown = m_data.findShownMessage(chatId, messageId);
    time_t              sent  = shown ? shown->timestamp : versions.empty() ? 0 : versions.front().when;
    // TRANSLATOR: Title of the window of an edited message's versions. Argument is the time (or date and time) the message was sent at, as the conversation window shows it.
    std::string title = formatMessage(_("Versions of the message from {}"), formatMessageTime(sent));
    // TRANSLATOR: The only tab of the window of an edited message's versions, which Pidgin does not show as a tab.
    std::vector<std::string> tabs{_("Versions")};
    std::string              key = getVersionsWindowKey(purple_account_get_username(m_account), chatId, messageId);
    InfoWindowRef window = openInfoWindow(key, title, tabs, [html](const InfoWindowRef &window, size_t tab) {
        setInfoTabText(window, tab, html);
    });
    // Open already, it is brought up, with any versions logged since
    if (!window && (window = findInfoWindow(key)))
        setInfoTabText(window, 0, html);
    // The window's text holds them by now
    for (const MessageVersion &version: versions)
        for (int id: version.imageIds)
            purple_imgstore_unref_by_id(id);
    return true;
}

bool PurpleTdClient::showChatInfo(ChatId chatId)
{
    const td::td_api::chat *chat = m_data.getChat(chatId);
    if (!chat || !canShowInfoWindows())
        return false;
    std::string accountName = purple_account_get_username(m_account);
    // TRANSLATOR: Tab of a conversation's window of information, the first: what is known of the person or group.
    std::vector<std::string> tabs{_("Information")};
    for (int kind = 0; kind < int(MessageKind::Count); kind++)
        tabs.push_back(getKindLabel(MessageKind(kind)));
    // The small picture, which the buddy list's icon is made of, if TDLib has it here by now
    std::string iconPath;
    if (chat->photo_ && chat->photo_->small_ && chat->photo_->small_->local_ &&
        chat->photo_->small_->local_->is_downloading_completed_)
        iconPath = chat->photo_->small_->local_->path_;
    InfoWindowRef window = openInfoWindow(getInfoWindowKey(accountName, chatId), chat->title_, tabs,
        [accountName, chatId](const InfoWindowRef &window, size_t tab) {
            PurpleTdClient *client = findConnected(accountName.c_str());
            if (client)
                client->fillChatInfoTab(chatId, window, tab);
            else {
                // Chosen again once it is connected, it asks then
                setInfoTabText(window, tab, escapeForDisplay(getNotConnectedText()));
                setInfoTabUnfilled(window, tab);
            }
        }, iconPath);
    // How many there are of each, in the tabs' titles, as the phone app has them
    for (int kind = 0; window && (kind < int(MessageKind::Count)); kind++) {
        auto request = td::td_api::make_object<td::td_api::getChatMessageCount>();
        request->chat_id_      = chatId.value();
        request->filter_       = makeKindFilter(MessageKind(kind));
        request->return_local_ = false;
        m_transceiver.sendQuery(std::move(request), [window, kind](uint64_t, TdObjectPtr object) {
            const td::td_api::count *count = objectAs<td::td_api::count>(object);
            if (count)
                // TRANSLATOR: Title of a tab of a conversation's window of information. Arguments are what it lists, as "Files", and how many there are.
                setInfoTabTitle(window, kind + 1, formatMessage(_("{0} ({1})"),
                                                                {getKindLabel(MessageKind(kind)),
                                                                 std::to_string(count->count_)}));
        });
    }
    return true;
}

// A tab listing a chat's messages of a kind, a line each, which shows the pictures of some, those
// fetched for it once they are here
struct InfoTabLines {
    struct Line {
        std::string  link;            // to the message, which its picture links to too
        std::string  text;
        MediaPreview preview;
        bool         coming = false;  // its picture, being fetched
    };
    std::vector<Line> lines;
    std::string       end;            // after them
    size_t            fetching = 0;
    unsigned          request  = 0;   // of the tab, which a newer replaces
};

// Previews this many lines of the conversation's text tall, at most, or without Pidgin, so many
// pixels
enum { PREVIEW_LINES = 6, PREVIEW_PIXELS = 120 };

static int32_t getPreviewSize()
{
    unsigned lineHeight = getTextLineHeight();
    return lineHeight ? int32_t(lineHeight * PREVIEW_LINES) : PREVIEW_PIXELS;
}

// The picture of a line, put into the image store: the file's, or the one found of a document,
// shrunk if bigger than a preview, never stretched; until it is here, the blurred one standing in
// for it, or a box if it is coming; its id there, or 0 for none
static int makePreviewImage(const MediaPreview &preview, int32_t size, bool coming)
{
    // A document deleted since, as the tab is filled again, has none any more
    if (!preview.document.empty() && !g_file_test(preview.document.c_str(), G_FILE_TEST_IS_REGULAR))
        return 0;
    std::string data = preview.data;
    gchar      *read = nullptr;
    gsize       length = 0;
    if (data.empty() && !preview.path.empty() && g_file_get_contents(preview.path.c_str(), &read, &length, nullptr)) {
        data.assign(read, length);
        g_free(read);
    }
    if (!data.empty()) {
        int id = makeShrunkPicture(data, size);
        if (!id) {
            // The store takes it
            gchar *copy = static_cast<gchar *>(g_malloc(data.size()));
            memcpy(copy, data.data(), data.size());
            id = purple_imgstore_add_with_id(copy, data.size(), "preview");
        }
        return id;
    }
    if (!preview.document.empty() || (preview.lowGrade.empty() && !coming))
        return 0;
    int32_t width  = (preview.width > 0) ? preview.width : size;
    int32_t height = (preview.height > 0) ? preview.height : size;
    if (std::max(width, height) > size) {
        double scale = double(size) / std::max(width, height);
        width  = std::max(1, int32_t(width * scale));
        height = std::max(1, int32_t(height * scale));
    }
    return makeStandInPicture(preview.lowGrade, width, height, false);
}

static void showInfoTabLines(const InfoWindowRef &window, size_t tab, const InfoTabLines &list)
{
    std::string      html;
    std::vector<int> imageIds;
    int32_t          size = getPreviewSize();
    for (const InfoTabLines::Line &line: list.lines) {
        int id = line.preview.fileId ? makePreviewImage(line.preview, size, line.coming) : 0;
        if (id) {
            imageIds.push_back(id);
            html += "<a href=\"" + line.link + "\">" + makeInlineImageText(id, false) + "</a><br>";
        }
        html += line.text + "<br>";
    }
    // Asking still while pictures are coming, for the tab to be filled anew if the account goes
    setInfoTabText(window, tab, html + list.end, list.fetching > 0);
    // The tab has them by now
    for (int id: imageIds)
        purple_imgstore_unref_by_id(id);
}

void PurpleTdClient::fillChatInfoTab(ChatId chatId, const InfoWindowRef &window, size_t tab)
{
    const td::td_api::chat *chat = m_data.getChat(chatId);
    if (!chat) {
        // Not known yet, as just after logging in: chosen again, it tries again
        setInfoTabUnfilled(window, tab);
        return;
    }
    // TRANSLATOR: Content of a tab of a conversation's window of information, until Telegram tells what is in it.
    setInfoTabText(window, tab, escapeForDisplay(_("Asking Telegram…")), true);
    std::string accountName = purple_account_get_username(m_account);
    UserId      userId      = isPrivateChat(*chat) ? getUserIdByPrivateChat(*chat) : UserId();
    if ((tab == 0) && userId.valid()) {
        fetchInfoPhotos(userId, [accountName, userId, window](const td::td_api::chatPhotos *photos) {
            PurpleTdClient *client = findConnected(accountName.c_str());
            const td::td_api::user *user = client ? client->m_data.getUser(userId) : nullptr;
            std::vector<int>        imageIds;
            if (user)
                setInfoTabText(window, 0, client->makeUserInfoText(*user, photos, imageIds));
            else {
                setInfoTabText(window, 0, escapeForDisplay(getNotConnectedText()));
                setInfoTabUnfilled(window, 0);
            }
            // The tab has them by now
            for (int id: imageIds)
                purple_imgstore_unref_by_id(id);
        });
        return;
    }
    if (tab == 0) {
        setInfoTabText(window, 0, makeGroupInfoText(*chat));
        return;
    }
    MessageKind kind    = MessageKind(tab - 1);
    auto        request = td::td_api::make_object<td::td_api::searchChatMessages>();
    request->chat_id_         = chatId.value();
    request->from_message_id_ = 0;
    request->offset_          = 0;
    request->limit_           = INFO_TAB_MESSAGES;
    request->filter_          = makeKindFilter(kind);
    m_transceiver.sendQuery(std::move(request), [accountName, chatId, window, tab, kind](uint64_t, TdObjectPtr object) {
        PurpleTdClient *client = findConnected(accountName.c_str());
        auto *found = (client && object && (object->get_id() == td::td_api::foundChatMessages::ID)) ?
                      static_cast<td::td_api::foundChatMessages *>(object.get()) : nullptr;
        if (found) {
            auto list = std::make_shared<InfoTabLines>();
            client->makeInfoTabLines(chatId, kind == MessageKind::Links, *found, *list);
            client->fetchInfoTabPreviews(chatId, window, tab, list);
            showInfoTabLines(window, tab, *list);
            return;
        }
        // Chosen again, it asks again
        setInfoTabText(window, tab, escapeForDisplay(client ? getDisplayedError(object) : getNotConnectedText()));
        setInfoTabUnfilled(window, tab);
    });
}

std::string PurpleTdClient::makeUserInfoText(const td::td_api::user &user, const td::td_api::chatPhotos *photos,
                                             std::vector<int> &imageIds)
{
    PurpleNotifyUserInfo *info = purple_notify_user_info_new();
    addUserInfo(info, m_account, user, photos, imageIds);
    char       *text   = purple_notify_user_info_get_text_with_newline(info, "<br>");
    std::string result = text ? text : "";
    g_free(text);
    purple_notify_user_info_destroy(info);
    return result;
}

// What is known of a group or channel: what it is, how many are in it, its public link and description
std::string PurpleTdClient::makeGroupInfoText(const td::td_api::chat &chat)
{
    std::string  html = "<b>" + escapeForDisplay(chat.title_) + "</b>";
    SupergroupId supergroupId = getSupergroupId(chat);
    BasicGroupId basicGroupId = getBasicGroupId(chat);
    const td::td_api::supergroup         *supergroup = supergroupId.valid() ? m_data.getSupergroup(supergroupId) : nullptr;
    const td::td_api::supergroupFullInfo *superInfo  = supergroupId.valid() ? m_data.getSupergroupInfo(supergroupId) : nullptr;
    const td::td_api::basicGroup         *basicGroup = basicGroupId.valid() ? m_data.getBasicGroup(basicGroupId) : nullptr;
    const td::td_api::basicGroupFullInfo *basicInfo  = basicGroupId.valid() ? m_data.getBasicGroupInfo(basicGroupId) : nullptr;
    int32_t members = supergroup ? supergroup->member_count_ : basicGroup ? basicGroup->member_count_ : 0;
    if (superInfo && superInfo->member_count_)
        members = superInfo->member_count_;
    if (members > 0)
        html += "<br>" + escapeForDisplay(formatMessage(
            (supergroup && supergroup->is_channel_) ?
            // TRANSLATOR: In a channel's window of information. Argument is a number.
            _("Subscribers: {}") :
            // TRANSLATOR: In a group's window of information. Argument is a number.
            _("Members: {}"), std::to_string(members)));
    if (supergroup && supergroup->usernames_ && !supergroup->usernames_->active_usernames_.empty()) {
        std::string link = "https://t.me/" + supergroup->usernames_->active_usernames_.front();
        html += "<br><a href=\"" + escapeForDisplay(link) + "\">" + escapeForDisplay(link) + "</a>";
    }
    const std::string *description = superInfo ? &superInfo->description_ : basicInfo ? &basicInfo->description_ : nullptr;
    if (description && !description->empty())
        html += "<br><br>" + escapeForDisplay(*description);
    return html;
}

// A line for each message, newest first: when and from whom, then its file's link, or the links in
// it; over it, its picture, if it has one to show
void PurpleTdClient::makeInfoTabLines(ChatId chatId, bool links, td::td_api::foundChatMessages &found,
                                      InfoTabLines &list)
{
    const td::td_api::chat *chat = m_data.getChat(chatId);
    int32_t                 size = getPreviewSize();
    for (auto &message: found.messages_) {
        if (!chat || !message)
            continue;
        MessageId messageId = getId(*message);
        time_t    date      = message->date_;
        struct tm local;
        std::string line = localtime_r(&date, &local) ? purple_date_format_long(&local) : "";
        IncomingMessage fullMessage;
        makeFullMessage(*chat, std::move(message), fullMessage, m_data);
        std::string sender = getSenderDisplayName(*chat, fullMessage.messageInfo, m_account);
        line = "<b>" + escapeForDisplay(line) + "</b> " + escapeForDisplay(sender) + ": ";
        std::vector<std::string> urls;
        ContentParts             parts;
        const td::td_api::MessageContent *content = fullMessage.message->content_.get();
        if (links && content && (content->get_id() == td::td_api::messageText::ID) &&
            static_cast<const td::td_api::messageText &>(*content).text_)
            getFormattedTextLinks(*static_cast<const td::td_api::messageText &>(*content).text_, urls);
        else if (links && content && getContentParts(*content, parts) && parts.caption)
            getFormattedTextLinks(*parts.caption, urls);
        if (links) {
            for (size_t i = 0; i < urls.size(); i++)
                line += std::string(i ? ", " : "") + "<a href=\"" + escapeForDisplay(urls[i]) + "\">" +
                        escapeForDisplay(urls[i]) + "</a>";
        }
        InfoTabLines::Line listed;
        if (!links) {
            FileInfo fileInfo;
            getFileFromMessage(fullMessage, fileInfo);
            listed.link = makeMessageLink(m_account, chatId, messageId);
            // Its sizes, each a link, as under it in the conversation; a photo in one size, that
            std::vector<MediaVariant> variants;
            if (content)
                getMediaVariants(*content, variants);
            const std::string &sizes = fullMessage.messageInfo.mediaVariantLinks;
            bool photo = content && (content->get_id() == td::td_api::messagePhoto::ID);
            if (photo && !sizes.empty())
                line += escapeForDisplay(fileInfo.description) + ": " + sizes;
            else {
                std::string label = fileInfo.description;
                if (photo && (variants.size() == 1) && !describeVariant(variants[0]).empty())
                    label += " [" + describeVariant(variants[0]) + "]";
                line += "<a href=\"" + listed.link + "\">" + escapeForDisplay(label) + "</a>";
                if (!sizes.empty())
                    line += " · " + sizes;
            }
            if (!fileInfo.caption.empty())
                // Already markup, as the conversation shows it
                line += " " + fileInfo.caption;
            if (content && canShowImages())
                getMediaPreview(*content, m_account, size, listed.preview);
        }
        listed.text = std::move(line);
        list.lines.push_back(std::move(listed));
    }
    if (found.messages_.empty())
        // TRANSLATOR: Content of a tab of a conversation's window of information, which has nothing of its kind.
        list.end = escapeForDisplay(_("None."));
    else if (found.total_count_ > int32_t(found.messages_.size()))
        // TRANSLATOR: At the end of a tab of a conversation's window of information. Arguments are numbers: how many are listed, and how many there are.
        list.end = "<br><i>" + escapeForDisplay(formatMessage(_("The newest {0} of {1}."),
                                                              {std::to_string(found.messages_.size()),
                                                               std::to_string(found.total_count_)})) + "</i>";
}

enum { PREVIEW_WAIT_SECONDS = 30 };

// Pictures not here yet fetched for the tab, as the conversation fetches its own unasked, and of
// documents downloaded found as file managers have them, or made by the desktop's thumbnailers;
// the tab is filled again once all are here or given up on, if it is open still
void PurpleTdClient::fetchInfoTabPreviews(ChatId chatId, const InfoWindowRef &window, size_t tab,
                                          const std::shared_ptr<InfoTabLines> &list)
{
    const td::td_api::chat *chat      = m_data.getChat(chatId);
    bool                    downloads = chat && downloadsChatMedia(m_data, *chat);
    // All counted first, as a thumbnail kept is found at once
    for (InfoTabLines::Line &line: list->lines) {
        const MediaPreview &preview = line.preview;
        line.coming = preview.fileId && preview.path.empty() && (!preview.document.empty() || downloads);
        if (line.coming)
            list->fetching++;
    }
    // Not over what has replaced it since, as the account going, or the tab asked for again
    list->request = getInfoTabRequest(window, tab);
    auto done = [window, tab, list]() {
        if ((--list->fetching == 0) && isInfoWindowOpen(window) && (getInfoTabRequest(window, tab) == list->request))
            showInfoTabLines(window, tab, *list);
    };
    // The lines stay as they are, while the list lives, which the callbacks keep
    for (InfoTabLines::Line &line: list->lines) {
        if (!line.coming)
            continue;
        InfoTabLines::Line *pending = &line;
        if (!line.preview.document.empty()) {
            // By what the file is, rather than what its sender said it is, unless that cannot be told
            std::string mimeType = guessMimeType(line.preview.document);
            findThumbnail(line.preview.document, mimeType.empty() ? line.preview.mimeType : mimeType,
                          getPreviewSize(), [list, pending, done](const std::string &png) {
                gchar *data   = nullptr;
                gsize  length = 0;
                pending->coming = false;
                // Removed after, if made for this
                if (!png.empty() && g_file_get_contents(png.c_str(), &data, &length, nullptr)) {
                    pending->preview.data.assign(data, length);
                    g_free(data);
                }
                done();
            });
            continue;
        }
        m_transceiver.sendQueryWithTimeout(makeDownloadFile(line.preview.fileId, FILE_DOWNLOAD_PRIORITY, true),
            [list, pending, done](uint64_t, TdObjectPtr object) {
                const td::td_api::file *file = objectAs<td::td_api::file>(object);
                pending->coming = false;
                if (file && file->local_ && file->local_->is_downloading_completed_)
                    pending->preview.path = file->local_->path_;
                done();
            }, PREVIEW_WAIT_SECONDS);
    }
}

static constexpr unsigned PROFILE_PHOTOS_WAIT_SECONDS = 10;

static bool shouldDownloadAvatar(const td::td_api::file &file)
{
    return (file.local_ && !file.local_->is_downloading_completed_ &&
            !file.local_->is_downloading_active_ && file.remote_ && file.remote_->is_uploading_completed_ &&
            file.local_->can_be_downloaded_);
}

static td::td_api::object_ptr<td::td_api::getUserProfilePhotos> makeProfilePhotosRequest(UserId userId)
{
    auto request = td::td_api::make_object<td::td_api::getUserProfilePhotos>();
    request->user_id_ = userId.value();
    request->offset_  = 0;
    // As many as the phone app pages through
    request->limit_   = 100;
    return request;
}

void PurpleTdClient::fetchProfilePhotos(UserId userId, std::function<void(const td::td_api::chatPhotos *photos)> done)
{
    // Not waited for longer, as what is known already is shown only then; none if it comes late
    m_transceiver.sendQueryWithTimeout(makeProfilePhotosRequest(userId), [done](uint64_t, TdObjectPtr object) {
        done(objectAs<td::td_api::chatPhotos>(object));
    }, PROFILE_PHOTOS_WAIT_SECONDS);
}

void PurpleTdClient::fetchInfoPhotos(UserId userId, std::function<void(const td::td_api::chatPhotos *photos)> done)
{
    struct Fetched {
        int        waiting = 1;
        TdObjectPtr photos;
    };
    auto fetched = std::make_shared<Fetched>();
    auto finish  = [fetched, done]() {
        if (--fetched->waiting == 0)
            done(objectAs<td::td_api::chatPhotos>(fetched->photos));
    };
    // Both asked at once, so as not to keep the window waiting twice as long
    const auto *user  = m_data.getUser(userId);
    const auto *small = (user && user->profile_photo_) ? user->profile_photo_->small_.get() : nullptr;
    // Also if it is being downloaded already, in the background: asked for again, it comes sooner,
    // and the window knows when
    if (small && small->local_ && !small->local_->is_downloading_completed_ && small->local_->can_be_downloaded_ &&
        small->remote_ && small->remote_->is_uploading_completed_) {
        fetched->waiting++;
        m_transceiver.sendQueryWithTimeout(makeDownloadFile(small->id_, OPEN_DOWNLOAD_PRIORITY, true),
            [this, userId, finish](uint64_t, TdObjectPtr object) {
                auto *file = objectAs<td::td_api::file>(object);
                if (file && file->local_ && file->local_->is_downloading_completed_) {
                    m_data.updateSmallProfilePhoto(userId, td::move_tl_object_as<td::td_api::file>(object));
                    // A contact's icon too, which the window would show rather than TDLib's file
                    const auto *user = m_data.getUser(userId);
                    const auto *chat = m_data.getPrivateChatByUserId(userId);
                    if (user && chat && isChatInContactList(m_data, *chat, user))
                        updatePrivateChat(m_data, chat, *user);
                }
                finish();
            }, PROFILE_PHOTOS_WAIT_SECONDS);
    }
    m_transceiver.sendQueryWithTimeout(makeProfilePhotosRequest(userId),
        [fetched, finish](uint64_t, TdObjectPtr object) {
            fetched->photos = std::move(object);
            finish();
        }, PROFILE_PHOTOS_WAIT_SECONDS);
}

void PurpleTdClient::openUserPhoto(UserId userId, int64_t photoId, FileUse use,
                                   const LinkProgressRef &progress)
{
    const td::td_api::user *user = m_data.getUser(userId);
    if (user && user->profile_photo_ && (!photoId || (photoId == user->profile_photo_->id_))) {
        openPhotoFile(user->profile_photo_->big_.get(), use, progress);
        return;
    }
    if (!photoId) {
        openPhotoFile(nullptr, use, progress);
        return;
    }
    // An earlier one, by the list as it is now; gone from it if they deleted it since
    fetchProfilePhotos(userId, [this, photoId, use, progress](const td::td_api::chatPhotos *photos) {
        if (!photos) {
            // TRANSLATOR: Error dialog, secondary content, after the link to one of a contact's earlier pictures was clicked.
            finishOpeningUserPhoto(use, std::string(), _("Telegram did not tell which pictures they have."),
                                   progress);
            return;
        }
        const td::td_api::file *found = nullptr;
        for (size_t i = 0; !found && (i < photos->photos_.size()); i++)
            if (photos->photos_[i] && (photos->photos_[i]->id_ == photoId))
                found = getLargestPhoto(*photos->photos_[i]);
        openPhotoFile(found, use, progress);
    });
}

// TDLib's copy, if it has one still, rather than another download
void PurpleTdClient::openPhotoFile(const td::td_api::file *photo, FileUse use, const LinkProgressRef &progress)
{
    if (!photo) {
        // TRANSLATOR: Error dialog, secondary content, after the link to a contact's picture was clicked.
        finishOpeningUserPhoto(use, std::string(), _("They have no such picture now."), progress);
        return;
    }
    if (isFileHere(*photo)) {
        finishOpeningUserPhoto(use, photo->local_->path_, std::string(), progress);
        return;
    }
    if (progress)
        progress->say(getDownloadingText());
    m_transceiver.sendQuery(makeDownloadFile(photo->id_, OPEN_DOWNLOAD_PRIORITY, true),
        [this, use, progress](uint64_t, TdObjectPtr object) {
            const td::td_api::file *file = objectAs<td::td_api::file>(object);
            if (file && file->local_ && file->local_->is_downloading_completed_)
                finishOpeningUserPhoto(use, file->local_->path_, std::string(), progress);
            else
                finishOpeningUserPhoto(use, std::string(), getDisplayedError(object), progress);
        });
}

void PurpleTdClient::openDownloadsFolder()
{
    // TDLib keeps what is downloaded, each kind in a folder of its own, next to its database
    std::string folder = getBaseDatabasePath() + G_DIR_SEPARATOR_S + purple_account_get_username(m_account);
    if (!g_file_test(folder.c_str(), G_FILE_TEST_IS_DIR)) {
        // TRANSLATOR: Error dialog, after the account action opening the folder of downloaded files. Argument is its full path.
        std::string message = formatMessage(_("There is no folder {} yet."), folder);
        purple_notify_error(purple_account_get_connection(m_account), config::pluginName,
                            // TRANSLATOR: Error dialog, primary content, after the account action opening the folder of downloaded files.
                            _("Cannot open the folder of downloaded files"), message.c_str());
        return;
    }
    openLocalFile(purple_account_get_connection(m_account), folder, [](const std::string &reason) {
        if (reason.empty())
            return;
        // TRANSLATOR: Error dialog, primary content, after the account action opening the folder of downloaded files.
        purple_notify_error(nullptr, config::pluginName, _("Cannot open the folder of downloaded files"),
                            reason.c_str());
    });
}

// Told by the opener that it is done, not by the program it left the file to, which may be starting still
static bool finishProgress(const LinkProgressRef &progress, const std::string &reason)
{
    if (progress && reason.empty())
        // TRANSLATOR: Said for a few seconds next to a link to a file that was clicked, once the desktop's opener has left the file to the program for it, which may be starting still.
        progress->finish(_("Handed to the viewer"));
    return reason.empty();
}

void PurpleTdClient::finishOpeningUserPhoto(FileUse use, const std::string &path, const std::string &error,
                                            const LinkProgressRef &progress)
{
    std::string reason = error;
    if (!path.empty() && (use == FileUse::Copy)) {
        if (copyFileToClipboard(path, true))
            return;
        reason = _("there is no clipboard to put it on");
    } else if (!path.empty()) {
        sayLaunching(progress);
        openLocalFile(purple_account_get_connection(m_account), path, [progress](const std::string &reason) {
            if (finishProgress(progress, reason))
                return;
            // TRANSLATOR: Error dialog, primary content, after a link to a contact's picture was clicked.
            purple_notify_error(nullptr, config::pluginName, _("Cannot open the picture"), reason.c_str());
        });
        return;
    }
    purple_notify_error(purple_account_get_connection(m_account), config::pluginName,
                        (use == FileUse::Copy) ?
                        // TRANSLATOR: Error dialog, primary content, after "Copy the file" was chosen on the link to a contact's picture.
                        _("Cannot copy the picture") :
                        // TRANSLATOR: Error dialog, primary content, after the link to a contact's picture was clicked.
                        _("Cannot open the picture"),
                        reason.c_str());
}

void PurpleTdClient::checkFetchedFile(ChatId chatId, MessageId messageId, const std::string &variant,
                                      const std::string &path, const std::string &statedType, int64_t statedSize,
                                      const std::string &origin)
{
    std::string error;
    if (!markDownload(path, origin, error))
        reportUnmarked(chatId, path, error);

    FileFinding        finding = inspectDownload(path, statedType, statedSize);
    const FileFinding *known   = m_data.getFileFinding(chatId, messageId, variant);
    bool               changed = known ? ((known->note != finding.note) || (known->path != finding.path))
                                       : !finding.note.empty();
    m_data.setFileFinding(chatId, messageId, variant, finding);
    // Said next to its link from now on; the links to other sizes are left as they are
    if (changed && variant.empty())
        showFileFinding(m_data, chatId, messageId);
}

void PurpleTdClient::reportUnmarked(ChatId chatId, const std::string &path, const std::string &error)
{
    const td::td_api::chat *chat = m_data.getChat(chatId);
    // Told once in a chat, as the next file is likely to fare no better
    if (chat && m_data.setMarkingFailed(chatId)) {
        // TRANSLATOR: In-chat warning. Arguments are the file's path and the reason, as the system gives it.
        std::string notice = formatMessage(_("Could not mark {0} as downloaded from elsewhere: {1}"), {path, error});
        showChatNotification(m_data, *chat, escapeForDisplay(notice).c_str());
    }
}

void PurpleTdClient::finishOpeningFile(ChatId chatId, MessageId messageId, const std::string &variant,
                                       const std::string &key, FileUse use, const std::string &description,
                                       const std::string &path, bool picture, const std::string &error,
                                       const LinkProgressRef &progress)
{
    std::string reason = error;
    // What was found of it keeps it from being opened, from its link: once, or for good if it is a
    // program said to be something else; copied or dragged out, it is had all the same
    const FileFinding *finding = path.empty() ? nullptr : m_data.getFileFinding(chatId, messageId, variant);
    const td::td_api::chat *chat = m_data.getChat(chatId);
    if (finding && (use == FileUse::Open) &&
        (finding->disguised || m_data.tellFileFinding(chatId, messageId, variant)))
    {
        m_openedFiles.erase(key);
        purple_debug_misc(config::pluginId, "Not opening %s: %s\n", path.c_str(), finding->note.c_str());
        std::string notice = finding->disguised ?
                             // TRANSLATOR: In-chat warning, after a file's link was clicked. Arguments are a file *type* or name, what was found of it, and where the file is.
                             formatMessage(_("Not opening {0}: {1}. It is at {2}"),
                                           {description, finding->note, path}) :
                             // TRANSLATOR: In-chat warning, after a file's link was clicked. Arguments are a file *type* or name, and what was found of it.
                             formatMessage(_("Not opening {0}: {1}. Click its link again to open it anyway."),
                                           {description, finding->note});
        // An answer to the click, like a button's: no timestamp, nor a place in the log, where the
        // note next to the link stays
        if (chat)
            showChatNotification(m_data, *chat, escapeForDisplay(notice).c_str(), PURPLE_MESSAGE_NO_LOG);
        return;
    }
    if (!path.empty() && (use == FileUse::Copy)) {
        m_openedFiles.erase(key);
        purple_debug_misc(config::pluginId, "Copying %s%s\n", path.c_str(), picture ? ", a picture" : "");
        if (copyFileToClipboard(path, picture))
            return;
        // TRANSLATOR: In-chat error message, the reason in "Could not copy {0}: {1}".
        reason = _("there is no clipboard to put it on");
    }
    if (!path.empty() && (use == FileUse::Open)) {
        // From now on, the grace period runs
        // Counted across accounts and logins, so that no other attempt has the same number
        static unsigned openAttempts = 0;
        unsigned        attempt      = ++openAttempts;
        m_openedFiles[key] = OpenedFile{false, time(nullptr), attempt};
        // A failure told where the link was clicked, by the account, which may be gone by then
        std::string accountName = purple_account_get_username(m_account);
        sayLaunching(progress);
        openLocalFile(purple_account_get_connection(m_account), path,
                      [accountName, chatId, key, description, attempt, progress](const std::string &reason) {
                          if (finishProgress(progress, reason))
                              return;
                          PurpleTdClient *client = findConnected(accountName.c_str());
                          if (!client)
                              return;
                          // Nothing was opened, so another click may try again at once, unless one
                          // has since
                          auto opened = client->m_openedFiles.find(key);
                          if ((opened != client->m_openedFiles.end()) &&
                              (opened->second.attempt == attempt))
                              client->m_openedFiles.erase(opened);
                          client->showFileError(chatId, FileUse::Open, description, reason);
                      });
        return;
    }

    purple_debug_warning(config::pluginId, "Cannot %s file of %s: %s\n", (use == FileUse::Copy) ? "copy" : "open",
                         key.c_str(), reason.c_str());
    // Nothing was opened, so another click may try again at once
    m_openedFiles.erase(key);
    showFileError(chatId, use, description, reason);
}

void PurpleTdClient::showFileError(ChatId chatId, FileUse use, const std::string &description,
                                   const std::string &reason)
{
    const td::td_api::chat *chat = m_data.getChat(chatId);
    if (chat) {
        std::string notice = formatMessage((use == FileUse::Copy) ?
                                           // TRANSLATOR: In-chat error message, after "Copy the file" was picked, or the file was dragged out of the conversation. Arguments are a file *type* or name, and the reason.
                                           _("Could not copy {0}: {1}") :
                                           // TRANSLATOR: In-chat error message. Arguments are a file *type* or name, and the reason.
                                           _("Could not open {0}: {1}"),
                                           {escapeForDisplay(description.empty() ? std::string(_("the file")) : description),
                                            escapeForDisplay(reason)});
        showChatNotification(m_data, *chat, notice.c_str());
    }
}

void PurpleTdClient::onReactionStickerConverted(AccountThread *arg)
{
    std::unique_ptr<AccountThread> baseThread(arg);
    ReactionStickerThread *thread = dynamic_cast<ReactionStickerThread *>(arg);
    if (!thread)
        return;

    int imageId = 0;
    if (thread->getErrorMessage().empty()) {
        gchar *imageData = nullptr;
        gsize  imageSize = 0;
        if (g_file_get_contents(thread->getOutputFileName().c_str(), &imageData, &imageSize, nullptr))
            imageId = purple_imgstore_add_with_id(imageData, imageSize, nullptr);
    } else
        purple_debug_warning(config::pluginId, "Could not convert custom emoji %s: %s\n",
                             thread->inputFileName.c_str(), thread->getErrorMessage().c_str());
    thread->done(m_data, imageId);
}

void PurpleTdClient::onAnimatedStickerConverted(AccountThread *arg)
{
    std::unique_ptr<AccountThread> baseThread(arg);
    StickerConversionThread *thread = dynamic_cast<StickerConversionThread *>(arg);
    // Converted for the account's connection before this one, whose messages are gone with it
    if (!thread || (thread->owner.lock() != m_data.lifetime))
        return;
    std::string  errorMessage = thread->getErrorMessage();
    gchar       *imageData    =  nullptr;
    gsize        imageSize    = 0;
    bool         success      = false;
    if (errorMessage.empty()) {
        GError *error = nullptr;

        g_file_get_contents(thread->getOutputFileName().c_str(), &imageData, &imageSize, &error);
        if (error) {
            // unlikely error message not worth translating
            errorMessage = formatMessage("Could not read converted file {}: {}", {
                                            thread->getOutputFileName(), error->message});
            g_error_free(error);
        } else
            success = true;
    }

    // Kept for every message showing the sticker
    if (!success)
        purple_debug_warning(config::pluginId, "Cannot convert sticker %s: %s\n",
                             thread->inputFileName.c_str(), errorMessage.c_str());
    stickerConverted(m_data, thread->fileId, success ? purple_imgstore_add_with_id(imageData, imageSize, nullptr) : 0);
}

void PurpleTdClient::sendReadReceipts(PurpleConversation *conversation)
{
    if (conversation != nullptr)
        sendConversationReadReceipts(m_data, conversation);
}

void PurpleTdClient::showEarlierMessages(PurpleConversation *conv, double filling)
{
    ::showEarlierMessages(m_data, conv, filling);
}

void PurpleTdClient::showLaterMessages(PurpleConversation *conv)
{
    ::showLaterMessages(m_data, conv);
}

void PurpleTdClient::showNewestMessages(PurpleConversation *conv)
{
    const td::td_api::chat *chat = findConversationChat(m_data, conv);
    if (chat)
        ::showNewestMessages(m_data, getId(*chat));
}

std::vector<MenuItem> PurpleTdClient::getTabMenu(PurpleConversation *conv)
{
    std::vector<MenuItem>   items;
    const td::td_api::chat *chat = findConversationChat(m_data, conv);
    if (!chat)
        return items;
    // Picking one finds the account again, as it may be gone by then
    std::string accountName = purple_account_get_username(m_data.purpleAccount);
    ChatId      chatId      = getId(*chat);
    if (getTabEnd(conv).valid()) {
        MenuItem item;
        item.label  = _("Go to the latest message");
        item.action = onClient(accountName, [chatId](PurpleTdClient &client) {
            ::showNewestMessages(client.m_data, chatId);
        });
        items.push_back(std::move(item));
    }
    if (canReportChat(chatId)) {
        MenuItem item;
        item.label  = getReportLabel(getChatTitle(chatId));
        item.action = onClient(accountName, [chatId](PurpleTdClient &client) {
            client.confirmReportChat(chatId);
        });
        items.push_back(std::move(item));
    }
    return items;
}

bool PurpleTdClient::getReactionTip(PurpleConversation *conv, MessageId messageId, const std::string &key,
                                    std::string &tip)
{
    size_t      row, column;
    std::string url;
    // A link's address, shown before it is opened
    if (parseButtonKey(key, row, column, url)) {
        tip = url;
        return !tip.empty();
    }
    return ::getReactionTip(m_data, conv, messageId, key, tip);
}

// The button as the message has it now, which the line under it may not be up to date with
void PurpleTdClient::buttonClicked(ChatId chatId, MessageId messageId, const std::string &key)
{
    size_t      row, column;
    std::string url;
    if (!parseButtonKey(key, row, column, url))
        return;
    auto request = makeGetMessage(chatId, messageId);
    m_transceiver.sendQuery(std::move(request), [this, chatId, messageId, row, column](uint64_t, TdObjectPtr object) {
        const td::td_api::message *message = objectAs<td::td_api::message>(object);
        const auto *keyboard = message ? objectAs<td::td_api::replyMarkupInlineKeyboard>(message->reply_markup_)
                                       : nullptr;
        if (keyboard && (row < keyboard->rows_.size()) && (column < keyboard->rows_[row].size()) &&
            keyboard->rows_[row][column] && keyboard->rows_[row][column]->type_)
            pressButton(chatId, messageId, *keyboard->rows_[row][column]);
        else
            purple_debug_misc(config::pluginId, "Button %zu,%zu of message %" G_GINT64_FORMAT " is gone\n", row, column,
                              messageId.value());
    });
}

void PurpleTdClient::showButtonNotice(ChatId chatId, const std::string &notice)
{
    const td::td_api::chat *chat = m_data.getChat(chatId);
    if (chat && !notice.empty())
        showChatNotification(m_data, *chat, escapeForDisplay(notice).c_str(), PURPLE_MESSAGE_NO_LOG);
}

// The address is the bot's word: a file here, say, is not for it to open
void PurpleTdClient::openButtonLink(ChatId chatId, const std::string &button, const std::string &url)
{
    if (isLinkAllowed(url))
        purple_notify_uri(purple_account_get_connection(m_account), url.c_str());
    else
        // TRANSLATOR: In-chat notice, after a message's button was clicked whose address is a file or otherwise suspicious. Argument is the button's text.
        showButtonNotice(chatId, formatMessage(_("The address \"{}\" leads to is not safe to open."), button));
}

void PurpleTdClient::pressButton(ChatId chatId, MessageId messageId, const td::td_api::inlineKeyboardButton &button)
{
    switch (button.type_->get_id()) {
    case td::td_api::inlineKeyboardButtonTypeUrl::ID:
        openButtonLink(chatId, button.text_, static_cast<const td::td_api::inlineKeyboardButtonTypeUrl &>(*button.type_).url_);
        break;
    case td::td_api::inlineKeyboardButtonTypeLoginUrl::ID:
        // Without logging in to the site, which only Telegram's apps do
        openButtonLink(chatId, button.text_, static_cast<const td::td_api::inlineKeyboardButtonTypeLoginUrl &>(*button.type_).url_);
        break;
    case td::td_api::inlineKeyboardButtonTypeCopyText::ID:
        if (!copyTextToClipboard(static_cast<const td::td_api::inlineKeyboardButtonTypeCopyText &>(*button.type_).text_))
            purple_debug_warning(config::pluginId, "No clipboard to copy the button's text to\n");
        break;
    case td::td_api::inlineKeyboardButtonTypeUser::ID: {
        // Their chat, opened
        auto request = makeCreatePrivateChat(static_cast<const td::td_api::inlineKeyboardButtonTypeUser &>(*button.type_).user_id_);
        m_transceiver.sendQuery(std::move(request), [this, chatId](uint64_t, TdObjectPtr object) {
            const td::td_api::chat *chat = (object && (object->get_id() == td::td_api::chat::ID))
                ? m_data.getChat(getId(static_cast<const td::td_api::chat &>(*object))) : nullptr;
            if (chat)
                showLinkedMessage(m_data, *chat, MessageId());
            else
                // TRANSLATOR: In-chat error message, after a message's button was clicked; the reason follows.
                reportMenuError(chatId, _("Cannot open the chat"), object);
        });
        break;
    }
    case td::td_api::inlineKeyboardButtonTypeCallback::ID: {
        // The bot answers, if at all, with a few words, to be shown in the tab or in a dialog, or a
        // link to open
        auto request = td::td_api::make_object<td::td_api::getCallbackQueryAnswer>();
        request->chat_id_    = chatId.value();
        request->message_id_ = messageId.value();
        auto payload = td::td_api::make_object<td::td_api::callbackQueryPayloadData>();
        payload->data_ = static_cast<const td::td_api::inlineKeyboardButtonTypeCallback &>(*button.type_).data_;
        request->payload_ = std::move(payload);
        m_transceiver.sendQuery(std::move(request), [this, chatId, text = button.text_](uint64_t, TdObjectPtr object) {
            if (!object || (object->get_id() != td::td_api::callbackQueryAnswer::ID)) {
                // TRANSLATOR: In-chat error message, after a message's button was clicked; the reason follows.
                reportMenuError(chatId, _("The bot did not answer"), object);
                return;
            }
            const auto       &answer = static_cast<const td::td_api::callbackQueryAnswer &>(*object);
            PurpleConnection *gc     = purple_account_get_connection(m_account);
            if (!answer.url_.empty())
                openButtonLink(chatId, text, answer.url_);
            if (answer.show_alert_ && !answer.text_.empty())
                purple_notify_info(gc, config::pluginName, answer.text_.c_str(), nullptr);
            else
                showButtonNotice(chatId, answer.text_);
        });
        break;
    }
    default:
        // Payments, games, web apps, a password asked for, or inline queries
        // TRANSLATOR: In-chat notification, not logged, after a message's button was clicked. Argument is the button's text.
        showButtonNotice(chatId, formatMessage(_("\"{}\" works only in Telegram's own apps."), button.text_));
        break;
    }
}

// Whether it is ours is asked of TDLib, as the line may not be up to date with it
bool PurpleTdClient::pollAction(PurpleConversation *conv, [[maybe_unused]] MessageId messageId,
                                [[maybe_unused]] PollAction action, [[maybe_unused]] const std::vector<int> &indices,
                                [[maybe_unused]] const std::string &text)
{
#if TDLIB_API_POLL_MEDIA
    const td::td_api::chat *chat = findConversationChat(m_data, conv);
    if (!chat)
        return false;
    ChatId                                   chatId = getId(*chat);
    td::td_api::object_ptr<td::td_api::Function> request;
    switch (action) {
    case PollAction::Vote:
    case PollAction::Retract: {
        auto answer         = td::td_api::make_object<td::td_api::setPollAnswer>();
        answer->chat_id_    = chatId.value();
        answer->message_id_ = messageId.value();
        if (action == PollAction::Vote)
            answer->option_ids_.assign(indices.begin(), indices.end());
        request = std::move(answer);
        break;
    }
    case PollAction::Stop: {
        auto stop         = td::td_api::make_object<td::td_api::stopPoll>();
        stop->chat_id_    = chatId.value();
        stop->message_id_ = messageId.value();
        request           = std::move(stop);
        break;
    }
    case PollAction::AddOption: {
        auto option          = td::td_api::make_object<td::td_api::inputPollOption>();
        option->text_        = td::td_api::make_object<td::td_api::formattedText>();
        option->text_->text_ = text;
        auto add             = td::td_api::make_object<td::td_api::addPollOption>();
        add->chat_id_        = chatId.value();
        add->message_id_     = messageId.value();
        add->option_         = std::move(option);
        request              = std::move(add);
        break;
    }
    case PollAction::DeleteOption: {
        auto remove         = td::td_api::make_object<td::td_api::deletePollOption>();
        remove->chat_id_    = chatId.value();
        remove->message_id_ = messageId.value();
        remove->option_id_  = text;
        request             = std::move(remove);
        break;
    }
    }
    m_transceiver.sendQuery(std::move(request), [this, chatId](uint64_t, td::td_api::object_ptr<td::td_api::Object> object) {
        if (object && (object->get_id() == td::td_api::ok::ID))
            return;
        const td::td_api::chat *chat = m_data.getChat(chatId);
        // TRANSLATOR: In-chat error message, about a poll voted in, stopped, or an answer added or removed. The argument is Telegram's reason.
        std::string error = formatMessage(_("The poll could not be changed: {}"),
                                          escapeForDisplay(getDisplayedError(object)));
        if (chat)
            showChatNotification(m_data, *chat, error.c_str());
        // Its widgets show what was asked for, as a refused answer chosen: shown as Telegram has it
        // again, so that the answer can be chosen again
        fetchShownPolls(chatId);
    });
#endif
    return true;
}

void PurpleTdClient::reactionClicked(PurpleConversation *conv, MessageId messageId, const std::string &key)
{
    const td::td_api::chat *chat = findConversationChat(m_data, conv);
    if (!chat)
        return;
    ChatId chatId = getId(*chat);
    if (isButtonKey(key)) {
        buttonClicked(chatId, messageId, key);
        return;
    }
    if (makeReactionType(key)->get_id() == td::td_api::reactionTypePaid::ID) {
        askPaidReaction(chatId, messageId);
        return;
    }
    auto request = makeGetMessage(chatId, messageId);
    m_transceiver.sendQuery(std::move(request), [this, chatId, messageId, key](uint64_t, TdObjectPtr object) {
        if (!object || (object->get_id() != td::td_api::message::ID))
            return;
        auto &message = static_cast<td::td_api::message &>(*object);
        bool  chosen  = false;
        if (message.interaction_info_ && message.interaction_info_->reactions_)
            for (const auto &reaction: message.interaction_info_->reactions_->reactions_)
                if (reaction && reaction->type_ && (getReactionTypeKey(*reaction->type_) == key))
                    chosen = reaction->is_chosen_;
        auto        type  = makeReactionType(key);
        std::string shown = (type->get_id() == td::td_api::reactionTypeEmoji::ID)
                            ? static_cast<const td::td_api::reactionTypeEmoji &>(*type).emoji_ : std::string();
        purple_debug_misc(config::pluginId, "Reaction %s to message %" G_GINT64_FORMAT " clicked: %s\n", key.c_str(),
                          messageId.value(), chosen ? "taking it back" : "giving it");
        setMessageReaction(chatId, messageId, std::move(type), shown, !chosen);
    });
}

void PurpleTdClient::markConversation(PurpleConversation *conv)
{
    markConversationTitle(m_data, conv);
    // A chat deleted, opened again, by the user or a link, is shown as any other; a private chat
    // goes by its user's id
    const char *name   = purple_conversation_get_name(conv);
    ChatId      chatId = (purple_conversation_get_type(conv) == PURPLE_CONV_TYPE_CHAT) ? getTdlibChatId(name) :
                         purpleBuddyNameToUserId(name).valid() ? ChatId::fromString(name + strlen("id")) : ChatId();
    if (chatId.valid())
        m_data.setChatDeleted(chatId, false);
}

void PurpleTdClient::conversationShown(PurpleConversation *conv, bool shown)
{
    // Those shown by then are opened once the chats are known; a disconnection closes them all.
    // Nobody looks at them while the user is idle.
    const td::td_api::chat *chat = m_chatListReady ? findConversationChat(m_data, conv) : nullptr;
    if (!chat)
        return;
    shown = shown && !m_idle;
    ChatId chatId = getId(*chat);
    if (shown == (m_openChats.count(chatId) != 0))
        return;
    purple_debug_misc(config::pluginId, "%s chat %" G_GINT64_FORMAT "\n", shown ? "Opening" : "Closing",
                      chatId.value());
    if (shown) {
        m_openChats[chatId];
        // Not open, if TDLib would not have it: tried again when next shown
        auto request = td::td_api::make_object<td::td_api::openChat>();
        request->chat_id_ = chatId.value();
        m_transceiver.sendQuery(std::move(request), [this, chatId](uint64_t, TdObjectPtr object) {
            if (object && (object->get_id() == td::td_api::error::ID))
                m_openChats.erase(chatId);
            else
                fetchShownPolls(chatId);
        });
        checkViewedLater(conv);
    } else {
        m_openChats.erase(chatId);
        m_transceiver.sendQuery(td::td_api::make_object<td::td_api::closeChat>(chatId.value()), nullptr);
    }
}

// Votes given while the chat was closed are told of by no update
void PurpleTdClient::fetchShownPolls(ChatId chatId)
{
    std::vector<MessageId> messageIds = getShownPollMessages(m_data, chatId);
    if (messageIds.empty())
        return;
    auto request = td::td_api::make_object<td::td_api::getMessages>();
    request->chat_id_ = chatId.value();
    for (MessageId messageId: messageIds)
        request->message_ids_.push_back(messageId.value());
    m_transceiver.sendQuery(std::move(request), [this](uint64_t, TdObjectPtr object) {
        if (object && (object->get_id() == td::td_api::messages::ID))
            pollMessagesFetched(m_data, static_cast<const td::td_api::messages &>(*object));
    });
}

void PurpleTdClient::messagesViewed(PurpleConversation *conv, const std::vector<MessageId> &messageIds)
{
    fetchViewedPictures(m_data, conv, messageIds);

    // Seen messages of an open chat are read, which is the account's to allow
    const td::td_api::chat *chat = findConversationChat(m_data, conv);
    auto                    it   = chat ? m_openChats.find(getId(*chat)) : m_openChats.end();
    if ((it == m_openChats.end()) || messageIds.empty() || (it->second == messageIds) ||
        !isReadReceiptsEnabled(m_account))
        return;
    it->second = messageIds;
    ChatId chatId  = it->first;
    auto   request = td::td_api::make_object<td::td_api::viewMessages>();
    request->chat_id_ = chatId.value();
    for (MessageId messageId: messageIds)
        request->message_ids_.push_back(messageId.value());
    request->force_read_ = false;
    // Told again when next seen, if TDLib would not take them
    m_transceiver.sendQuery(std::move(request), [this, chatId, messageIds](uint64_t, TdObjectPtr object) {
        auto it = m_openChats.find(chatId);
        if (object && (object->get_id() == td::td_api::error::ID) && (it != m_openChats.end()) &&
            (it->second == messageIds))
            it->second.clear();
    });
}

void PurpleTdClient::mediaDownloadsAllowed(PurpleBlistNode *node)
{
    // Those of its messages on screen fetched at once, as if come into view
    PurpleConversation *conv = nullptr;
    if (PURPLE_BLIST_NODE_IS_CHAT(node))
        conv = purple_find_conversation_with_account(PURPLE_CONV_TYPE_CHAT,
                                                     getChatName(purple_chat_get_components(PURPLE_CHAT(node))),
                                                     m_account);
    else if (PURPLE_BLIST_NODE_IS_BUDDY(node))
        conv = purple_find_conversation_with_account(PURPLE_CONV_TYPE_IM, purple_buddy_get_name(PURPLE_BUDDY(node)),
                                                     m_account);
    if (conv)
        checkViewedLater(conv);
}

void PurpleTdClient::setIdle(bool idle)
{
    if (idle == m_idle)
        return;
    m_idle = idle;
    updateOnline();
    refreshOpenChats();
}

// TDLib polls the reactions and views of the messages last seen in an open chat only while online:
// once the user is back, the chats are opened again, and their messages on screen told anew
void PurpleTdClient::updateOnline()
{
    bool online = m_chatListReady && !m_idle;
    if (online == m_online)
        return;
    m_online = online;
    purple_debug_misc(config::pluginId, "Going %s\n", online ? "online" : "offline");
    setBooleanOption("online", online);
}

bool PurpleTdClient::hasUnreadReactions(PurpleBuddy *buddy)
{
    const td::td_api::chat *chat = m_data.getPrivateChatByUserId(purpleBuddyNameToUserId(purple_buddy_get_name(buddy)));
    auto it = chat ? m_data.unreadReactionCounts.find(getId(*chat)) : m_data.unreadReactionCounts.end();
    return (it != m_data.unreadReactionCounts.end()) && (it->second > 0);
}

bool PurpleTdClient::fillConversation(PurpleConversation *conv)
{
    // Not known yet, or a group chat's tab kept from before not joined again yet, just after login
    const td::td_api::chat *chat = findConversationChat(m_data, conv);
    if (!chat && m_chatListReady && (purple_conversation_get_type(conv) == PURPLE_CONV_TYPE_IM))
        return requestBuddyChat(conv);
    if (!chat || ((purple_conversation_get_type(conv) == PURPLE_CONV_TYPE_CHAT) &&
                  purple_conv_chat_has_left(purple_conversation_get_chat_data(conv))))
        return false;
    return fillChat(m_data, getId(*chat));
}

// A buddy neither among the contacts nor in the chat list, such as one blocked and the chat deleted,
// is not told of at login; TDLib may still know them, and make the chat again
bool PurpleTdClient::requestBuddyChat(PurpleConversation *conv)
{
    UserId userId = purpleBuddyNameToUserId(purple_conversation_get_name(conv));
    if (!userId.valid())
        return false;
    if (m_buddyChatsRequested.count(userId))
        return true;
    m_buddyChatsRequested.insert(userId);
    purpleDebug("Requesting private chat for buddy {} opened", userId.value());
    std::string convName = purple_conversation_get_name(conv);
    auto request = makeCreatePrivateChat(userId.value());
    m_transceiver.sendQuery(std::move(request), [this, userId, convName](uint64_t, TdObjectPtr object) {
        m_buddyChatsRequested.erase(userId);
        PurpleConversation *conv = purple_find_conversation_with_account(PURPLE_CONV_TYPE_IM, convName.c_str(),
                                                                         m_account);
        if (object && (object->get_id() == td::td_api::chat::ID)) {
            m_data.addChat(td::move_tl_object_as<td::td_api::chat>(object));
            if (conv)
                fillConversation(conv);
        } else if (conv) {
            std::string message = formatMessage(_("Telegram has no chat with this user: {}"),
                                                escapeForDisplay(getDisplayedError(object)));
            purple_conversation_write(conv, "", message.c_str(),
                                      static_cast<PurpleMessageFlags>(PURPLE_MESSAGE_SYSTEM | PURPLE_MESSAGE_NO_LOG),
                                      time(nullptr));
        }
    });
    return true;
}

void PurpleTdClient::showFirstUnread(PurpleConversation *conv)
{
    // Not again later, if the chat is busy: being filled already, or its history fetched
    const td::td_api::chat *chat = m_chatListReady ? findConversationChat(m_data, conv) : nullptr;
    if (!chat || (chat->unread_count_ <= 0))
        return;
    // Shown already, after the last one read: only scrolled to, rather than the tab cleared to be
    // written again, which would hide it a while
    MessageId firstUnread = findMessageAfter(conv, getLastReadMessageId(*chat));
    if (firstUnread.valid()) {
        purple_debug_misc(config::pluginId, "Chat %" G_GINT64_FORMAT " shown with %d unread: scrolling to the first\n",
                          getId(*chat).value(), chat->unread_count_);
        scrollToMessageLater(conv, firstUnread);
        return;
    }
    purple_debug_misc(config::pluginId, "Chat %" G_GINT64_FORMAT " shown with %d unread: filling it anew\n",
                      getId(*chat).value(), chat->unread_count_);
    fillConversation(conv);
}

static bool isLeavingOf(const td::td_api::message &message, int64_t userId)
{
    return userId && message.content_ &&
           (message.content_->get_id() == td::td_api::messageChatDeleteMember::ID) &&
           (static_cast<const td::td_api::messageChatDeleteMember &>(*message.content_).user_id_ == userId);
}

void PurpleTdClient::onIncomingMessage(td::td_api::object_ptr<td::td_api::message> message)
{
    if (!message)
        return;
    ChatId chatId = getChatId(*message);

    // TDLib also tells us of groups and channels we do not belong to - one linked to a group we
    // are in, a channel's discussion group, one Telegram has brought up for us - and delivers
    // their messages, which are none of ours unless the account says otherwise. Nor are their
    // earlier messages fetched. Only the news of our leaving gets through, as the last word on a
    // group we have just left; and what comes to one whose tab is open, being read, as TDLib
    // delivers then, kept past the tab's end as any chat's where it stops short of the newest.
    const td::td_api::chat *groupChat = m_data.getChat(chatId);
    PurpleConversation     *openConv  = groupChat ? findMessageConversation(m_data, *groupChat) : nullptr;
    bool                    open      = openConv &&
                                        ((purple_conversation_get_type(openConv) != PURPLE_CONV_TYPE_CHAT) ||
                                         !purple_conv_chat_has_left(purple_conversation_get_chat_data(openConv)));
    if (groupChat && isGroupChat(*groupChat) &&
        !m_data.isGroupChatWithMembership(*groupChat) && !open &&
        !purple_account_get_bool(m_account, AccountOptions::ShowUnjoinedChats,
                                 AccountOptions::ShowUnjoinedChatsDefault) &&
        !isLeavingOf(*message, m_data.options.myUserId))
    {
        purple_debug_misc(config::pluginId, "Ignoring message %" G_GINT64_FORMAT " in chat %" G_GINT64_FORMAT
                          ", a group we are not a member of\n", message->id_, chatId.value());
        return;
    }

    auto pGap = std::find_if(m_chatGaps.begin(), m_chatGaps.end(),
                             [chatId](const ChatGap &gap) { return (gap.chatId == chatId); });
    if (pGap != m_chatGaps.end()) {
        MessageId lastMessageId = pGap->lastMessage;
        m_chatGaps.erase(pGap);
        purple_debug_misc(config::pluginId,
            "Fetching skipped messages for chat %" G_GINT64_FORMAT
            " between %" G_GINT64_FORMAT " and %" G_GINT64_FORMAT "\n",
            chatId.value(), lastMessageId.value(), getId(*message).value());
        fetchHistory(m_data, chatId, getId(*message), lastMessageId);
    }

    const td::td_api::chat *chat = m_data.getChat(chatId);
    if (!chat) {
        purple_debug_warning(config::pluginId, "Received message with unknown chat id %" G_GINT64_FORMAT "\n",
                            message->chat_id_);
        return;
    }

    handleIncomingMessage(m_data, *chat, std::move(message), PendingMessageQueue::Append);
}

void PurpleTdClient::updateChatLastMessage(td::td_api::updateChatLastMessage &lastMessage)
{
    ChatId chatId = getChatId(lastMessage);
    for (auto &chatPosition: lastMessage.positions_)
        m_data.updateChatPosition(chatId, std::move(chatPosition));
    if (lastMessage.last_message_)
        saveChatLastMessage(m_data, chatId, getId(*lastMessage.last_message_));
    else {
        MessageId lastMessageId = getChatLastMessage(m_data, chatId);
        if (lastMessageId.valid()) {
            purple_debug_misc(config::pluginId,
                "Skipped messages detected for chat %" G_GINT64_FORMAT
                ", last seen message %" G_GINT64_FORMAT "\n",
                chatId.value(), lastMessageId.value());
            if (std::find_if(m_chatGaps.begin(), m_chatGaps.end(),
                             [chatId](const ChatGap &gap) {
                                 return (gap.chatId == chatId);
                             }) == m_chatGaps.end()) {
                m_chatGaps.emplace_back();
                m_chatGaps.back().chatId = chatId;
                m_chatGaps.back().lastMessage = lastMessageId;
            }
        }
    }
}

int PurpleTdClient::sendMessage(const char *buddyName, const char *message, MessageId replyTo)
{
    // Auth-input fallback: while waiting for a login code, 2FA password or display name (asked
    // for through the "Telegram" chat because there is no request UI), take a message sent to that
    // chat as the value instead of sending it to anyone. Messages to anyone else go as usual.
    if ((m_authInputPending != AuthInput::None) && buddyName && !strcmp(buddyName, AUTH_INPUT_BUDDY)) {
        // OTR/other plugins may inject non-code messages; ignore those.
        if (message && g_str_has_prefix(message, "?OTR"))
            return -1;
        // Should the conversation have been closed and opened anew meanwhile
        keepAuthInputUnlogged();
        AuthInput type = m_authInputPending;
        char *stripped = purple_markup_strip_html(message ? message : "");
        // A password is taken as typed, spaces included: only the code and the name are trimmed
        if (type != AuthInput::Password)
            g_strstrip(stripped);
        m_authInputPending = AuthInput::None;
        switch (type) {
            case AuthInput::Code:        requestCodeEntered(this, stripped);  break;
            case AuthInput::Password:    passwordEntered(this, stripped);     break;
            case AuthInput::DisplayName: displayNameEntered(this, stripped);  break;
            default: break;
        }
        g_free(stripped);
        // The password is not echoed: libpurple writes a message sent into its conversation only
        // when send_im returns more than 0. A front-end that shows what is typed by itself, as
        // webOS Messaging does, still shows it, which the prompt says.
        return (type == AuthInput::Password) ? 0 : 1;
    }

    SecretChatId secretChatId           = purpleBuddyNameToSecretChatId(buddyName);
    const td::td_api::user *privateUser = nullptr;
    const td::td_api::chat *chat        = nullptr;

    if (secretChatId.valid()) {
        chat = m_data.getChatBySecretChat(secretChatId);
        if (!chat) {
            showMessageTextIm(m_data, buddyName, nullptr, "Secret chat not found", time(nullptr), PURPLE_MESSAGE_ERROR);
            return -1;
        }
    } else {
        std::vector<const td::td_api::user *> users = getUsersByPurpleName(buddyName, m_data, "send message");
        if (users.size() != 1) {
            std::string errorMessage = getUserLookupError(users, buddyName);
            showMessageTextIm(m_data, buddyName, nullptr, errorMessage.c_str(), time(nullptr), PURPLE_MESSAGE_ERROR);
            return -1;
        }
        privateUser = users[0];
        chat = m_data.getPrivateChatByUserId(getId(*privateUser));
    }

    if (chat) {
        // Into a tab that ends where its chat does, not after a gap
        ::showNewestMessages(m_data, getId(*chat));
        // Message shall not be echoed: tdlib will shortly present it as a new message and it will be displayed then
        return transmitMessage(getId(*chat), message, m_data, &PurpleTdClient::sendMessageResponse, replyTo);
    }
    if (privateUser) {
        purpleDebug("Requesting private chat for user id {}", privateUser->id_);
        auto createChat = makeCreatePrivateChat(privateUser->id_);
        uint64_t requestId = m_transceiver.sendQuery(std::move(createChat), &PurpleTdClient::sendMessageCreatePrivateChatResponse);
        m_data.addPendingRequest<NewPrivateChatForMessage>(requestId, buddyName, message);
        return 0;
    }

    return -1;
}

void PurpleTdClient::sendMessageResponse(uint64_t requestId, td::td_api::object_ptr<td::td_api::Object> object)
{
    std::unique_ptr<SendMessageRequest> request = m_data.getPendingRequest<SendMessageRequest>(requestId);
    if (!request)
        return;
    if (object && (object->get_id() == td::td_api::messages::ID)) {
        // An album
    } else if (object && (object->get_id() == td::td_api::message::ID)) {
        const td::td_api::message &message = static_cast<td::td_api::message &>(*object);
        if (!request->tempFile.empty())
            m_data.addTempFileUpload(request->chatId, message.id_, request->tempFile);
        if (request->upload && purple_xfer_is_canceled(request->upload)) {
            // Cancelled before it could be: deleting the message stops its sending
            deleteMessage(request->chatId, getId(message), true);
            purple_xfer_unref(request->upload);
        } else if (request->upload)
            m_data.addSendingUpload(request->chatId, getId(message), request->upload);
    } else {
        // No message, so no update will come to say the file can go
        if (!request->tempFile.empty())
            remove(request->tempFile.c_str());
        if (request->upload)
            endUnsentUpload(request->upload);
        // TRANSLATOR: In-chat error message, argument will be a user-sent message
        std::string errorMessage = formatMessage(_("Failed to send message: {}"), getDisplayedError(object));
        const auto *error = objectAs<td::td_api::error>(object);
        std::string why   = error ? explainSendError(error->message_) : std::string();
        if (!why.empty())
            errorMessage += ". " + why;
        // Not one deleted here meanwhile, whose tab shows nothing more
        const td::td_api::chat *chat = m_data.isChatDeleted(request->chatId) ? nullptr
                                                                              : m_data.getChat(request->chatId);
        if (chat)
            showChatNotification(m_data, *chat, errorMessage.c_str());
        else
            // Removed while it was being sent, as a buddy deleted meanwhile: said all the same
            // TRANSLATOR: Title of a notice of a message that failed to send to a chat no longer in the list
            purple_notify_error(purple_account_get_connection(m_account), _("Failed to send message"),
                                errorMessage.c_str(), nullptr);
    }
}

void PurpleTdClient::sendTyping(const char *buddyName, bool isTyping)
{
    const td::td_api::chat *chat = nullptr;
    SecretChatId secretChatId = purpleBuddyNameToSecretChatId(buddyName);
    if (secretChatId.valid())
        chat = m_data.getChatBySecretChat(secretChatId);
    else {
        std::vector<const td::td_api::user *> users = getUsersByPurpleName(buddyName, m_data, "send typing notification");
        if (users.size() == 1)
            chat = m_data.getPrivateChatByUserId(getId(*users[0]));
    }

    if (chat) {
        auto sendAction = td::td_api::make_object<td::td_api::sendChatAction>();
        sendAction->chat_id_ = chat->id_;
        if (isTyping)
            sendAction->action_ = td::td_api::make_object<td::td_api::chatActionTyping>();
        else
            sendAction->action_ = td::td_api::make_object<td::td_api::chatActionCancel>();
        m_transceiver.sendQuery(std::move(sendAction), nullptr);
    }
}

void PurpleTdClient::updateUserStatus(UserId userId, td::td_api::object_ptr<td::td_api::UserStatus> status)
{
    const td::td_api::user *user = m_data.getUser(userId);
    if (user && !isDeletedUser(*user)) {
        std::string userName = getPurpleBuddyName(*user);
        purple_prpl_got_user_status(m_account, userName.c_str(), getPurpleStatusId(*status), nullptr);
        m_data.setUserStatus(userId, std::move(status));
    }
}

void PurpleTdClient::updateUser(td::td_api::object_ptr<td::td_api::user> userInfo)
{
    if (!userInfo) {
        purple_debug_warning(config::pluginId, "updateUser with null user info\n");
        return;
    }

    UserId userId = getId(*userInfo);
    m_data.updateUser(std::move(userInfo));

    // For chats, find_chat doesn't work if account is not yet connected, so just in case, don't
    // user find_buddy either.
    // Updates are only supposed to come after authorizationStateReady which sets account to connected.
    // But check purple_account_is_connected just in case.
    if (purple_account_is_connected(m_account)) {
        const td::td_api::user *user = m_data.getUser(userId);
        const td::td_api::chat *chat = m_data.getPrivateChatByUserId(userId);

        if (user)
            updateUserInfo(*user, chat);
    }
}

// A user's or chat's small photo, if it is not here yet; owner is the user or the chat
template<typename Owner>
void PurpleTdClient::downloadAvatar(const td::td_api::file *photo, const Owner &owner)
{
    if (photo && shouldDownloadAvatar(*photo)) {
        auto downloadReq = makeDownloadFile(photo->id_, FILE_DOWNLOAD_PRIORITY, true);
        uint64_t queryId = m_transceiver.sendQuery(std::move(downloadReq), &PurpleTdClient::avatarDownloadResponse);
        m_data.addPendingRequest<AvatarDownloadRequest>(queryId, &owner);
    }
}

void PurpleTdClient::downloadProfilePhoto(const td::td_api::user &user)
{
    downloadAvatar(user.profile_photo_ ? user.profile_photo_->small_.get() : nullptr, user);
}

void PurpleTdClient::avatarDownloadResponse(uint64_t requestId, td::td_api::object_ptr<td::td_api::Object> object)
{
    std::unique_ptr<AvatarDownloadRequest> request = m_data.getPendingRequest<AvatarDownloadRequest>(requestId);
    if (request && object && (object->get_id() == td::td_api::file::ID)) {
        auto file = td::move_tl_object_as<td::td_api::file>(object);
        if (file->local_ && file->local_->is_downloading_completed_) {
            if (request->userId.valid()) {
                m_data.updateSmallProfilePhoto(request->userId, std::move(file));
                const td::td_api::user *user = m_data.getUser(request->userId);
                const td::td_api::chat *chat = m_data.getPrivateChatByUserId(request->userId);
                if (user && chat && isChatInContactList(m_data, *chat, user))
                    updatePrivateChat(m_data, chat, *user);
            } else if (request->chatId.valid()) {
                m_data.updateSmallChatPhoto(request->chatId, std::move(file));
                // A group's entry is made, or not, by whether we are a member (updateGroupChat)
                const td::td_api::chat *chat = m_data.getChat(request->chatId);
                if (chat) {
                    BasicGroupId basicGroupId = getBasicGroupId(*chat);
                    SupergroupId supergroupId = getSupergroupId(*chat);
                    if (basicGroupId.valid())
                        updateBasicGroupChat(m_data, basicGroupId);
                    if (supergroupId.valid())
                        updateSupergroupChat(m_data, supergroupId);
                }
            }
        }
    }
}

void PurpleTdClient::updateGroup(td::td_api::object_ptr<td::td_api::basicGroup> group)
{
    if (!group) {
        purple_debug_warning(config::pluginId, "updateBasicGroup with null group\n");
        return;
    }

    BasicGroupId id = getId(*group);
    m_data.updateBasicGroup(std::move(group));

    // purple_blist_find_chat doesn't work if account is not connected.
    // Updates are only supposed to come after authorizationStateReady which sets account to connected.
    // But check purple_account_is_connected just in case.
    if (purple_account_is_connected(m_account))
        updateBasicGroupChat(m_data, id);
}

void PurpleTdClient::updateSupergroup(td::td_api::object_ptr<td::td_api::supergroup> group)
{
    if (!group) {
        purple_debug_warning(config::pluginId, "updateSupergroup with null group\n");
        return;
    }

    SupergroupId id = getId(*group);
    m_data.updateSupergroup(std::move(group));

    // purple_blist_find_chat doesn't work if account is not connected.
    // Updates are only supposed to come after authorizationStateReady which sets account to connected.
    // But check purple_account_is_connected just in case.
    if (purple_account_is_connected(m_account))
        updateSupergroupChat(m_data, id);
}

void PurpleTdClient::updateChat(const td::td_api::chat *chat, bool listed)
{
    if (!chat) return;

    const td::td_api::user *privateChatUser = m_data.getUserByPrivateChat(*chat);
    BasicGroupId            basicGroupId    = getBasicGroupId(*chat);
    SupergroupId            supergroupId    = getSupergroupId(*chat);
    SecretChatId            secretChatId    = getSecretChatId(*chat);
    purpleDebug("Update chat: {} private user={} basic group={} supergroup={}", {
        std::to_string(chat->id_), std::to_string(privateChatUser ? privateChatUser->id_ : 0),
        std::to_string(basicGroupId.value()), std::to_string(supergroupId.value())
    });

    // For secret chats, chat photo is same as user profile photo, so hopefully already downloaded.
    // But if not (such as when creating secret chat while downloading new photo for the user),
    // then don't bother.
    if (!privateChatUser && !secretChatId.valid())
        downloadChatPhoto(*chat);

    // For chats, find_chat doesn't work if account is not yet connected, so just in case, don't
    // user find_buddy either.
    // Updates are only supposed to come after authorizationStateReady which sets account to connected.
    // But check purple_account_is_connected just in case.
    if (!purple_account_is_connected(m_account))
        return;

    if (privateChatUser)
        updateUserInfo(*privateChatUser, chat);

    // A group we are not a member of stays out of the buddy list, but is still tracked above, so
    // that joining it brings it in rather than leaving it invisible for the rest of the session.
    bool isMember        = m_data.isGroupChatWithMembership(*chat);
    bool showInBuddyList = isChatInContactList(m_data, *chat, privateChatUser);
    if ((basicGroupId.valid() || supergroupId.valid()) && !isMember)
        showInBuddyList = false;

    if (showInBuddyList) {
        // purple_blist_find_chat doesn't work if account is not connected
        if (basicGroupId.valid()) {
            requestBasicGroupFullInfo(basicGroupId);
            updateBasicGroupChat(m_data, basicGroupId);
        }
        if (supergroupId.valid()) {
            requestSupergroupFullInfo(supergroupId);
            updateSupergroupChat(m_data, supergroupId);
        }
    } else if ((basicGroupId.valid() || supergroupId.valid()) && (listed || !isMember))
        // At each login a group is told of before its place in the chat list: that is no reason to
        // remove the entry of one we are a member of, which has the settings chosen for it
        removeGroupChat(m_account, *chat);

    if (secretChatId.valid())
        updateKnownSecretChat(secretChatId, m_data);
}

void PurpleTdClient::updateUserInfo(const td::td_api::user &user, const td::td_api::chat *privateChat)
{
    // Whether or not there is a chat, the buddy stays, marked
    if (isDeletedUser(user))
        markBuddyDeleted(m_data, user);
    else {
        restoreDeletedBuddy(m_data, user);
        if (privateChat) {
            if (isChatInContactList(m_data, *privateChat, &user)) {
                downloadProfilePhoto(user);
                updatePrivateChat(m_data, privateChat, user);
            } else if (!privateChat->positions_.empty())
                // Not a contact's: reachable all the same, after a restart too, as when they write
                addTransientBuddy(m_data, user);
        }
    }

    // User could have renamed, or they may have become, or ceased being, libpurple buddy.
    // Update member list in all chat conversation where this user is a member.
    std::vector<std::pair<BasicGroupId, const td::td_api::basicGroupFullInfo *>> groups;
    groups = m_data.getBasicGroupsWithMember(getId(user));
    for (const auto &groupInfo: groups) {
        const td::td_api::chat *groupChat = m_data.getBasicGroupChatByGroup(groupInfo.first);
        PurpleConvChat *purpleChat = groupChat ? findChatConversation(m_account, *groupChat) : nullptr;
        if (purpleChat)
            updateChatConversation(purpleChat, *groupInfo.second, m_data);
    }
}

void PurpleTdClient::downloadChatPhoto(const td::td_api::chat &chat)
{
    downloadAvatar(chat.photo_ ? chat.photo_->small_.get() : nullptr, chat);
}

void PurpleTdClient::addChat(td::td_api::object_ptr<td::td_api::chat> chat)
{
    if (!chat) {
        purple_debug_warning(config::pluginId, "updateNewChat with null chat info\n");
        return;
    }

    purple_debug_misc(config::pluginId, "Add chat: '%s'\n", chat->title_.c_str());
    ChatId  chatId           = getId(*chat);
    int32_t unreadReactions  = chat->unread_reaction_count_;
    m_data.addChat(std::move(chat));
    updateChat(m_data.getChat(chatId));
    setUnreadReactionCount(m_data, chatId, unreadReactions);
    // Its conversation may have been shown before the chat was known, as when one is begun with a
    // contact who has none yet
    const td::td_api::chat *added = m_data.getChat(chatId);
    PurpleConversation     *conv  = added ? findMessageConversation(m_data, *added) : nullptr;
    if (conv)
        conversationShown(conv, isConversationShown(conv));
}

void PurpleTdClient::handleUserChatAction(const td::td_api::updateChatAction &updateChatAction)
{
    const td::td_api::chat *chat = m_data.getChat(getChatId(updateChatAction));
    if (!chat) {
        purple_debug_warning(config::pluginId, "Got user chat action for unknown chat %" G_GINT64_FORMAT "\n",
                             updateChatAction.chat_id_);
        return;
    }

    UserId chatUserId = getUserIdByPrivateChat(*chat);
    if (!chatUserId.valid()) {
        purple_debug_misc(config::pluginId, "Ignoring user chat action for non-private chat %" G_GINT64_FORMAT "\n",
                          updateChatAction.chat_id_);
        return;
    }

    if (chatUserId != getUserId(updateChatAction)) {
        purpleDebug("Got user action for private chat {} (with user {}) for another user {}", {
            std::to_string(updateChatAction.chat_id_), std::to_string(chatUserId.value()),
            std::to_string(getUserId(updateChatAction))
        });
    } else if (updateChatAction.action_) {
        if (updateChatAction.action_->get_id() == td::td_api::chatActionCancel::ID) {
            purpleDebug("User (id {}) stopped chat action", getUserId(updateChatAction));
            showUserChatAction(getUserId(updateChatAction), false);
        } else if (updateChatAction.action_->get_id() == td::td_api::chatActionStartPlayingGame::ID) {
            purpleDebug("User (id {}): treating chatActionStartPlayingGame as cancel", getUserId(updateChatAction));
            showUserChatAction(getUserId(updateChatAction), false);
        } else {
            purpleDebug("User (id {}) started chat action (id {})", {
                std::to_string(getUserId(updateChatAction)), std::to_string(updateChatAction.action_->get_id())
            });
            showUserChatAction(getUserId(updateChatAction), true);
        }
    }
}

void PurpleTdClient::showUserChatAction(UserId userId, bool isTyping)
{
    const td::td_api::user *user = m_data.getUser(userId);
    if (user) {
        std::string userName = getPurpleBuddyName(*user);
        if (isTyping)
            serv_got_typing(purple_account_get_connection(m_account),
                            userName.c_str(), REMOTE_TYPING_NOTICE_TIMEOUT,
                            PURPLE_TYPING);
        else
            serv_got_typing_stopped(purple_account_get_connection(m_account),
                                    userName.c_str());
    }
}

static void showFailedContactMessage(void *handle, const std::string &errorMessage)
{
    // TRANSLATOR: Error dialog, content
    std::string message = formatMessage(_("Failed to add contact: {}"), errorMessage);
    // TRANSLATOR: Error dialog, title
    purple_notify_error(handle, _("Failed to add contact"), message.c_str(), nullptr);
}

static int failedContactIdle(gpointer userdata)
{
    char *message = static_cast<char *>(userdata);
    showFailedContactMessage(nullptr, message);
    free(message);
    return FALSE; // This idle callback will not be called again
}

static void notifyFailedContactDeferred(const std::string &message)
{
    g_idle_add(failedContactIdle, strdup(message.c_str()));
}

void PurpleTdClient::addContact(const std::string &purpleName, const std::string &alias,
                                const std::string &groupName)
{
    if (m_data.getUserByPhone(purpleName.c_str())) {
        purple_debug_info(config::pluginId, "User with phone number %s already exists\n", purpleName.c_str());
        return;
    }

    // By id, as a group's member is named; by a display name typed in, as long as it is one person's
    std::vector<const td::td_api::user *> users;
    if (isUserIdName(purpleName.c_str())) {
        const td::td_api::user *user = m_data.getUser(purpleBuddyNameToUserId(purpleName.c_str()));
        if (!user) {
            // TRANSLATOR: Error dialog, secondary content, argument is a user's id (a number)
            notifyFailedContactDeferred(formatMessage(_("No known user with id {}"), purpleName.substr(2)));
            return;
        }
        users.push_back(user);
    } else
        m_data.getUsersByDisplayName(purpleName.c_str(), users);
    if (users.size() > 1) {
        notifyFailedContactDeferred(getUserLookupError(users, purpleName));
        return;
    }

    if (users.size() == 1)
        // libpurple gives a buddy with no alias its name as one, an id here: the user's own name then
        addContactById(getId(*users[0]), "", ((alias.empty() || (alias == purpleName)) ? makeBasicDisplayName(*users[0])
                                                                                        : alias),
                       groupName);
    else if (isPhoneNumber(purpleName.c_str())) {
#if TDLIB_API_IMPORTED_CONTACT
        auto contact = td::td_api::make_object<td::td_api::importedContact>();
#else
        auto contact = td::td_api::make_object<td::td_api::contact>();
#endif
        contact->phone_number_ = purpleName;
        td::td_api::object_ptr<td::td_api::importContacts> importReq =
            td::td_api::make_object<td::td_api::importContacts>();
        importReq->contacts_.push_back(std::move(contact));
        uint64_t requestId = m_transceiver.sendQuery(std::move(importReq),
                                                     &PurpleTdClient::importContactResponse);

        m_data.addPendingRequest<ContactRequest>(requestId, purpleName, alias, groupName, UserId::invalid);
    } else {
        auto     request   = td::td_api::make_object<td::td_api::searchPublicChat>(purpleName);
        uint64_t requestId = m_transceiver.sendQuery(std::move(request), &PurpleTdClient::addBuddySearchChatResponse);
        m_data.addPendingRequest<ContactRequest>(requestId, "", alias, groupName, UserId::invalid);
    }
}

// Someone not a contact, moved by the user out of "Telegram: not in contacts" into a group of theirs:
// added to contacts, under their own name, without our phone number given away to someone who may
// have been a stranger. As a contact, the buddy is kept where it was put (see updatePrivateChat); if
// adding fails, it is back under "Telegram: not in contacts" at the next start, or moved again, tried
// again. Our own moves leave a buddy saved before moving it, or are of deleted accounts.
void PurpleTdClient::buddyMoved(const char *buddyName, const char *groupName)
{
    PurpleBuddy *buddy = purple_find_buddy(m_account, buddyName);
    if (!buddy || !isMovedOutOfTransient(PURPLE_BLIST_NODE(buddy), purple_find_group(groupName)))
        return;
    const td::td_api::user *user = m_data.getUser(purpleBuddyNameToUserId(buddyName));
    if (!user || user->is_contact_ || isDeletedUser(*user))
        return;

    purple_debug_misc(config::pluginId, "Adding %s to contacts, moved into a group\n", buddyName);
    addContactById(getId(*user), "", makeBasicDisplayName(*user), groupName, false);
}

// So for a channel or group not joined, out of "Telegram: not joined": joined, it is kept where it
// was put (see updateGroupChat). If it cannot be, it is back there at the next start.
void PurpleTdClient::chatMoved(PurpleChat *purpleChat)
{
    if (!isMovedOutOfTransient(PURPLE_BLIST_NODE(purpleChat), purple_chat_get_group(purpleChat)))
        return;
    ChatId                  chatId = getTdlibChatId(getChatName(purple_chat_get_components(purpleChat)));
    const td::td_api::chat *chat   = m_data.getChat(chatId);
    if (!chat || m_data.isGroupChatWithMembership(*chat))
        return;

    purple_debug_misc(config::pluginId, "Joining chat %s, moved into a group\n", chat->title_.c_str());
    auto     joinRequest = td::td_api::make_object<td::td_api::joinChat>(chatId.value());
    uint64_t requestId   = m_transceiver.sendQuery(std::move(joinRequest), &PurpleTdClient::joinChatResponse);
    m_data.addPendingRequest<GroupJoinRequest>(requestId, std::string(), GroupJoinRequest::Type::Moved, chatId);
}

void PurpleTdClient::addBuddySearchChatResponse(uint64_t requestId, td::td_api::object_ptr<td::td_api::Object> object)
{
    std::unique_ptr<ContactRequest> request = m_data.getPendingRequest<ContactRequest>(requestId);

    if (object && (object->get_id() == td::td_api::chat::ID)) {
        const td::td_api::chat *chat = static_cast<const td::td_api::chat *>(object.get());
        int32_t chatType = chat->type_ ? chat->type_->get_id() : 0;
        if (chatType == td::td_api::chatTypePrivate::ID) {
            if (request)
                addContactById(getUserIdByPrivateChat(*chat), "", request->alias, request->groupName);
        } else if ((chatType == td::td_api::chatTypeBasicGroup::ID) ||
                   (chatType == td::td_api::chatTypeSupergroup::ID))
        {
            // When trying to join a group but finding a user instead, we display an error message.
            // When it's vice versa here, don't make it an error: there are enough error messages to
            // translate as it is.
            joinGroupSearchChatResponse(requestId, std::move(object));
        }
    } else
        notifyFailedContact(getDisplayedError(object));
}

static td::td_api::object_ptr<td::td_api::addContact> makeAddContact(UserId userId, const std::string &phoneNumber,
                                                                    const std::string &firstName,
                                                                    const std::string &lastName,
                                                                    bool sharePhoneNumber)
{
    auto addContact = td::td_api::make_object<td::td_api::addContact>();
#if TDLIB_API_IMPORTED_CONTACT
    addContact->user_id_ = userId.value();
    addContact->contact_ = td::td_api::make_object<td::td_api::importedContact>();
#else
    addContact->contact_ = td::td_api::make_object<td::td_api::contact>();
    addContact->contact_->user_id_ = userId.value();
#endif
    addContact->contact_->phone_number_ = phoneNumber;
    addContact->contact_->first_name_   = firstName;
    addContact->contact_->last_name_    = lastName;
    addContact->share_phone_number_     = sharePhoneNumber;
    return addContact;
}

void PurpleTdClient::addContactById(UserId userId, const std::string &phoneNumber, const std::string &alias,
                                    const std::string &groupName, bool sharePhoneNumber)
{
    purpleDebug("Adding contact: id={} alias={}", {std::to_string(userId.value()), alias});
    std::string firstName, lastName;
    getNamesFromAlias(alias.c_str(), firstName, lastName);

    uint64_t newRequestId = m_transceiver.sendQuery(makeAddContact(userId, phoneNumber, firstName, lastName,
                                                                   sharePhoneNumber),
                                                    &PurpleTdClient::addContactResponse);
    m_data.addPendingRequest<ContactRequest>(newRequestId, phoneNumber, alias, groupName, userId);
}

void PurpleTdClient::importContactResponse(uint64_t requestId, td::td_api::object_ptr<td::td_api::Object> object)
{
    std::unique_ptr<ContactRequest> request = m_data.getPendingRequest<ContactRequest>(requestId);
    if (!request)
        return;

    UserId userId = UserId::invalid;
    if (object && (object->get_id() == td::td_api::importedContacts::ID)) {
        td::td_api::object_ptr<td::td_api::importedContacts> reply =
            td::move_tl_object_as<td::td_api::importedContacts>(object);
        if (!reply->user_ids_.empty())
            userId = getUserId(*reply, 0);
    }

    if (userId.valid())
        addContactById(userId, request->phoneNumber, request->alias, request->groupName);
    else {
        // TRANSLATOR: Buddy-window error message, title (no content), argument will be a phone number.
        notifyFailedContact(formatMessage(_("No user found with phone number '{}'"), request->phoneNumber));
    }
}

void PurpleTdClient::addContactResponse(uint64_t requestId, td::td_api::object_ptr<td::td_api::Object> object)
{
    std::unique_ptr<ContactRequest> request = m_data.getPendingRequest<ContactRequest>(requestId);
    if (!request)
        return;

    if (object && (object->get_id() == td::td_api::ok::ID)) {
        auto createChat = makeCreatePrivateChat(request->userId.value());
        uint64_t newRequestId = m_transceiver.sendQuery(std::move(createChat),
                                                        &PurpleTdClient::addContactCreatePrivateChatResponse);
        m_data.addPendingRequest(newRequestId, std::move(request));
    } else {
        if (request->userId.valid())
            returnToTransientGroup(PURPLE_BLIST_NODE(purple_find_buddy(m_account,
                                                                       getPurpleBuddyName(request->userId).c_str())));
        notifyFailedContact(getDisplayedError(object));
    }
}

void PurpleTdClient::addContactCreatePrivateChatResponse(uint64_t requestId, td::td_api::object_ptr<td::td_api::Object> object)
{
    std::unique_ptr<ContactRequest> request = m_data.getPendingRequest<ContactRequest>(requestId);
    if (!request)
        return;

    if (object && (object->get_id() == td::td_api::chat::ID)) {
        const td::td_api::chat &chat = static_cast<const td::td_api::chat &>(*object);
        const td::td_api::user *user = m_data.getUserByPrivateChat(chat);
        if (user && !isChatInContactList(m_data, chat, user)) {
            // Normally, the user will become a contact and this won't happen. But it does happen
            // when adding BotFather, for example. Nothing will be added to buddy list, so open chat
            // window just to make something happen, with a buddy until the program quits.
            getImConversation(m_account, addTransientBuddy(m_data, *user).c_str());
        }
    } else {
        purple_debug_misc(config::pluginId, "Failed to create private chat to %s\n",
                          request->phoneNumber.c_str());
        notifyFailedContact(getDisplayedError(object));
    }
}

void PurpleTdClient::notifyFailedContact(const std::string &errorMessage)
{
    showFailedContactMessage(purple_account_get_connection(m_account), errorMessage);
}

void PurpleTdClient::renameContact(const char *buddyName, const char *newAlias)
{
    UserId userId = purpleBuddyNameToUserId(buddyName);
    if (!userId.valid()) {
        purple_debug_warning(config::pluginId, "Cannot rename %s: not a valid id\n", buddyName);
        return;
    }

    // Only renamed: whoever our phone number was shared with stays so, and no one else is added
    std::string firstName, lastName;
    getNamesFromAlias(newAlias, firstName, lastName);
    m_transceiver.sendQuery(makeAddContact(userId, "", firstName, lastName, false), nullptr);
}

// Its messages and files that TDLib keeps here, the chat taken out of the chat list; Telegram keeps
// them for the others
void PurpleTdClient::deleteLocalChat(ChatId chatId)
{
    m_data.setChatDeleted(chatId, true);
    auto history = td::td_api::make_object<td::td_api::deleteChatHistory>();
    history->chat_id_               = chatId.value();
    history->remove_from_chat_list_ = true;
    history->revoke_                = false;
    m_transceiver.sendQuery(std::move(history), nullptr);
    auto files = td::td_api::make_object<td::td_api::optimizeStorage>();
    files->size_           = 0;
    files->ttl_            = 0;
    files->count_          = 0;
    files->immunity_delay_ = 0;
    files->chat_ids_.push_back(chatId.value());
    files->chat_limit_     = 1;
    m_transceiver.sendQuery(std::move(files), nullptr);
}

// A buddy removed, a contact or not: nothing of the chat with them stays here, and a contact is one
// no longer
void PurpleTdClient::removeContactAndPrivateChat(const std::string &buddyName, bool contact)
{
    const td::td_api::chat *chat         = nullptr;
    UserId                  userId       = purpleBuddyNameToUserId(buddyName.c_str());
    SecretChatId            secretChatId = purpleBuddyNameToSecretChatId(buddyName.c_str());

    if (userId.valid())
        chat = m_data.getPrivateChatByUserId(userId);
    else if (secretChatId.valid())
        chat = m_data.getChatBySecretChat(secretChatId);

    ChatId chatId;
    if (chat) {
        chatId = getId(*chat);
        chat   = nullptr;
        // Prevent accidentally re-creating buddy if any updateChat* or updateUser arrives
        m_data.deleteChat(chatId);
        deleteLocalChat(chatId);
    }
    wipeChatTraces(m_account, chatId, buddyName, PURPLE_CONV_TYPE_IM);

    if (userId.valid() && contact) {
        auto removeContact = td::td_api::make_object<td::td_api::removeContacts>();
        removeContact->user_ids_.push_back(userId.value());
        m_transceiver.sendQuery(std::move(removeContact), nullptr);
    }

    if (secretChatId.valid()) {
        auto closeChat = td::td_api::make_object<td::td_api::closeSecretChat>(secretChatId.value());
        m_transceiver.sendQuery(std::move(closeChat), nullptr);
    }
}

void PurpleTdClient::getUsers(const char *username, std::vector<const td::td_api::user *> &users)
{
    users = getUsersByPurpleName(username, m_data, nullptr);
    // Our own messages are under our alias, whose menu asks about us by it. An id is only whose it is,
    // whatever the alias: a buddy's is asked about while they are not known yet.
    if (users.empty() && !isUserIdName(username) && !strcmp(username, purple_account_get_name_for_display(m_account)))
        users = getUsersByPurpleName(purple_account_get_username(m_account), m_data, nullptr);
}

std::string PurpleTdClient::getChatMemberAlias(const char *name)
{
    UserId                  userId = purpleBuddyNameToUserId(name);
    const td::td_api::user *user   = userId.valid() ? m_data.getUser(userId) : nullptr;
    return user ? m_data.getDisplayName(*user) : std::string();
}

std::string PurpleTdClient::getChatMemberImName(const char *name)
{
    UserId                  userId = purpleBuddyNameToUserId(name);
    const td::td_api::user *user   = userId.valid() ? m_data.getUser(userId) : nullptr;
    if (!user)
        return std::string();
    // As private chats' conversations are named: by id, the user's buddy, added if need be, showing
    // their name
    return addTransientBuddy(m_data, *user);
}

bool PurpleTdClient::joinChat(const char *chatName, bool lookUp)
{
    ChatId                  id       = getTdlibChatId(chatName);
    const td::td_api::chat *chat     = m_data.getChat(id);
    int32_t                 purpleId = m_data.getPurpleChatId(id);
    PurpleConvChat         *conv     = nullptr;

    if (!chat) {
        // Either the user is actively trying to join non-existent chat (for example by entering
        // a chat ID when joining with pidgin), or this is the pidgin auto-rejoin that usually
        // happens before we get info about telegram chats.
        // Check if the latter is the case and if it is, schedule to rejoin when telegram chat appears
        PurpleConversation *baseConv = purple_find_conversation_with_account(PURPLE_CONV_TYPE_CHAT,
                                                                             chatName, m_account);
        bool left = baseConv && purple_conv_chat_has_left(purple_conversation_get_chat_data(baseConv));
        if (left) {
            purple_debug_misc(config::pluginId, "Scheduling to rejoin group chat %s - "
                              "no telegram chat found at the moment\n", chatName);
            m_data.addExpectedChat(id);
        }
        // Not told of, though all the chats have been by now, the tab kept from before too: TDLib
        // may have it stored all the same
        if (lookUp && id.valid() && m_chatListReady)
            lookUpChat(id, chatName);
        else if (!left)
            purple_debug_warning(config::pluginId, "No telegram chat found for purple name %s\n", chatName);
    } else if (purpleId) {
        // One not joined is shown all the same, as a link to it would, to be read
        if (!m_data.isGroupChatWithMembership(*chat))
            purple_debug_misc(config::pluginId, "Showing chat %s (%s), not joined\n", chatName, chat->title_.c_str());
        conv = getChatConversation(m_data, *chat, purpleId);
        if (conv)
            purple_conversation_present(purple_conv_chat_get_conversation(conv));
    }

    return conv != nullptr;
}

int PurpleTdClient::sendGroupMessage(int purpleChatId, const char *message, MessageId replyTo)
{
    const td::td_api::chat *chat = m_data.getChatByPurpleId(purpleChatId);

    if (!chat)
        purple_debug_warning(config::pluginId, "No chat found for purple id %d\n", purpleChatId);
    else if (!m_data.isGroupChatWithMembership(*chat))
        purple_debug_misc(config::pluginId, "purple id %d (chat %s) is not a group we a member of\n",
                             purpleChatId, chat->title_.c_str());
    else {
        // Into a tab that ends where its chat does, not after a gap
        ::showNewestMessages(m_data, getId(*chat));
        return transmitMessage(getId(*chat), message, m_data, &PurpleTdClient::sendMessageResponse, replyTo);
    }

    return -1;
}

void PurpleTdClient::joinChatByInviteLink(const char *inviteLink)
{
    auto     request   = td::td_api::make_object<td::td_api::joinChatByInviteLink>(inviteLink);
    uint64_t requestId = m_transceiver.sendQuery(std::move(request), &PurpleTdClient::joinChatResponse);
    m_data.addPendingRequest<GroupJoinRequest>(requestId, inviteLink, GroupJoinRequest::Type::InviteLink);
}

void PurpleTdClient::joinChatResponse(uint64_t requestId, td::td_api::object_ptr<td::td_api::Object> object)
{
    std::unique_ptr<GroupJoinRequest> request = m_data.getPendingRequest<GroupJoinRequest>(requestId);
    int32_t                           resultId = object ? object->get_id() : 0;
    std::string                       notJoined;
#if TDLIB_API_CHAT_JOIN_RESULT
    // Not joined, though not for an error: told so, and what to do
    if (resultId == td::td_api::chatJoinResultRequestSent::ID) {
        // TRANSLATOR: Dialog, title
        purple_notify_info(purple_account_get_connection(m_account), _("Asked to join the chat"),
                           // TRANSLATOR: Dialog, content
                           _("The chat's administrators have to approve it."), nullptr);
        return;
    }
    if (resultId == td::td_api::chatJoinResultGuardBotApprovalRequired::ID)
        // TRANSLATOR: Error dialog, content, after "Failed to join chat: "
        notJoined = _("a bot has to approve it, in Telegram's own app");
    else if (resultId == td::td_api::chatJoinResultDeclined::ID)
        // TRANSLATOR: Error dialog, content, after "Failed to join chat: "
        notJoined = _("declined by the chat's bot");
    bool joined = (resultId == td::td_api::chatJoinResultSuccess::ID);
#else
    bool joined = (resultId == td::td_api::chat::ID) || (resultId == td::td_api::ok::ID);
#endif
    if (joined) {
        // If the chat was added with something like "Add chat" function from Pidgin, the chat in
        // contact list was created without id component (for if there was the id component,
        // tgprpl_chat_join would not have called PurpleTdClient::joinChatByLink).

        // So when updateNewChat came prior to this response (as it must have), a new chat with
        // correct id component (but without invite link component) was added to the contact list
        // by PurpleTdClient::addChat calling updateBasicGroupChat, or whatever happens for
        // supergroups.

        // Therefore, remove the original manually added chat, and keep the auto-added one.
        // Furthermore, user could have added same chat like that multiple times, in which case
        // remove all of them.
        if (request) {
            if (!request->joinString.empty()) {
                std::vector<PurpleChat *> obsoleteChats = findChatsByJoinString(request->joinString);
                for (PurpleChat *chat: obsoleteChats)
                    purple_blist_remove_chat(chat);
            }
            // Conversation window for the chat should be presented. If joining by invite link, it
            // will happen automatically due to messageChatJoinByLink message. If joining a public
            // group, conversation window needs to be created explicitly instead
            if (request->type == GroupJoinRequest::Type::Username) {
                const td::td_api::chat *chat     = m_data.getChat(request->chatId);
                int32_t                 purpleId = m_data.getPurpleChatId(request->chatId);
                if (chat)
                    getChatConversation(m_data, *chat, purpleId);
            }
        }
    } else {
        if (request && (request->type == GroupJoinRequest::Type::Moved)) {
            const td::td_api::chat *chat = m_data.getChat(request->chatId);
            if (chat)
                returnToTransientGroup(PURPLE_BLIST_NODE(purple_blist_find_chat(m_account,
                                                                                getPurpleChatName(*chat).c_str())));
        }
        // TRANSLATOR: Error dialog, content
        std::string message = formatMessage(_("Failed to join chat: {}"),
                                            notJoined.empty() ? getDisplayedError(object) : notJoined);
        // TRANSLATOR: Error dialog, title
        purple_notify_error(purple_account_get_connection(m_account), _("Failed to join chat"),
                            message.c_str(), nullptr);
    }
}

// A chat with messages in Pidgin's log can be opened from the buddy list, though not joined, or with
// someone not a contact, which is not otherwise in it: by an entry until the program quits, as for
// one opened. The log's directories go by the conversations' names, chat<id> and id<user>; those
// of older versions, by titles, cannot be told by chat.
void PurpleTdClient::showLoggedChats()
{
    gchar      *logDir     = purple_log_get_log_dir(PURPLE_LOG_IM, "id0", m_account);
    gchar      *accountDir = logDir ? g_path_get_dirname(logDir) : nullptr;
    GDir       *dir        = accountDir ? g_dir_open(accountDir, 0, nullptr) : nullptr;
    const char *entry;
    while (dir && (entry = g_dir_read_name(dir))) {
        ChatId      chatId;
        std::string name = entry;
        if (g_str_has_suffix(entry, ".chat")) {
            name.erase(name.size() - strlen(".chat"));
            chatId = getTdlibChatId(name.c_str());
            // As the plugin names a conversation, not a title that begins like such a name
            if (!chatId.valid() || (name != "chat" + std::to_string(chatId.value())) ||
                purple_blist_find_chat(m_account, name.c_str()))
                continue;
        } else {
            // A private chat has its user's id
            UserId userId = purpleBuddyNameToUserId(entry);
            if (!userId.valid() || (name != getPurpleBuddyName(userId)) || purple_find_buddy(m_account, entry))
                continue;
            chatId = ChatId::fromString(entry + strlen("id"));
        }
        auto request = td::td_api::make_object<td::td_api::getChat>();
        request->chat_id_ = chatId.value();
        m_transceiver.sendQuery(std::move(request), [this, chatId](uint64_t, TdObjectPtr object) {
            loggedChatLookedUp(chatId, std::move(object));
        });
    }
    if (dir)
        g_dir_close(dir);
    g_free(accountDir);
    g_free(logDir);
}

void PurpleTdClient::loggedChatLookedUp(ChatId chatId, TdObjectPtr object)
{
    const td::td_api::chat *chat = m_data.getChat(chatId);
    if (!object || (object->get_id() != td::td_api::chat::ID) || !chat) {
        purple_debug_misc(config::pluginId, "Logged chat %" G_GINT64_FORMAT " not known to TDLib: %s\n",
                          chatId.value(), getDisplayedError(object).c_str());
        return;
    }
    // Told of by now, it may have its entry already, or have been deleted meanwhile
    if (m_data.isChatDeleted(chatId))
        return;
    const td::td_api::user *user = m_data.getUserByPrivateChat(*chat);
    if (user) {
        if (!isDeletedUser(*user) && !purple_find_buddy(m_account, getPurpleBuddyName(*user).c_str()))
            addTransientBuddy(m_data, *user);
    } else if (isGroupChat(*chat) &&
               !purple_blist_find_chat(m_account, getPurpleChatName(*chat).c_str()))
        addTransientChat(m_data, *chat);
}

void PurpleTdClient::lookUpChat(ChatId chatId, const std::string &chatName)
{
    purple_debug_misc(config::pluginId, "Asking TDLib for chat %s, not told of\n", chatName.c_str());
    auto request = td::td_api::make_object<td::td_api::getChat>();
    request->chat_id_ = chatId.value();
    m_transceiver.sendQuery(std::move(request), [this, chatId, chatName](uint64_t, TdObjectPtr object) {
        chatLookedUp(chatId, chatName, std::move(object), false);
    });
}

void PurpleTdClient::chatLookedUp(ChatId chatId, const std::string &chatName, td::td_api::object_ptr<td::td_api::Object> object,
                                  bool byName)
{
    // TDLib tells of a chat it returns with updateNewChat first. A public name may since have gone
    // to another chat.
    if (object && (object->get_id() == td::td_api::chat::ID) &&
        (getId(static_cast<const td::td_api::chat &>(*object)) == chatId) && m_data.getChat(chatId))
    {
        const td::td_api::chat *chat = m_data.getChat(chatId);
        purple_debug_misc(config::pluginId, "Chat %s found %s, in %zu lists\n", chatName.c_str(),
                          byName ? "by its public name" : "by its id", chat->positions_.size());
        if (!joinChat(chatName.c_str(), false))
            // TRANSLATOR: Error dialog, title
            purple_notify_error(purple_account_get_connection(m_account), _("Failed to join chat"),
                                // TRANSLATOR: Error dialog, content
                                _("You are no longer a member of this group or channel"), nullptr);
        return;
    }
    purple_debug_misc(config::pluginId, "Chat %s not found %s: %s\n", chatName.c_str(),
                      byName ? "by its public name" : "by its id", getDisplayedError(object).c_str());
    PurpleChat *purpleChat = byName ? nullptr : purple_blist_find_chat(m_account, chatName.c_str());
    const char *publicName = purpleChat ? purple_blist_node_get_string(PURPLE_BLIST_NODE(purpleChat),
                                                                       BuddyOptions::PublicName)
                                        : nullptr;
    if (publicName && *publicName) {
        auto request = td::td_api::make_object<td::td_api::searchPublicChat>();
        request->username_ = publicName;
        m_transceiver.sendQuery(std::move(request), [this, chatId, chatName](uint64_t, TdObjectPtr object) {
            chatLookedUp(chatId, chatName, std::move(object), true);
        });
        return;
    }
    // TRANSLATOR: Error dialog, title
    purple_notify_error(purple_account_get_connection(m_account), _("Failed to join chat"),
                        // TRANSLATOR: Error dialog, content
                        _("Telegram does not know this group or channel"), nullptr);
}

// The latest link each account was handed: only that one is followed on, as TDLib answers, or
// tried again, not one handed to it before, which would take the tab back from it
static std::map<std::string, unsigned> g_latestLinks;
static unsigned                        g_linkSerial = 0;

bool PurpleTdClient::isLatestLink(unsigned serial)
{
    auto latest = g_latestLinks.find(purple_account_get_username(m_account));
    if ((latest != g_latestLinks.end()) && (latest->second == serial))
        return true;
    purple_debug_misc(config::pluginId, "Link %u given up for a later one\n", serial);
    return false;
}

void PurpleTdClient::openLink(const std::string &link)
{
    unsigned serial = ++g_linkSerial;
    g_latestLinks[purple_account_get_username(m_account)] = serial;
    purple_debug_misc(config::pluginId, "Following link %u: %s\n", serial, link.c_str());
    auto request = td::td_api::make_object<td::td_api::getInternalLinkType>();
    request->link_ = link;
    m_transceiver.sendQuery(std::move(request),
        [this, link, serial](uint64_t, TdObjectPtr object) {
            if (isLatestLink(serial))
                linkTypeResponse(link, serial, std::move(object));
        });
}

void PurpleTdClient::linkTypeResponse(const std::string &link, unsigned serial, TdObjectPtr object)
{
    switch (object ? object->get_id() : 0) {
    case td::td_api::internalLinkTypeMessage::ID: {
        auto request  = td::td_api::make_object<td::td_api::getMessageLinkInfo>();
        request->url_ = static_cast<const td::td_api::internalLinkTypeMessage &>(*object).url_;
        m_transceiver.sendQuery(std::move(request),
            [this, link, serial](uint64_t, TdObjectPtr object) {
                if (isLatestLink(serial))
                    messageLinkResponse(link, serial, std::move(object));
            });
        break;
    }
    case td::td_api::internalLinkTypePublicChat::ID: {
        auto request       = td::td_api::make_object<td::td_api::searchPublicChat>();
        request->username_ = static_cast<const td::td_api::internalLinkTypePublicChat &>(*object).chat_username_;
        m_transceiver.sendQuery(std::move(request),
            [this, link, serial](uint64_t, TdObjectPtr object) {
                if (isLatestLink(serial))
                    publicChatFound(link, serial, std::move(object));
            });
        break;
    }
    case td::td_api::internalLinkTypeChatInvite::ID: {
        std::string invite = static_cast<const td::td_api::internalLinkTypeChatInvite &>(*object).invite_link_;
        m_transceiver.sendQuery(td::td_api::make_object<td::td_api::checkChatInviteLink>(invite),
            [this, link, serial, invite](uint64_t, TdObjectPtr object) {
                if (isLatestLink(serial))
                    inviteLinkChecked(link, serial, invite, std::move(object));
            });
        break;
    }
    case td::td_api::error::ID:
        linkNotFollowed(link, getDisplayedError(object));
        break;
    default:
        // TRANSLATOR: Error dialog, secondary content, after a Telegram link was handed to Pidgin, as by a web browser.
        linkNotFollowed(link, _("Only links to chats and to their messages can be followed here."));
        break;
    }
}

namespace {
struct InviteToJoin {
    std::string accountName;
    std::string inviteLink;
};
}

static void joinInvitedChat(void *data, int)
{
    std::unique_ptr<InviteToJoin> invite(static_cast<InviteToJoin *>(data));
    PurpleTdClient *client = PurpleTdClient::findConnected(invite->accountName.c_str());
    if (client)
        client->joinChatByInviteLink(invite->inviteLink.c_str());
}

static void keepFromChat(void *data, int)
{
    delete static_cast<InviteToJoin *>(data);
}

// The chat invited to is shown, if Telegram gives it before joining, else joining it is offered
void PurpleTdClient::inviteLinkChecked(const std::string &link, unsigned serial, const std::string &inviteLink,
                                       TdObjectPtr object)
{
    if (!object || (object->get_id() != td::td_api::chatInviteLinkInfo::ID)) {
        linkNotFollowed(link, getDisplayedError(object));
        return;
    }
    const auto &info = static_cast<const td::td_api::chatInviteLinkInfo &>(*object);
    if (m_data.getChat(getChatId(info))) {
        showLinkedChat(link, serial, getChatId(info), MessageId::invalid);
        return;
    }
    // TRANSLATOR: Dialog, primary content, after a link inviting to a group or channel was clicked. Argument is its name.
    std::string question = formatMessage(_("Join {}?"), info.title_);
    std::string details  = info.description_;
    if (info.member_count_ > 0)
        // TRANSLATOR: Dialog, secondary content, how many members a group invited to has
        details += (details.empty() ? "" : "\n\n") + formatMessage(_("{} members"), std::to_string(info.member_count_));
    auto *invite = new InviteToJoin{purple_account_get_username(m_account), inviteLink};
    // TRANSLATOR: Dialog title, after a link inviting to a group or channel was clicked
    purple_request_action(purple_account_get_connection(m_account), _("Invitation"), question.c_str(), details.c_str(),
                          1, // default: cancel
                          m_account, nullptr, nullptr, invite, 2,
                          // TRANSLATOR: Dialog button, joining the group or channel invited to, or asking to, where admins approve who joins. The underscore marks accelerator keys; the alternative is "_Cancel".
                          info.creates_join_request_ ? _("_Ask to join") :
                                                       // TRANSLATOR: Dialog button, joining the group or channel invited to. The underscore marks accelerator keys; the alternative is "_Cancel".
                                                       _("_Join"),
                          PURPLE_CALLBACK(joinInvitedChat), _("_Cancel"), PURPLE_CALLBACK(keepFromChat));
}

void PurpleTdClient::openInvitation(const std::string &inviteLink, bool join)
{
    if (join)
        joinChatByInviteLink(inviteLink.c_str());
    else
        openLink(inviteLink);
}

// TDLib tells of a chat it returns with updateNewChat first
void PurpleTdClient::publicChatFound(const std::string &link, unsigned serial, TdObjectPtr object)
{
    if (!object || (object->get_id() != td::td_api::chat::ID)) {
        linkNotFollowed(link, getDisplayedError(object));
        return;
    }
    showLinkedChat(link, serial, getId(static_cast<const td::td_api::chat &>(*object)), MessageId::invalid);
}

namespace {
// A link to a message of a chat busy being filled or fetched, followed once it is not
struct LinkRetry {
    std::string accountName;
    std::string link;
    unsigned    serial;
    ChatId      chatId;
    MessageId   messageId;
    unsigned    tries;
};
}

static gboolean retryLink(gpointer data)
{
    std::unique_ptr<LinkRetry> retry(static_cast<LinkRetry *>(data));
    PurpleTdClient *client = PurpleTdClient::findConnected(retry->accountName.c_str());
    if (client && client->isLatestLink(retry->serial))
        client->showLinkedChat(retry->link, retry->serial, retry->chatId, retry->messageId, retry->tries);
    return G_SOURCE_REMOVE;
}

void PurpleTdClient::showLinkedChat(const std::string &link, unsigned serial, ChatId chatId, MessageId messageId,
                                    unsigned tries)
{
    // As long as a tab just opened is waited for to be filled
    enum { RETRY_MS = 1000, MAX_TRIES = 61 };
    const td::td_api::chat *chat = m_data.getChat(chatId);
    switch (chat ? showLinkedMessage(m_data, *chat, messageId) : LinkedMessageShown::NoConversation) {
    case LinkedMessageShown::Shown:
        break;
    case LinkedMessageShown::Busy:
        if (tries + 1 < MAX_TRIES)
            g_timeout_add(RETRY_MS, retryLink, new LinkRetry{purple_account_get_username(m_account), link, serial,
                                                             chatId, messageId, tries + 1});
        else
            // TRANSLATOR: Error dialog, secondary content, after a Telegram link was handed to Pidgin, as by a web browser.
            linkNotFollowed(link, _("The chat's messages were still being fetched. Try the link again later."));
        break;
    case LinkedMessageShown::NoConversation:
        // TRANSLATOR: Error dialog, secondary content, after a Telegram link was handed to Pidgin, as by a web browser.
        linkNotFollowed(link, _("The chat cannot be shown in a conversation."));
        break;
    }
}

void PurpleTdClient::messageLinkResponse(const std::string &link, unsigned serial, TdObjectPtr object)
{
    if (!object || (object->get_id() != td::td_api::messageLinkInfo::ID)) {
        linkNotFollowed(link, getDisplayedError(object));
        return;
    }
    const auto &info = static_cast<const td::td_api::messageLinkInfo &>(*object);
    if (!m_data.getChat(getChatId(info))) {
        // TRANSLATOR: Error dialog, secondary content, after a Telegram link was handed to Pidgin, as by a web browser.
        linkNotFollowed(link, _("The chat of the message is not accessible."));
        return;
    }
    showLinkedChat(link, serial, getChatId(info), info.message_ ? getId(*info.message_) : MessageId::invalid);
    if (!info.message_)
        // TRANSLATOR: Information dialog, secondary content, after a Telegram link was handed to Pidgin and its chat shown.
        purple_notify_info(purple_account_get_connection(m_account), config::pluginName, link.c_str(),
                           _("The message is not found: it may have been deleted."));
}

void PurpleTdClient::linkNotFollowed(const std::string &link, const std::string &reason)
{
    purple_debug_misc(config::pluginId, "Not following link %s: %s\n", link.c_str(), reason.c_str());
    // TRANSLATOR: Error dialog, title, after a Telegram link was handed to Pidgin, as by a web browser.
    purple_notify_error(purple_account_get_connection(m_account), _("Cannot follow the link"), link.c_str(),
                        reason.c_str());
}

void PurpleTdClient::joinChatByGroupName(const char *joinString, const char *groupName)
{
    auto     request   = td::td_api::make_object<td::td_api::searchPublicChat>(groupName);
    uint64_t requestId = m_transceiver.sendQuery(std::move(request), &PurpleTdClient::joinGroupSearchChatResponse);
    m_data.addPendingRequest<GroupJoinRequest>(requestId, joinString, GroupJoinRequest::Type::Username);
}

void PurpleTdClient::joinGroupSearchChatResponse(uint64_t requestId, td::td_api::object_ptr<td::td_api::Object> object)
{
    std::unique_ptr<GroupJoinRequest> request = m_data.getPendingRequest<GroupJoinRequest>(requestId);
    if (object && (object->get_id() == td::td_api::chat::ID)) {
        const td::td_api::chat &chat = static_cast<const td::td_api::chat &>(*object);
        if (chat.type_ && ((chat.type_->get_id() == td::td_api::chatTypeBasicGroup::ID) ||
                           (chat.type_->get_id() == td::td_api::chatTypeSupergroup::ID))) {
            auto     joinRequest = td::td_api::make_object<td::td_api::joinChat>(chat.id_);
            uint64_t requestId   = m_transceiver.sendQuery(std::move(joinRequest), &PurpleTdClient::joinChatResponse);
            m_data.addPendingRequest<GroupJoinRequest>(requestId, request ? request->joinString : std::string(),
                                                       GroupJoinRequest::Type::Username, getId(chat));
        } else
            // TRANSLATOR: Error dialog, title
            purple_notify_error(purple_account_get_connection(m_account), _("Failed to join chat"),
                                // TRANSLATOR: Error dialog, content
                                _("The name belongs to a user, not a group"), nullptr);
    } else {
        // TRANSLATOR: Error dialog, content, argument is a reason (text)
        std::string message = formatMessage(_("Could not find group: {}"), getDisplayedError(object));
        // TRANSLATOR: Error dialog, title
        purple_notify_error(purple_account_get_connection(m_account), _("Failed to join chat"),
                            message.c_str(), nullptr);
    }
}

void PurpleTdClient::createGroup(const char *name, int type,
                                 const std::vector<std::string> &basicGroupMembers)
{
    td::td_api::object_ptr<td::td_api::Function> request;
    if (type == GROUP_TYPE_BASIC) {
        auto createRequest = td::td_api::make_object<td::td_api::createNewBasicGroupChat>();
        createRequest->title_ = name;

        std::string errorMessage;
        if (basicGroupMembers.empty()) {
            // TRANSLATOR: Error dialog, secondary content
            errorMessage = _("Cannot create basic group without additional members");
        }
        for (const std::string &memberName: basicGroupMembers) {
            UserId userId = purpleBuddyNameToUserId(memberName.c_str());
            if (isUserIdName(memberName.c_str())) {
                if (!userId.valid() || !m_data.getUser(userId)) {
                    errorMessage = formatMessage(_("No known user with id {}"), memberName.substr(2));
                }
            } else {
                std::vector<const td::td_api::user*> users;
                m_data.getUsersByDisplayName(memberName.c_str(), users);
                if (users.size() == 1)
                    userId = getId(*users[0]);
                else if (users.empty()) {
                    // TRANSLATOR: Error dialog, secondary content, argument is a username
                    errorMessage = formatMessage(_("No known user by the name '{}'"), memberName);
                } else
                    errorMessage = getUserLookupError(users, memberName);
            }
            if (!errorMessage.empty())
                break;
            createRequest->user_ids_.push_back(userId.value());
        }

        if (!errorMessage.empty())
            purple_notify_error(purple_account_get_connection(m_account),
                                // TRANSLATOR: Error dialog, title
                                _("Failed to create group"),
                                // TRANSLATOR: Error dialog, primary content
                                _("Invalid group members"),
                                errorMessage.c_str());
        else
            request = std::move(createRequest);
    } else if ((type == GROUP_TYPE_SUPER) || (type == GROUP_TYPE_CHANNEL)) {
        auto createRequest = td::td_api::make_object<td::td_api::createNewSupergroupChat>();
        createRequest->title_ = name;
        createRequest->is_channel_ = (type == GROUP_TYPE_CHANNEL);
        request = std::move(createRequest);
    }

    if (request) {
        // Same as for joining by invite link
        std::vector<PurpleChat *> obsoleteChats = findChatsByNewGroup(name, type);
        for (PurpleChat *chat: obsoleteChats)
            purple_blist_remove_chat(chat);

        m_transceiver.sendQuery(std::move(request), nullptr);
    }
}

BasicGroupMembership PurpleTdClient::getBasicGroupMembership(const char *purpleChatName)
{
    ChatId                        chatId     = getTdlibChatId(purpleChatName);
    const td::td_api::chat       *chat       = m_data.getChat(chatId);
    BasicGroupId                  groupId    = chat ? getBasicGroupId(*chat) : BasicGroupId::invalid;
    const td::td_api::basicGroup *basicGroup = groupId.valid() ? m_data.getBasicGroup(groupId) : nullptr;

    if (basicGroup) {
        if (basicGroup->status_ && (basicGroup->status_->get_id() == td::td_api::chatMemberStatusCreator::ID))
            return BasicGroupMembership::Creator;
        return BasicGroupMembership::NonCreator;
    }
    return BasicGroupMembership::Invalid;
}

bool PurpleTdClient::canDeleteForOthers(const char *purpleChatName)
{
    ChatId                        chatId     = getTdlibChatId(purpleChatName);
    const td::td_api::chat       *chat       = m_data.getChat(chatId);
    if (!chat || !chat->can_be_deleted_for_all_users_)
        return false;
    BasicGroupId                  basicId    = getBasicGroupId(*chat);
    SupergroupId                  superId    = getSupergroupId(*chat);
    const td::td_api::basicGroup *basicGroup = basicId.valid() ? m_data.getBasicGroup(basicId) : nullptr;
    const td::td_api::supergroup *supergroup = superId.valid() ? m_data.getSupergroup(superId) : nullptr;
    int32_t                       members    = basicGroup ? basicGroup->member_count_ :
                                               supergroup ? supergroup->member_count_ : 0;
    return members > 1;
}

void PurpleTdClient::leaveGroup(const std::string &purpleChatName, bool deleteSupergroup, bool forOthers)
{
    ChatId                  chatId = getTdlibChatId(purpleChatName.c_str());
    const td::td_api::chat *chat   = m_data.getChat(chatId);
    if (!chat) return;

    bool member = m_data.isGroupChatWithMembership(*chat);
    bool forAll = deleteSupergroup && member && chat->can_be_deleted_for_all_users_ && forOthers;
    if (deleteSupergroup) {
        deleteLocalChat(chatId);
        wipeChatTraces(m_account, chatId, purpleChatName, PURPLE_CONV_TYPE_CHAT);
        // One not joined is left as it is on Telegram
        if (!member)
            return;
    }
    if (forAll) {
        auto deletion = td::td_api::make_object<td::td_api::deleteChat>();
        deletion->chat_id_ = chatId.value();
        m_transceiver.sendQuery(std::move(deletion), &PurpleTdClient::deleteSupergroupResponse);
        return;
    }
    // Only left, as one someone else owns, or kept for the others: what we saw of it stays, as deleting
    // it would not
    auto leave = td::td_api::make_object<td::td_api::leaveChat>();
    leave->chat_id_ = chatId.value();
    m_transceiver.sendQuery(std::move(leave), nullptr);
}

void PurpleTdClient::deleteSupergroupResponse(uint64_t, td::td_api::object_ptr<td::td_api::Object> object)
{
    if (!object || (object->get_id() != td::td_api::ok::ID)) {
        std::string errorMessage = getDisplayedError(object);
        purple_notify_error(m_account,
                            // TRANSLATOR: Error dialog, title
                            _("Failed to delete group or channel"),
                            errorMessage.c_str(), nullptr);
    }
}

void PurpleTdClient::setGroupDescription(int purpleChatId, const char *description)
{
    const td::td_api::chat *chat = m_data.getChatByPurpleId(purpleChatId);
    if (!chat) {
        purple_debug_warning(config::pluginId, "Unknown libpurple chat id %d\n", purpleChatId);
        return;
    }

    if (isGroupChat(*chat)) {
        auto request = td::td_api::make_object<td::td_api::setChatDescription>();
        request->chat_id_ = chat->id_;
        request->description_ =  description ? description : "";
        m_transceiver.sendQuery(std::move(request), &PurpleTdClient::setGroupDescriptionResponse);
    }
}

void PurpleTdClient::setGroupDescriptionResponse(uint64_t, td::td_api::object_ptr<td::td_api::Object> object)
{
    if (!object || (object->get_id() != td::td_api::ok::ID)) {
        std::string message = getDisplayedError(object);
        purple_notify_error(m_account,
                            // TRANSLATOR: Error dialog, title
                            _("Failed to set group description"),
                            message.c_str(), nullptr);
    }
}

void PurpleTdClient::kickUserFromChat(PurpleConversation *conv, const char *name)
{
    int purpleChatId = purple_conv_chat_get_id(PURPLE_CONV_CHAT(conv));
    const td::td_api::chat *chat = m_data.getChatByPurpleId(purpleChatId);

    if (!chat) {
        // Unlikely error message not worth translating
        purple_conversation_write(conv, "", "Chat not found", PURPLE_MESSAGE_NO_LOG, time(nullptr));
        return;
    }

    std::vector<const td::td_api::user *> users = getUsersByPurpleName(name, m_data, "kick user", true);
    if (users.size() != 1) {
        // TRANSLATOR: In-chat error message, argument is a reason (text)
        std::string message = formatMessage(_("Cannot kick user: {}"), getUserLookupError(users, name));
        purple_conversation_write(conv, "", message.c_str(), PURPLE_MESSAGE_NO_LOG, 0);
        return;
    }

    auto setStatusRequest = td::td_api::make_object<td::td_api::setChatMemberStatus>();
    setStatusRequest->chat_id_ = chat->id_;
    setStatusRequest->member_id_ = td::td_api::make_object<td::td_api::messageSenderUser>(users[0]->id_);
    setStatusRequest->status_ = td::td_api::make_object<td::td_api::chatMemberStatusLeft>();

    uint64_t requestId = m_transceiver.sendQuery(std::move(setStatusRequest), &PurpleTdClient::chatActionResponse);
    m_data.addPendingRequest<ChatActionRequest>(requestId, ChatActionRequest::Type::Kick, getId(*chat));
}

// Why someone was not added to a group, in words for Telegram's errors that say it
static std::string getInviteError(const td::td_api::object_ptr<td::td_api::Object> &object)
{
    std::string error;
    if (object && (object->get_id() == td::td_api::error::ID))
        error = static_cast<const td::td_api::error &>(*object).message_;
    if (error == "USER_PRIVACY_RESTRICTED")
        // TRANSLATOR: In-chat error message, after "Cannot add user to group:"
        return _("they take invitations to groups only from their contacts; send them the group's invite link instead");
    if (error == "USER_ALREADY_PARTICIPANT")
        // TRANSLATOR: In-chat error message, after "Cannot add user to group:"
        return _("they are in the group already");
    if (error == "USER_NOT_MUTUAL_CONTACT")
        // TRANSLATOR: In-chat error message, after "Cannot add user to group:"
        return _("they left the group recently, or are not your mutual contact");
    if (error == "USER_CHANNELS_TOO_MUCH")
        // TRANSLATOR: In-chat error message, after "Cannot add user to group:"
        return _("they are in too many groups already");
    if ((error == "USER_BLOCKED") || (error == "YOU_BLOCKED_USER"))
        // TRANSLATOR: In-chat error message, after "Cannot add user to group:"
        return _("one of you has blocked the other");
    return getDisplayedError(object);
}

void PurpleTdClient::chatActionResponse(uint64_t requestId, td::td_api::object_ptr<td::td_api::Object> object)
{
    std::unique_ptr<ChatActionRequest> request = m_data.getPendingRequest<ChatActionRequest>(requestId);
    if (!request) return;

    int32_t expectedId = 0;
    switch (request->type) {
        case ChatActionRequest::Type::Kick:
            expectedId = td::td_api::ok::ID;
            break;
        case ChatActionRequest::Type::Invite:
            // Done, but for those whose privacy settings let only their contacts add them
            expectedId = td::td_api::failedToAddMembers::ID;
            break;
        case ChatActionRequest::Type::GenerateInviteLink:
            expectedId = td::td_api::chatInviteLink::ID;
            break;
    }

    if (!object || (object->get_id() != expectedId)) {
        const td::td_api::chat *chat = m_data.getChat(request->chatId);
        if (chat) {
            std::string message = getDisplayedError(object);
            switch (request->type) {
                case ChatActionRequest::Type::Kick:
                    // TRANSLATOR: In-chat error message, argument is a reason (text)
                    message = formatMessage(_("Cannot kick user: {}"), message);
                    break;
                case ChatActionRequest::Type::Invite:
                    // TRANSLATOR: In-chat error message, argument is a reason (text)
                    message = formatMessage(_("Cannot add user to group: {}"), getInviteError(object));
                    break;
                case ChatActionRequest::Type::GenerateInviteLink:
                    // TRANSLATOR: In-chat error message, argument is a reason (text)
                    message = formatMessage(_("Cannot generate invite link: {}"), message);
                    break;
            }
            showChatNotification(m_data, *chat, message.c_str());
        }
    } else if (request->type == ChatActionRequest::Type::Invite) {
        const td::td_api::chat *chat = m_data.getChat(request->chatId);
        if (chat && !static_cast<const td::td_api::failedToAddMembers &>(*object).failed_to_add_members_.empty()) {
            // TRANSLATOR: In-chat error message, argument is a reason (text)
            std::string message = formatMessage(_("Cannot add user to group: {}"),
                                                // TRANSLATOR: In-chat error message, after "Cannot add user to group:"
                                                std::string(_("they take invitations to groups only from their contacts; send them the group's invite link instead")));
            showChatNotification(m_data, *chat, message.c_str());
        }
    } else {
        if (request->type == ChatActionRequest::Type::GenerateInviteLink) {
            const td::td_api::chatInviteLink &inviteLink = static_cast<const td::td_api::chatInviteLink &>(*object);
            const td::td_api::chat *chat = m_data.getChat(request->chatId);
            if (chat)
                showChatNotification(m_data, *chat, inviteLink.invite_link_.c_str());
        }
    }
}

// How many people found by a name to add to a group are offered
static constexpr int32_t SEARCH_LIMIT = 50;

void PurpleTdClient::addUserToChat(int purpleChatId, const char *name)
{
    const td::td_api::chat *chat = m_data.getChatByPurpleId(purpleChatId);
    if (!chat) {
        purple_debug_warning(config::pluginId, "Unknown libpurple chat id %d\n", purpleChatId);
        return;
    }
    if (!isGroupChat(*chat))
        return;

    std::vector<const td::td_api::user *> users = getUsersByPurpleName(name, m_data, "invite user", true);
    std::vector<UserId> found;
    for (const td::td_api::user *user: users)
        found.push_back(getId(*user));
    // By id, as the plugin names users, only those known
    if (found.empty() && isUserIdName(name)) {
        // TRANSLATOR: In-chat error message, argument is a reason (text)
        std::string message = formatMessage(_("Cannot add user to group: {}"), getUserLookupError(users, name));
        showChatNotification(m_data, *chat, message.c_str(), PURPLE_MESSAGE_NO_LOG);
    } else if (found.empty())
        searchInvitee(getId(*chat), name);
    else
        chooseInvitee(getId(*chat), name, found);
}

void PurpleTdClient::inviteToChat(ChatId chatId, UserId userId)
{
    auto request = td::td_api::make_object<td::td_api::addChatMember>();
    request->chat_id_ = chatId.value();
    request->user_id_ = userId.value();
    uint64_t requestId = m_transceiver.sendQuery(std::move(request), &PurpleTdClient::chatActionResponse);
    m_data.addPendingRequest<ChatActionRequest>(requestId, ChatActionRequest::Type::Invite, chatId);
}

// Users of the results, each once, in their order
static void addFoundUsers(std::vector<UserId> &found, const std::vector<UserId> &more)
{
    for (UserId userId: more)
        if (std::find(found.begin(), found.end(), userId) == found.end())
            found.push_back(userId);
}

// Telegram does not search all of its users by name: a phone number finds one, if they let it; a
// name, the contacts and the chats that go by it, then whoever has it as a @username
void PurpleTdClient::searchInvitee(ChatId chatId, const std::string &name)
{
    if (isPhoneNumber(name.c_str())) {
        auto request           = td::td_api::make_object<td::td_api::searchUserByPhoneNumber>();
        request->phone_number_ = name;
        request->only_local_   = false;
        m_transceiver.sendQuery(std::move(request), [this, chatId, name](uint64_t, TdObjectPtr object) {
            std::vector<UserId> found;
            if (object && (object->get_id() == td::td_api::user::ID))
                found.push_back(getId(static_cast<const td::td_api::user &>(*object)));
            chooseInvitee(chatId, name, found);
        });
        return;
    }
    auto request    = td::td_api::make_object<td::td_api::searchContacts>();
    request->query_ = name;
    request->limit_ = SEARCH_LIMIT;
    m_transceiver.sendQuery(std::move(request), [this, chatId, name](uint64_t, TdObjectPtr object) {
        std::vector<UserId> found;
        if (object && (object->get_id() == td::td_api::users::ID)) {
            const td::td_api::users &users = static_cast<const td::td_api::users &>(*object);
            for (unsigned i = 0; i < users.user_ids_.size(); i++)
                found.push_back(getUserId(users, i));
        }
        searchInviteeInChats(chatId, name, std::move(found));
    });
}

void PurpleTdClient::searchInviteeInChats(ChatId chatId, const std::string &name, std::vector<UserId> found)
{
    // Field by field, as TDLib 1.8.48 has no filter by type, which would be the second argument
    auto request    = td::td_api::make_object<td::td_api::searchChatsOnServer>();
    request->query_ = name;
    request->limit_ = SEARCH_LIMIT;
    m_transceiver.sendQuery(std::move(request), [this, chatId, name, found](uint64_t, TdObjectPtr object) mutable {
        std::vector<UserId> more;
        if (object && (object->get_id() == td::td_api::chats::ID))
            for (unsigned i = 0; i < static_cast<const td::td_api::chats &>(*object).chat_ids_.size(); i++) {
                const td::td_api::chat *chat = m_data.getChat(getChatId(static_cast<const td::td_api::chats &>(*object), i));
                UserId                  user = chat ? getUserIdByPrivateChat(*chat) : UserId::invalid;
                if (user.valid())
                    more.push_back(user);
            }
        addFoundUsers(found, more);
        searchInviteeByUsername(chatId, name, std::move(found));
    });
}

void PurpleTdClient::searchInviteeByUsername(ChatId chatId, const std::string &name, std::vector<UserId> found)
{
    // Usernames are of 5 letters, digits or underscores at least
    std::string username = (!name.empty() && (name[0] == '@')) ? name.substr(1) : name;
    if ((username.size() < 5) || (username.find_first_not_of("abcdefghijklmnopqrstuvwxyz"
                                                              "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") != std::string::npos)) {
        chooseInvitee(chatId, name, found);
        return;
    }
    auto request       = td::td_api::make_object<td::td_api::searchPublicChat>();
    request->username_ = username;
    m_transceiver.sendQuery(std::move(request), [this, chatId, name, found](uint64_t, TdObjectPtr object) mutable {
        if (object && (object->get_id() == td::td_api::chat::ID)) {
            UserId user = getUserIdByPrivateChat(static_cast<const td::td_api::chat &>(*object));
            if (user.valid())
                addFoundUsers(found, {user});
        }
        chooseInvitee(chatId, name, found);
    });
}

// Whom to add, of those found, as the list of them has it
void PurpleTdClient::chooseInvitee(ChatId chatId, const std::string &name, const std::vector<UserId> &found)
{
    const td::td_api::chat *chat = m_data.getChat(chatId);
    if (!chat)
        return;
    std::vector<UserId>  userIds;
    std::vector<Invitee> invitees;
    // Not the user, nor whoever the group's tab lists as in it already
    const td::td_api::user *self = m_data.getUserByPhone(purple_account_get_username(m_account));
    PurpleConvChat         *conv = findChatConversation(m_account, *chat);
    bool                    inGroup = false;
    bool                    loose   = false;
    for (UserId userId: found) {
        const td::td_api::user *user = m_data.getUser(userId);
        bool member = user && ((user == self) || (conv && purple_conv_chat_find_user(conv, getPurpleBuddyName(*user).c_str())));
        inGroup     = inGroup || member;
        if (!user || member)
            continue;
        Invitee invitee;
        invitee.label = m_data.getDisplayName(*user);
        if (user->usernames_ && !user->usernames_->active_usernames_.empty())
            invitee.details = "@" + user->usernames_->active_usernames_.front();
        if (!user->phone_number_.empty())
            invitee.details += (invitee.details.empty() ? "+" : ", +") + user->phone_number_;
        // Found by what was typed exactly: the name a contact is saved by, a @username, the phone
        // number, which Telegram finds only its owner by, or the id. Not a name someone else gave
        // themselves, nor a username typed as one: anyone may go by "Mom".
        bool        exact = (user->is_contact_ && (invitee.label == name)) || (getPurpleBuddyName(*user) == name) ||
                            isPhoneNumber(name.c_str());
        const char *typed = name.c_str() + ((name[0] == '@') ? 1 : 0);
        if (user->usernames_ && (user->is_contact_ || (name[0] == '@')))
            for (const std::string &username: user->usernames_->active_usernames_)
                exact = exact || !g_ascii_strcasecmp(username.c_str(), typed);
        loose = loose || !exact;
        userIds.push_back(userId);
        invitees.push_back(std::move(invitee));
    }
    // Those found only in the group already, it says so
    std::string noneFound = inGroup ? _("they are in the group already") :
                            // TRANSLATOR: In-chat error message, after "Cannot add user to group:"
                            _("No one found by that name: Telegram finds people by phone number or @username, besides your contacts and chats");
    // The list may be answered once the account is gone: its client is looked for again then
    std::string accountName = purple_account_get_username(m_account);
    chooseInvitees(m_data.purpleAccount, chat->title_, name, invitees, noneFound, loose,
                   [accountName, chatId, userIds](const std::vector<size_t> &indices) {
                       PurpleTdClient *client = findConnected(accountName.c_str());
                       for (size_t index: indices)
                           if (client && (index < userIds.size()))
                               client->inviteToChat(chatId, userIds[index]);
                   },
                   [accountName, chatId](const std::string &reason) {
                       PurpleTdClient         *client = findConnected(accountName.c_str());
                       const td::td_api::chat *chat   = client ? client->m_data.getChat(chatId) : nullptr;
                       // TRANSLATOR: In-chat error message, argument is a reason (text)
                       std::string message = formatMessage(_("Cannot add user to group: {}"), escapeForDisplay(reason));
                       if (chat)
                           showChatNotification(client->m_data, *chat, message.c_str(), PURPLE_MESSAGE_NO_LOG);
                   });
}

void PurpleTdClient::showInviteLink(const std::string& purpleChatName)
{
    ChatId                  chatId = getTdlibChatId(purpleChatName.c_str());
    const td::td_api::chat *chat   = m_data.getChat(chatId);
    if (!chat) {
        purple_debug_warning(config::pluginId, "chat %s not found\n", purpleChatName.c_str());
        return;
    }
    BasicGroupId basicGroupId = getBasicGroupId(*chat);
    SupergroupId supergroupId = getSupergroupId(*chat);
    const td::td_api::basicGroupFullInfo *basicGroupInfo = basicGroupId.valid() ? m_data.getBasicGroupInfo(basicGroupId) : nullptr;
    const td::td_api::supergroupFullInfo *supergroupInfo = supergroupId.valid() ? m_data.getSupergroupInfo(supergroupId) : nullptr;
    bool fullInfoKnown = false;
    std::string inviteLink;

    if (basicGroupId.valid()) {
        fullInfoKnown = (basicGroupInfo != nullptr);
        if (basicGroupInfo && basicGroupInfo->invite_link_ && isInviteLinkActive(*basicGroupInfo->invite_link_))
            inviteLink = basicGroupInfo->invite_link_->invite_link_;
    }
    if (supergroupId.valid()) {
        fullInfoKnown = (supergroupInfo != nullptr);
        if (supergroupInfo && supergroupInfo->invite_link_ && isInviteLinkActive(*supergroupInfo->invite_link_))
            inviteLink = supergroupInfo->invite_link_->invite_link_;
    }

    // A public group or channel has an address that needs no invitation
    const td::td_api::supergroup *supergroup = supergroupId.valid() ? m_data.getSupergroup(supergroupId) : nullptr;
    if (supergroup && supergroup->usernames_ && !supergroup->usernames_->active_usernames_.empty()) {
        std::string publicLink = "https://t.me/" + supergroup->usernames_->active_usernames_.front();
        showChatNotification(m_data, *chat, publicLink.c_str());
        return;
    }

    // Only those allowed to invite can make an invitation
    const td::td_api::ChatMemberStatus *status = nullptr;
    if (supergroup)
        status = supergroup->status_.get();
    else if (basicGroupId.valid() && m_data.getBasicGroup(basicGroupId))
        status = m_data.getBasicGroup(basicGroupId)->status_.get();
    bool canInvite = status &&
        ((status->get_id() == td::td_api::chatMemberStatusCreator::ID) ||
         ((status->get_id() == td::td_api::chatMemberStatusAdministrator::ID) &&
          static_cast<const td::td_api::chatMemberStatusAdministrator &>(*status).rights_ &&
          static_cast<const td::td_api::chatMemberStatusAdministrator &>(*status).rights_->can_invite_users_));

    if (!inviteLink.empty())
        showChatNotification(m_data, *chat, inviteLink.c_str());
    else if (!canInvite)
        // TRANSLATOR: In-chat error message, after "Show invite link" was chosen for a chat that has none
        showChatNotification(m_data, *chat, _("This chat has no public link or invite link, and only its administrators can create one"));
    else if (fullInfoKnown) {
        auto linkRequest = td::td_api::make_object<td::td_api::createChatInviteLink>();
        linkRequest->chat_id_ = chat->id_;
        uint64_t requestId = m_transceiver.sendQuery(std::move(linkRequest), &PurpleTdClient::chatActionResponse);
        m_data.addPendingRequest<ChatActionRequest>(requestId, ChatActionRequest::Type::GenerateInviteLink, getId(*chat));
    } else
        // Unlikely error message not worth translating
        showChatNotification(m_data, *chat, "Failed to get invite link, full info not known");
}

void PurpleTdClient::getGroupChatList(PurpleRoomlist *roomlist)
{

    GList *fields = nullptr;
    PurpleRoomlistField *f = purple_roomlist_field_new(PURPLE_ROOMLIST_FIELD_STRING, "",
                                                       getChatNameComponent(), TRUE);
    fields = g_list_append (fields, f);
    // "description" is hard-coded in bitlbee as possible field for chat topic
    // TRANSLATOR: Groupchat infobox key
    f = purple_roomlist_field_new(PURPLE_ROOMLIST_FIELD_STRING, _("Description"), "description", FALSE);
    fields = g_list_append (fields, f);
    purple_roomlist_set_fields (roomlist, fields);

    purple_roomlist_set_in_progress(roomlist, TRUE);
    if (m_chatListReady) {
        std::vector<const td::td_api::chat *> chats;
        m_data.getChats(chats);
        populateGroupChatList(roomlist, chats, m_data);
    } else {
        purple_roomlist_ref(roomlist);
        m_pendingRoomLists.push_back(roomlist);
    }
}

void PurpleTdClient::checkTempFileUploads()
{
    // Files left from an earlier session: once the chats are known, see which messages TDLib is still
    // sending. Pending messages are kept locally, so an error means the message is gone.
    std::vector<std::pair<ChatId, int64_t>> messages;
    m_data.getTempFileUploads(messages);
    for (const auto &message: messages) {
        auto getMessageReq = td::td_api::make_object<td::td_api::getMessage>();
        getMessageReq->chat_id_    = message.first.value();
        getMessageReq->message_id_ = message.second;
        uint64_t requestId = m_transceiver.sendQuery(std::move(getMessageReq),
                                                     &PurpleTdClient::tempFileCheckResponse);
        m_data.addPendingRequest<TempFileCheckRequest>(requestId, message.first, message.second);
    }
}

void PurpleTdClient::tempFileCheckResponse(uint64_t requestId, td::td_api::object_ptr<td::td_api::Object> object)
{
    std::unique_ptr<TempFileCheckRequest> request = m_data.getPendingRequest<TempFileCheckRequest>(requestId);
    if (!request)
        return;

    // Still being sent: the file is needed yet
    if (object && (object->get_id() == td::td_api::message::ID) &&
        static_cast<const td::td_api::message &>(*object).sending_state_ &&
        (static_cast<const td::td_api::message &>(*object).sending_state_->get_id() ==
         td::td_api::messageSendingStatePending::ID))
        return;
    // No answer that says the message is gone: the file is kept, to be asked about at the next login.
    // TDLib documents getMessage as returning 404 when the message does not exist, and nothing more:
    // any other error, 400 included, may be passing, and a file deleted too early cannot be sent.
    if (!object || ((object->get_id() == td::td_api::error::ID) &&
                    (static_cast<const td::td_api::error &>(*object).code_ != 404)))
    {
        purple_debug_misc(config::pluginId, "Cannot tell whether message %" G_GINT64_FORMAT " is still sent\n",
                          request->messageId);
        return;
    }
    // Gone, sent, or failed for good: nothing will read the file any more
    removeTempFile(request->chatId, request->messageId);
}

void PurpleTdClient::removeTempFile(ChatId chatId, int64_t messageId)
{
    std::string path = m_data.extractTempFileUpload(chatId, messageId);
    if (!path.empty()) {
        purple_debug_misc(config::pluginId, "Removing temporary file %s\n", path.c_str());
        remove(path.c_str());
    }
}

void PurpleTdClient::setTwoFactorAuth(const char *oldPassword, const char *newPassword,
                                    const char *hint, const char *email)
{
    auto setPassword = td::td_api::make_object<td::td_api::setPassword>();
    if (oldPassword)
        setPassword->old_password_ = oldPassword;
    if (newPassword)
        setPassword->new_password_ = newPassword;
    if (hint)
        setPassword->new_hint_ = hint;
    setPassword->set_recovery_email_address_ = (email && *email);
    if (email)
        setPassword->new_recovery_email_address_ = email;

    m_transceiver.sendQuery(std::move(setPassword), &PurpleTdClient::setTwoFactorAuthResponse);
}

void PurpleTdClient::requestRecoveryEmailConfirmation(const std::string &emailInfo)
{
    // TRANSLATOR: 2FA setup confirmation dialog, secondary content, argument is an e-mail description (address and code length)
    std::string secondary = formatMessage(_("Password will be changed after new e-mail is confirmed\n{}"), emailInfo);
    PurpleConnection *gc = purple_account_get_connection(m_account);
    // TRANSLATOR: 2FA setup confirmation dialog, title
    purple_request_input(gc, _("Two-factor authentication"),
                         // TRANSLATOR: 2FA setup confirmation dialog, primary content
                         _("Enter verification code received in the e-mail"), secondary.c_str(),
                         nullptr,  // default value
                         FALSE, // multiline input
                         FALSE, // masked input
                         nullptr,
                         // TRANSLATOR: 2FA setup confirmation dialog, alternative is "_Cancel". The underscore marks accelerator keys, they must be different!
                         _("_OK"), G_CALLBACK(PurpleTdClient::verifyRecoveryEmail),
                         // TRANSLATOR: 2FA setup confirmation dialog, alternative is "_OK". The underscore marks accelerator keys, they must be different!
                         _("_Cancel"), nullptr,
                         purple_connection_get_account(gc),
                         nullptr, // buddy
                         nullptr, // conversation
                         this);
}

static void notifyPasswordChangeSuccess(PurpleAccount *account, const td::td_api::passwordState &passwordState)
{
    // TRANSLATOR: 2FA success notification, title
    purple_notify_info(account, _("Two-factor authentication"),
                        // TRANSLATOR: 2FA success notification, primary content
                        passwordState.has_password_ ? _("Password set") :
                                                      // TRANSLATOR: 2FA success notification, primary content
                                                      _("Password cleared"),
                        // TRANSLATOR: 2FA success notification, secondary content
                        passwordState.has_recovery_email_address_ ? _("Recovery e-mail is configured") :
                                                                    // TRANSLATOR: 2FA success notification, secondary content
                                                                    _("No recovery e-mail configured"));
}

void PurpleTdClient::setTwoFactorAuthResponse(uint64_t, td::td_api::object_ptr<td::td_api::Object> object)
{
    if (object && (object->get_id() == td::td_api::passwordState::ID)) {
        const td::td_api::passwordState &passwordState = static_cast<const td::td_api::passwordState &>(*object);
        if (passwordState.recovery_email_address_code_info_) {
            // TRANSLATOR: 2FA setup confirmation dialog, e-mail description
            std::string emailInfo = formatMessage(_("Code sent to {0} (length: {1})"),
                                                  {passwordState.recovery_email_address_code_info_->email_address_pattern_,
                                                   std::to_string(passwordState.recovery_email_address_code_info_->length_)});
            requestRecoveryEmailConfirmation(emailInfo);
        } else
            notifyPasswordChangeSuccess(m_account, passwordState);
    } else {
        std::string errorMessage = getDisplayedError(object);
        // TRANSLATOR: 2FA failure notification, title
        purple_notify_error(m_account, _("Two-factor authentication"),
                            // TRANSLATOR: 2FA failure notification, primary content
                            _("Failed to set password"), errorMessage.c_str());
    }
}

void PurpleTdClient::verifyRecoveryEmail(PurpleTdClient *self, const char *code)
{
    auto checkCode = td::td_api::make_object<td::td_api::checkRecoveryEmailAddressCode>();
    if (code)
        checkCode->code_ = code;
    self->m_transceiver.sendQuery(std::move(checkCode), &PurpleTdClient::verifyRecoveryEmailResponse);
}

void PurpleTdClient::verifyRecoveryEmailResponse(uint64_t, td::td_api::object_ptr<td::td_api::Object> object)
{
    if (object && (object->get_id() == td::td_api::passwordState::ID)) {
        const td::td_api::passwordState &passwordState = static_cast<const td::td_api::passwordState &>(*object);
        if (passwordState.recovery_email_address_code_info_) {
            if (passwordState.recovery_email_address_code_info_->length_ > 0) {
                // Not expected to happen, so not worth translating
                std::string emailInfo = formatMessage("E-mail address: {}",
                                                      passwordState.recovery_email_address_code_info_->email_address_pattern_);
                purple_notify_info(m_account, _("Two-factor authentication"),
                                   "For some reason, new confirmation code was sent", emailInfo.c_str());
            } else
                // TRANSLATOR: 2FA failure notification, title
                purple_notify_error(m_account, _("Two-factor authentication"),
                                    // TRANSLATOR: 2FA failure notification, content
                                    _("Looks like the code was wrong"), nullptr);
        } else
            notifyPasswordChangeSuccess(m_account, passwordState);
    } else {
        // Shouldn't really happen, so not worth translating. The only reasonable failure is wrong
        // code, which is handled elsewhere.
        std::string errorMessage = getDisplayedError(object);
        purple_notify_error(m_account, "Two-factor authentication",
                            "Failed to verify recovery e-mail", errorMessage.c_str());
    }
}

void PurpleTdClient::sendFileToChat(PurpleXfer *xfer, const char *purpleName,
                                    PurpleConversationType type, int purpleChatId)
{
    const char *filename = purple_xfer_get_local_filename(xfer);
    const td::td_api::user *privateUser = nullptr;
    const td::td_api::chat *chat        = nullptr;

    if (type == PURPLE_CONV_TYPE_IM) {
        SecretChatId secretChatId = purpleBuddyNameToSecretChatId(purpleName);
        if (secretChatId.valid())
            chat = m_data.getChatBySecretChat(secretChatId);
        else {
            std::vector<const td::td_api::user *> users = getUsersByPurpleName(purpleName, m_data, "send message");
            if (users.size() == 1) {
                privateUser = users[0];
                chat = m_data.getPrivateChatByUserId(getId(*privateUser));
            }
        }
    } else if (type == PURPLE_CONV_TYPE_CHAT)
        chat = m_data.getChatByPurpleId(purpleChatId);

    if (filename && chat)
        startDocumentUpload(getId(*chat), filename, xfer, m_data, &PurpleTdClient::uploadResponse);
    else if (filename && privateUser) {
        purple_debug_misc(config::pluginId, "Requesting private chat for user id %d\n", (int)privateUser->id_);
        auto createChat = makeCreatePrivateChat(privateUser->id_);
        uint64_t requestId = m_transceiver.sendQuery(std::move(createChat), &PurpleTdClient::sendMessageCreatePrivateChatResponse);
        purple_xfer_ref(xfer);
        m_data.addPendingRequest<NewPrivateChatForMessage>(requestId, purpleName, xfer);
    } else {
        if (!filename)
            purple_debug_warning(config::pluginId, "Failed to send file, no file name\n");
        else if (!chat)
            purple_debug_warning(config::pluginId, "Failed to send file %s, chat not found\n", filename);
        purple_xfer_cancel_local(xfer);
    }
}

void PurpleTdClient::sendMessageCreatePrivateChatResponse(uint64_t requestId, td::td_api::object_ptr<td::td_api::Object> object)
{
    std::unique_ptr<NewPrivateChatForMessage> request = m_data.getPendingRequest<NewPrivateChatForMessage>(requestId);
    if (!request) return;
    auto chat = (object && (object->get_id() == td::td_api::chat::ID)) ?
                static_cast<const td::td_api::chat *>(object.get()) : nullptr;

    if (request->fileUpload) {
        if (purple_xfer_is_canceled(request->fileUpload)) {
            // User cancelled the upload really fast
        } else if (chat) {
            const char *filename = purple_xfer_get_local_filename(request->fileUpload);
            if (filename)
                startDocumentUpload(getId(*chat), filename, request->fileUpload, m_data,
                                    &PurpleTdClient::uploadResponse);
            else
                purple_xfer_cancel_local(request->fileUpload);
        } else {
            std::string message = getDisplayedError(object);
            purple_xfer_cancel_local(request->fileUpload);
            purple_xfer_error(purple_xfer_get_type(request->fileUpload), m_account,
                              request->username.c_str(), message.c_str());
        }

        purple_xfer_unref(request->fileUpload);
    } else {
        std::string errorMessage;

        if (chat) {
            // Into a tab that ends where its chat does, not after a gap
            ::showNewestMessages(m_data, getId(*chat));
            int ret = transmitMessage(getId(*chat), request->message.c_str(), m_data,
                                      &PurpleTdClient::sendMessageResponse);
            // Messages copied from libpurple
            if (ret == -E2BIG) {
                // TRANSLATOR: In-chat error message
                errorMessage = _("Unable to send message: The message is too large.");
            } else if (ret < 0) {
                // TRANSLATOR: In-chat error message
                errorMessage = _("Unable to send message.");
            }
        } else {
            // TRANSLATOR: In-chat(?) error message, argument is an error description (text)
            errorMessage = formatMessage(_("Failed to open chat: {}"), getDisplayedError(object));
        }

        if (!errorMessage.empty())
            showMessageTextIm(m_data, request->username.c_str(), nullptr, errorMessage.c_str(),
                              time(nullptr), PURPLE_MESSAGE_ERROR);
    }
}

void PurpleTdClient::uploadResponse(uint64_t requestId, td::td_api::object_ptr<td::td_api::Object> object)
{
    std::unique_ptr<UploadRequest> request = m_data.getPendingRequest<UploadRequest>(requestId);
    const td::td_api::file        *file    = objectAs<td::td_api::file>(object);


    if (request) {
        if (file)
            startDocumentUploadProgress(request->chatId, request->xfer, request->kind,
                                        std::move(request->thumbnail), *file, m_data,
                                        &PurpleTdClient::sendMessageResponse);
        else
            uploadResponseError(request->xfer, getDisplayedError(object), m_data);
    }
}

std::vector<const PastedAttachment *> PurpleTdClient::addPasted(const ClipboardContent &content)
{
    return ::addPasted(m_data.pastedAttachments, content);
}

PlaceholderUse PurpleTdClient::findPasted(const std::string &placeholder)
{
    return ::findPasted(m_data.pastedAttachments, placeholder);
}

void PurpleTdClient::cancelUpload(PurpleXfer *xfer)
{
    ChatId    chatId;
    MessageId messageId;
    if (m_data.extractSendingUpload(xfer, chatId, messageId)) {
        purple_debug_misc(config::pluginId, "Cancelling the sending of %s\n", purple_xfer_get_local_filename(xfer));
        // Uploaded, its message not sent yet: deleting it stops that
        deleteMessage(chatId, messageId, true);
        purple_xfer_unref(xfer);
        return;
    }
    int32_t fileId;
    // Not known yet, the upload or its message not answered: their responses find the transfer
    // cancelled. Or it was cancelled for an error, and there is nothing more to do.
    if (!m_data.getFileIdForTransfer(xfer, fileId))
        return;
    purple_debug_misc(config::pluginId, "Cancelling upload of %s (file id %d)\n",
                      purple_xfer_get_local_filename(xfer), fileId);
    m_data.removeFileTransfer(fileId);
    purple_xfer_unref(xfer);
}

bool PurpleTdClient::startVoiceCall(const char *buddyName)
{
    std::vector<const td::td_api::user *> users = getUsersByPurpleName(buddyName, m_data, "start voice call");
    if (users.size() != 1) {
        std::string errorMessage = getUserLookupError(users, buddyName);
        showMessageTextIm(m_data, buddyName, nullptr, errorMessage.c_str(), time(nullptr), PURPLE_MESSAGE_ERROR);
        return false;
    }

    return initiateCall(users.front()->id_, m_data);
}

bool PurpleTdClient::terminateCall(PurpleConversation *)
{
    if (!m_data.hasActiveCall())
        return false;

    discardCurrentCall(m_data);
    return true;
}

void PurpleTdClient::createSecretChat(const char* buddyName)
{
    std::vector<const td::td_api::user *> users = getUsersByPurpleName(buddyName, m_data, "create secret chat");
    if (users.size() != 1) {
        // TRANSLATOR: Failure notification, content; the argument is why, such as that the user is not found.
        std::string message = formatMessage(_("Cannot create secret chat: {}"), getUserLookupError(users, buddyName));
        purple_notify_error(purple_account_get_connection(m_account),
                            // TRANSLATOR: Failure notification, title
                            _("Failed to create secret chat"),
                            message.c_str(), nullptr);

        return;
    }

    auto request = td::td_api::make_object<td::td_api::createNewSecretChat>(getId(*users[0]).value());
    m_transceiver.sendQuery(std::move(request), nullptr);
}

void PurpleTdClient::setUserBlocked(UserId userId, bool blocked)
{
    purple_debug_misc(config::pluginId, "%s user %" G_GINT64_FORMAT "\n", blocked ? "Blocking" : "Unblocking",
                      userId.value());
    auto request = td::td_api::make_object<td::td_api::setMessageSenderBlockList>();
    request->sender_id_ = td::td_api::make_object<td::td_api::messageSenderUser>(userId.value());
    if (blocked)
        request->block_list_ = td::td_api::make_object<td::td_api::blockListMain>();
    m_transceiver.sendQuery(std::move(request), [this, userId, blocked](uint64_t, TdObjectPtr object) {
        if (object && (object->get_id() == td::td_api::ok::ID))
            return;
        // Pidgin's list goes back to what it was
        noteUserBlocked(userId, !blocked);
        std::string name = m_data.getDisplayName(userId);
        purple_notify_error(nullptr, config::pluginName,
                            blocked ?
                            // TRANSLATOR: Error dialog, primary content. Argument is a user's name.
                            formatMessage(_("Cannot block {}"), name).c_str() :
                            // TRANSLATOR: Error dialog, primary content. Argument is a user's name.
                            formatMessage(_("Cannot unblock {}"), name).c_str(),
                            getDisplayedError(object).c_str());
    });
}

// Pidgin's list of blocked users follows Telegram's, without telling the server back
void PurpleTdClient::noteUserBlocked(UserId userId, bool blocked)
{
    std::string name = getPurpleBuddyName(userId);
    if (blocked)
        purple_privacy_deny_add(m_data.purpleAccount, name.c_str(), TRUE);
    else
        purple_privacy_deny_remove(m_data.purpleAccount, name.c_str(), TRUE);
}

namespace {
struct UserRequest {
    std::string accountName;
    UserId      userId;
};
}

void PurpleTdClient::askBlockUser(UserId userId)
{
    auto *request = new UserRequest{purple_account_get_username(m_data.purpleAccount), userId};
    auto  confirmed = [](void *data, int) {
        std::unique_ptr<UserRequest> request(static_cast<UserRequest *>(data));
        PurpleAccount *account = purple_accounts_find(request->accountName.c_str(), config::pluginId);
        // Through Pidgin's list of blocked users, which tells the server
        if (account)
            purple_privacy_deny_add(account, getPurpleBuddyName(request->userId).c_str(), FALSE);
    };
    auto cancelled = [](void *data, int) { delete static_cast<UserRequest *>(data); };
    std::string name = m_data.getDisplayName(userId);
    // TRANSLATOR: Block dialog, primary content. Argument is a user's name.
    std::string question = formatMessage(_("Block {}?"), name);
    // TRANSLATOR: Block dialog, title
    purple_request_action(nullptr, _("Block user"), question.c_str(),
                          // TRANSLATOR: Block dialog, secondary content
                          _("They will not be able to write to you or call you."),
                          1, // default: cancel
                          m_data.purpleAccount,
                          getPurpleBuddyName(userId).c_str(),
                          nullptr, // conversation
                          request, 2,
                          // TRANSLATOR: Block dialog, alternative is "_Cancel". The underscore marks accelerator keys, they must be different!
                          _("_Block"), PURPLE_CALLBACK(+confirmed),
                          // TRANSLATOR: Block dialog, alternative is "_Block". The underscore marks accelerator keys, they must be different!
                          _("_Cancel"), PURPLE_CALLBACK(+cancelled));
}

ChatId PurpleTdClient::getPrivateChatId(UserId userId)
{
    const td::td_api::chat *chat = userId.valid() ? m_data.getPrivateChatByUserId(userId) : nullptr;
    return chat ? getId(*chat) : ChatId();
}

std::string PurpleTdClient::getReportLabel(const std::string &name)
{
    // TRANSLATOR: Item of the menus of a contact, a group, a conversation's tab and a message; it asks why, in a dialog or more. Argument is the name of the person, group or channel reported.
    return formatMessage(_("Report {} to Telegram…"), name);
}

std::string PurpleTdClient::getChatTitle(ChatId chatId)
{
    const td::td_api::chat *chat = m_data.getChat(chatId);
    if (!chat)
        return std::string();
    // A person by their name, as their tab and buddy have it: TDLib may give their chat no title
    std::string name = isPrivateChat(*chat) ? m_data.getDisplayName(getUserIdByPrivateChat(*chat)) : std::string();
    return name.empty() ? chat->title_ : name;
}

bool PurpleTdClient::canSendPoll(ChatId chatId) const
{
#if TDLIB_API_POLL_MEDIA
    const td::td_api::chat *chat = m_data.getChat(chatId);
    if (!chat || getSecretChatId(*chat).valid() || !canPostTo(m_data, *chat))
        return false;
    if (isPrivateChat(*chat)) {
        UserId                  userId = getUserIdByPrivateChat(*chat);
        const td::td_api::user *user   = m_data.getUser(userId);
        return (userId.value() == m_data.options.myUserId) ||
               (user && user->type_ && (user->type_->get_id() == td::td_api::userTypeBot::ID));
    }
    // A member, not an administrator, as the group lets members, or this one
    bool                                isChannel = false;
    const td::td_api::ChatMemberStatus *status = getOwnStatus(m_data, *chat, isChannel);
    if (status && (status->get_id() == td::td_api::chatMemberStatusRestricted::ID)) {
        const auto &restricted = static_cast<const td::td_api::chatMemberStatusRestricted &>(*status);
        return restricted.permissions_ && restricted.permissions_->can_send_polls_;
    }
    if (status && (status->get_id() == td::td_api::chatMemberStatusMember::ID))
        return !chat->permissions_ || chat->permissions_->can_send_polls_;
    return true;
#else
    return false;
#endif
}

void PurpleTdClient::createPoll(ChatId chatId)
{
    const td::td_api::chat *chat = m_data.getChat(chatId);
    if (!chat)
        return;
    PollLimits limits;
    limits.descriptionLength = m_data.options.maxCaptionLength;
    limits.maxOptions        = m_data.options.maxPollOptions;
    limits.maxOpenPeriod     = m_data.options.maxPollPeriod;
    limits.maxCountries      = m_data.options.maxPollCountries;
    getOwnStatus(m_data, *chat, limits.channel);
    std::string accountName = purple_account_get_username(m_data.purpleAccount);
    // TRANSLATOR: Title of the window to make a poll in. The argument is the chat's name.
    openPollWindow(formatMessage(_("New poll in {}"), getChatTitle(chatId)), limits,
                   [accountName, chatId](const PollDraft &draft) -> std::string {
                       // Gone offline, or away, while it was being made
                       PurpleTdClient *client = PurpleTdClient::findConnected(accountName.c_str());
                       if (!client)
                           // TRANSLATOR: Poll window, error: the account is not connected now
                           return _("The account is offline: send the poll once it is connected again.");
                       return client->sendPoll(chatId, draft);
                   });
}

#if TDLIB_API_POLL_MEDIA
static td::td_api::object_ptr<td::td_api::formattedText> makePlainText(const std::string &text)
{
    auto result   = td::td_api::make_object<td::td_api::formattedText>();
    result->text_ = text;
    return result;
}
#endif

std::string PurpleTdClient::sendPoll([[maybe_unused]] ChatId chatId, [[maybe_unused]] const PollDraft &draft)
{
#if TDLIB_API_POLL_MEDIA
    // Removed, or deleted here, while the poll was being made: a refusal would then have no chat to
    // be told in
    if (!m_data.getChat(chatId) || m_data.isChatDeleted(chatId))
        // TRANSLATOR: Poll window, error: the chat the poll was being made for was removed meanwhile
        return _("This chat is no longer in the account's list.");
    auto poll = td::td_api::make_object<td::td_api::inputMessagePoll>();
    poll->question_ = makePlainText(draft.question);
    for (const std::string &text: draft.options) {
        auto option   = td::td_api::make_object<td::td_api::inputPollOption>();
        option->text_ = makePlainText(text);
        poll->options_.push_back(std::move(option));
    }
    if (!draft.description.empty())
        poll->description_ = makePlainText(draft.description);
    poll->is_anonymous_              = draft.anonymous;
    poll->allows_multiple_answers_   = draft.multipleAnswers;
    poll->allows_revoting_           = draft.revoting;
    poll->members_only_              = draft.membersOnly;
    poll->country_codes_             = draft.countries;
    poll->shuffle_options_           = draft.shuffle;
    poll->hide_results_until_closes_ = draft.hideResults;
    if (draft.quiz) {
        auto quiz = td::td_api::make_object<td::td_api::inputPollTypeQuiz>();
        quiz->correct_option_ids_.assign(draft.correct.begin(), draft.correct.end());
        if (!draft.explanation.empty())
            quiz->explanation_ = makePlainText(draft.explanation);
        poll->type_ = std::move(quiz);
    } else {
        auto regular                   = td::td_api::make_object<td::td_api::inputPollTypeRegular>();
        regular->allow_adding_options_ = draft.addingOptions;
        poll->type_                    = std::move(regular);
    }
    poll->open_period_ = draft.openPeriod;
    poll->close_date_  = draft.closeDate;

    auto request                    = td::td_api::make_object<td::td_api::sendMessage>();
    request->chat_id_               = chatId.value();
    request->input_message_content_ = std::move(poll);
    uint64_t requestId = m_transceiver.sendQuery(std::move(request), &PurpleTdClient::sendMessageResponse);
    m_data.addPendingRequest<SendMessageRequest>(requestId, chatId, nullptr);
#endif
    return std::string();
}

bool PurpleTdClient::canReportChat(ChatId chatId)
{
    const td::td_api::chat *chat = m_data.getChat(chatId);
    // From the action bar, a report with nothing chosen, which TDLib takes as spam
    return chat && (chat->can_be_reported_ || canReportAsSpam(*chat));
}

// What is asked before a person, group or channel of that name is reported
std::string PurpleTdClient::getReportQuestion(const std::string &name)
{
    // TRANSLATOR: Question of the dialog asked before a person, group or channel is reported to Telegram. Argument is its name.
    return formatMessage(_("Report {} to Telegram?"), name);
}

namespace {
struct ReportConfirmation {
    std::string                            accountName;
    std::function<void(PurpleTdClient &)> report;
};
}

static void reportConfirmed(ReportConfirmation *confirmation, int)
{
    PurpleTdClient *client = PurpleTdClient::findConnected(confirmation->accountName.c_str());
    if (client)
        confirmation->report(*client);
    delete confirmation;
}

static void reportNotConfirmed(ReportConfirmation *confirmation, int)
{
    delete confirmation;
}

void PurpleTdClient::confirmReport(const std::string &question, std::function<void(PurpleTdClient &)> report)
{
    // A report may go out at once: Telegram takes one about someone not a contact as spam, without
    // asking why. It cannot be taken back, and a menu's item is picked by a stray click as well.
    auto *confirmation = new ReportConfirmation{purple_account_get_username(m_account), std::move(report)};
    // TRANSLATOR: Title of the dialog asked before something is reported to Telegram.
    purple_request_action(purple_account_get_connection(m_account), _("Report to Telegram"), question.c_str(),
                          // TRANSLATOR: Explanation in the dialog asked before something is reported to Telegram.
                          _("Telegram's moderators may be told at once, before any reason is asked, and a report cannot be taken back."),
                          1, m_account, nullptr, nullptr, confirmation, 2,
                          // TRANSLATOR: Button of the dialog asked before something is reported to Telegram; the alternative is "_Cancel". The underscore marks accelerator keys, they must be different!
                          _("_Report"), G_CALLBACK(reportConfirmed),
                          // TRANSLATOR: Button of the dialog asked before something is reported to Telegram; the alternative is "_Report". The underscore marks accelerator keys, they must be different!
                          _("_Cancel"), G_CALLBACK(reportNotConfirmed));
}

void PurpleTdClient::confirmReportChat(ChatId chatId)
{
    confirmReport(getReportQuestion(getChatTitle(chatId)),
                  [chatId](PurpleTdClient &client) { client.reportChat(chatId, {}); });
}

void PurpleTdClient::reportChat(ChatId chatId, const std::vector<MessageId> &messageIds, const std::string &optionId,
                                const std::string &text, ChatId reportedFrom)
{
    purple_debug_misc(config::pluginId, "Reporting chat %" G_GINT64_FORMAT " with %zu messages%s\n", chatId.value(),
                      messageIds.size(), optionId.empty() ? "" : ", a reason chosen");
    auto request = td::td_api::make_object<td::td_api::reportChat>();
    request->chat_id_   = chatId.value();
    request->option_id_ = optionId;
    request->text_      = text;
    for (MessageId messageId: messageIds)
        request->message_ids_.push_back(messageId.value());
    if (!reportedFrom.valid())
        reportedFrom = chatId;
    m_transceiver.sendQuery(std::move(request), [this, chatId, messageIds, reportedFrom](uint64_t, TdObjectPtr object) {
        reportChatResponse(chatId, messageIds, reportedFrom, std::move(object));
    });
}

void PurpleTdClient::reportSender(ChatId groupChatId, UserId userId)
{
    auto request = makeCreatePrivateChat(userId.value());
    m_transceiver.sendQuery(std::move(request), [this, groupChatId, userId](uint64_t, TdObjectPtr object) {
        if (!object || (object->get_id() != td::td_api::chat::ID)) {
            // TRANSLATOR: In-chat error, after a message's sender was to be reported; followed by the reason.
            reportMenuError(groupChatId, _("Cannot send the report"), object);
            return;
        }
        const auto             &chat  = static_cast<const td::td_api::chat &>(*object);
        const td::td_api::chat *group = m_data.getChat(groupChatId);
        if (!chat.can_be_reported_ && !canReportAsSpam(chat)) {
            std::string name = escapeForDisplay(m_data.getDisplayName(userId));
            if (group)
                // TRANSLATOR: In-chat notification, not logged, after a message's sender was to be reported. Argument is their name.
                showChatNotification(m_data, *group, formatMessage(_("Telegram takes no report about {} from here."),
                                                                   name).c_str(),
                                     PURPLE_MESSAGE_NO_LOG);
            return;
        }
        reportChat(getId(chat), {}, std::string(), std::string(), groupChatId);
    });
}

namespace {
// Not tied to the connection: the account is found again once the user answers
struct ReportRequest {
    std::string              accountName;
    ChatId                   chatId;
    std::vector<MessageId>   messageIds;
    ChatId                   reportedFrom;
    std::string              optionId;  // chosen already, when details are asked for
    std::vector<std::string> optionIds; // to choose from, in the order shown
};

void reportReasonChosen(void *data, PurpleRequestFields *fields)
{
    std::unique_ptr<ReportRequest> request(static_cast<ReportRequest *>(data));
    int             choice = purple_request_fields_get_choice(fields, "reason");
    PurpleTdClient *client = PurpleTdClient::findConnected(request->accountName.c_str());
    if (client && (choice >= 0) && (size_t(choice) < request->optionIds.size()))
        client->reportChat(request->chatId, request->messageIds, request->optionIds[choice], std::string(),
                           request->reportedFrom);
}

void reportDetailsGiven(void *data, const char *text)
{
    std::unique_ptr<ReportRequest> request(static_cast<ReportRequest *>(data));
    PurpleTdClient *client = PurpleTdClient::findConnected(request->accountName.c_str());
    if (client)
        client->reportChat(request->chatId, request->messageIds, request->optionId, text ? text : "",
                           request->reportedFrom);
}

void reportReasonCancelled(void *data, PurpleRequestFields *)
{
    delete static_cast<ReportRequest *>(data);
}

void reportDetailsCancelled(void *data, const char *)
{
    delete static_cast<ReportRequest *>(data);
}
}

void PurpleTdClient::reportChatResponse(ChatId chatId, const std::vector<MessageId> &messageIds, ChatId reportedFrom,
                                        TdObjectPtr object)
{
    // Told where it was reported from
    const td::td_api::chat *chat = m_data.getChat(reportedFrom);
    auto *request = new ReportRequest{purple_account_get_username(m_data.purpleAccount), chatId, messageIds,
                                      reportedFrom};
    switch (object ? object->get_id() : td::td_api::error::ID) {
    case td::td_api::reportChatResultOk::ID:
        delete request;
        if (chat)
            // TRANSLATOR: In-chat notification, after a report was sent.
            showChatNotification(m_data, *chat, _("Reported to Telegram's moderators."));
        break;
    case td::td_api::reportChatResultOptionRequired::ID: {
        const auto &result = static_cast<const td::td_api::reportChatResultOptionRequired &>(*object);
        PurpleRequestFields     *fields = purple_request_fields_new();
        PurpleRequestFieldGroup *group  = purple_request_field_group_new(nullptr);
        PurpleRequestField      *field  = purple_request_field_choice_new("reason", result.title_.c_str(), 0);
        for (const auto &option: result.options_)
            if (option) {
                purple_request_field_choice_add(field, option->text_.c_str());
                request->optionIds.push_back(option->id_);
            }
        purple_request_field_group_add_field(group, field);
        purple_request_fields_add_group(fields, group);
        // TRANSLATOR: Report dialog, title
        purple_request_fields(nullptr, _("Report"), result.title_.c_str(), nullptr, fields,
                              // TRANSLATOR: Report dialog, alternative is "_Cancel". The underscore marks accelerator keys, they must be different!
                              _("_Next"), G_CALLBACK(reportReasonChosen),
                              // TRANSLATOR: Report dialog, alternative is "_Next". The underscore marks accelerator keys, they must be different!
                              _("_Cancel"), G_CALLBACK(reportReasonCancelled),
                              m_data.purpleAccount, nullptr, nullptr, request);
        break;
    }
    case td::td_api::reportChatResultTextRequired::ID: {
        const auto &result = static_cast<const td::td_api::reportChatResultTextRequired &>(*object);
        request->optionId = result.option_id_;
        // TRANSLATOR: Report dialog, title
        purple_request_input(nullptr, _("Report"),
                             // TRANSLATOR: Report dialog, primary content
                             _("Tell Telegram's moderators more"),
                             result.is_optional_ ?
                             // TRANSLATOR: Report dialog, secondary content, when the details may be left out.
                             _("This may be left empty.") : nullptr,
                             "",
                             TRUE,  // multiline input
                             FALSE, // masked input
                             nullptr,
                             // TRANSLATOR: Report dialog, alternative is "_Cancel". The underscore marks accelerator keys, they must be different!
                             _("_Report"), G_CALLBACK(reportDetailsGiven),
                             // TRANSLATOR: Report dialog, alternative is "_Report". The underscore marks accelerator keys, they must be different!
                             _("_Cancel"), G_CALLBACK(reportDetailsCancelled),
                             m_data.purpleAccount, nullptr, nullptr, request);
        break;
    }
    case td::td_api::reportChatResultMessagesRequired::ID:
        delete request;
        if (chat)
            // TRANSLATOR: In-chat notification, not logged, after a chat was reported as a whole.
            showChatNotification(m_data, *chat, _("Telegram wants messages to go with this report: report one from its menu instead, by right-clicking it."),
                                 PURPLE_MESSAGE_NO_LOG);
        break;
    default:
        delete request;
        // TRANSLATOR: In-chat error, after a report; followed by the reason.
        reportMenuError(reportedFrom, _("Cannot send the report"), object);
    }
}
