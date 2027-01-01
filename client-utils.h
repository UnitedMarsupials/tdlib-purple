#ifndef _CLIENT_UTILS_H
#define _CLIENT_UTILS_H

#include "account-data.h"
#include "log-history.h"
#include <purple.h>
#include <thread>

// The object as a T, if it is one: a response, or a member of a type with subclasses
template<typename T, typename Base>
const T *objectAs(const td::td_api::object_ptr<Base> &object)
{
    return (object && (object->get_id() == T::ID)) ? static_cast<const T *>(object.get()) : nullptr;
}

// Requests made in many places
td::td_api::object_ptr<td::td_api::getMessage>        makeGetMessage(ChatId chatId, MessageId messageId);
td::td_api::object_ptr<td::td_api::createPrivateChat> makeCreatePrivateChat(int64_t userId);

const char *errorCodeMessage();

std::string         getUnsupportedMessageDescription(const td::td_api::MessageContent &content);
std::string         describeUnsupportedContent(const td::td_api::MessageContent &content);
std::string         getDisplayedError(const td::td_api::object_ptr<td::td_api::Object> &object);

// A text field of a dialog, masked for a password
PurpleRequestField *addStringField(PurpleRequestFieldGroup *group, const char *id, const char *label,
                                   const char *value = nullptr, bool masked = false);
// A photo's file, for libpurple to keep as a buddy's or chat's icon; null if it cannot be read, logged
// The file of a contact's or a group's picture, as it is; null if it cannot be read, or is no picture, or
// only a part of one
gchar *readPhoto(const std::string &path, const std::string &whose, gsize &size);
// Why a name is not of one user, as getUsersByPurpleName found: none, or several
std::string getUserLookupError(const std::vector<const td::td_api::user *> &users, const std::string &name);

std::string         proxyTypeToString(PurpleProxyType proxyType);

const char *        getPurpleStatusId(const td::td_api::UserStatus &tdStatus);
std::string         getPurpleBuddyName(const td::td_api::user &user);
std::string         getPurpleBuddyName(UserId userId);
std::string         getSecretChatBuddyName(SecretChatId secretChatId);
// The contact list's entry for a chat, its buddy or its chat entry; none for a chat not there
PurpleBlistNode    *findChatBlistNode(const TdAccountData &account, const td::td_api::chat &chat);
// Whether deleted messages stay in the chat's tab, struck out, rather than go: as chosen for its
// entry in the contact list, if it has one and that was chosen, otherwise as the account has it
bool                keepsDeletedMessages(PurpleAccount *account, PurpleBlistNode *node);
// Whether pictures shown in the conversation are kept in Pidgin's log too, copied beside it, or left
// to TDLib's cache: as the conversation's entry says, or else as the account does
bool                logsMedia(PurpleAccount *account, PurpleBlistNode *node);
void                setLogsMedia(PurpleBlistNode *node, bool keep);
// Whether the conversation's tab is filled a few messages at a time, or with fewer all at once:
// chosen the same way
bool                fillsInPortions(PurpleAccount *account, PurpleBlistNode *node);
void                setFillsInPortions(PurpleBlistNode *node, bool portions);
// A message's pictures as comments that name them, by their ids in the image store and the files
// in TDLib's cache they were read from, which Pidgin's log saves no copies of; and back, for the
// tab, which it is written into after it is logged
std::string         hideImagesFromLog(const std::string &html);
bool                showHiddenImages(std::string &html);
// The file a picture in the image store was read from, for the log to name it by
void                rememberImageFile(int imageId, const std::string &path);
void                forgetImageFile(int imageId);
// A picture still in the image store that was read, or converted, from the file; 0 if none is
int                 findImageFile(const std::string &path);
// Whether the file is a map of a place, drawn by Telegram's servers, as TDLib names them
bool                isTelegramMap(const std::string &path);
// Forgotten as the image store lets go of the picture; all of them as the plugin is unloaded
void                hookImageFiles(PurplePlugin *plugin);
void                forgetImageFiles();
// The next picture named in a logged message, at or after from: where its comment begins and ends,
// and its file, if the comment names one
bool                findHiddenImage(const std::string &html, size_t from, size_t &start, size_t &end,
                                    std::string &path);
// A menu item turning something on and off, under one name: a check item in Pidgin's menus, elsewhere
// with "[x]" or "[ ]" before its name. The tooltip, Pidgin's only, says what picking it would do, as it
// is now. The callback is given, beside the entry, what isToBeChecked() tells by what it is to set.
PurpleMenuAction   *makeCheckAction(const char *label, bool checked, const char *tooltip,
                                    PurpleCallback callback);
// Whether such an item, picked, is to turn on what it does: the opposite of what it was shown with,
// whatever has changed since its menu opened
bool                isToBeChecked(gconstpointer data);
void                setKeepsDeletedMessages(PurpleBlistNode *node, bool keep);
// Whether our own, or others', messages are wiped from Pidgin's log once deleted: as chosen for the
// chat's entry in the contact list, if it was, otherwise as the account has it; never where deleted
// messages are kept, struck out
bool                wipesDeletedMessages(PurpleAccount *account, PurpleBlistNode *node, bool own);
void                setWipesDeletedMessages(PurpleBlistNode *node, bool own, bool wipe);
// Whether ours are so if deleted elsewhere than from here too, as on the phone: chosen the same way
bool                wipesDeletedElsewhere(PurpleAccount *account, PurpleBlistNode *node);
void                setWipesDeletedElsewhere(PurpleBlistNode *node, bool wipe);
// Whether one deleted just now is, by both
bool                wipesDeletedMessage(PurpleAccount *account, PurpleBlistNode *node, bool own, bool deletedHere);
// Whether the pictures of the contact's or chat's messages are fetched unasked: as chosen for it,
// or else as for the account, but for a stranger or a chat not joined, whose aren't
bool                downloadsMedia(PurpleAccount *account, PurpleBlistNode *node);
void                setDownloadsMedia(PurpleBlistNode *node, bool download);
// The same for a chat: one with no entry, being a stranger's or not joined, is not downloaded
bool                downloadsChatMedia(const TdAccountData &account, const td::td_api::chat &chat);
// A user's buddy, as a conversation with them needs, if they are not a contact: for as long as the
// program runs, never saved. Its name, which the conversation goes by, as any user's.
std::string         addTransientBuddy(TdAccountData &account, const td::td_api::user &user);
bool                isTransientBuddy(PurpleBuddy *buddy);
bool                isMovedOutOfTransient(PurpleBlistNode *node, PurpleGroup *group);
// Saved from now on, wherever it is
void                keepInBuddyList(PurpleBlistNode *node);
void                returnToTransientGroup(PurpleBlistNode *node);
void                unsaveBuddy(PurpleBuddy *buddy);
// The user a name is of: an id, as the plugin names users, our own number, a phone number or a
// @username; a display name too, if asked for, where a person types it
std::vector<const td::td_api::user *> getUsersByPurpleName(const char *buddyName, TdAccountData &account,
                                                           const char *action, bool byDisplayName = false);
PurpleConversation *getImConversation(PurpleAccount *account, const char *username);
PurpleConvChat *    getChatConversation(TdAccountData &account, const td::td_api::chat &chat,
                                        int chatPurpleId);
PurpleConvChat *    findChatConversation(PurpleAccount *account, const td::td_api::chat &chat);
bool                conversationHasFocus(PurpleConversation *conv);

bool                isDeletedUser(const td::td_api::user &user);
PurpleGroup        *getDeletedAccountsGroup(bool create);
void                markBuddyDeleted(TdAccountData &account, const td::td_api::user &user);
void                restoreDeletedBuddy(TdAccountData &account, const td::td_api::user &user);
void                updatePrivateChat(TdAccountData &account, const td::td_api::chat *chat, const td::td_api::user &user);
void                updateBasicGroupChat(TdAccountData &account, BasicGroupId groupId);
void                updateSupergroupChat(TdAccountData &account, SupergroupId groupId);
bool                isInviteLinkActive(const td::td_api::chatInviteLink &linkInfo);
void                removeGroupChat(PurpleAccount *purpleAccount, const td::td_api::chat &chat);
void                addTransientChat(TdAccountData &account, const td::td_api::chat &chat);
void                wipeChatTraces(PurpleAccount *purpleAccount, ChatId chatId, const std::string &convName,
                                   PurpleConversationType type);
void                saveChatLastMessage(TdAccountData &account, ChatId chatId, MessageId messageId);
MessageId           getChatLastMessage(TdAccountData &account, ChatId chatId);
std::string         makeBasicDisplayName(const td::td_api::user &user);
bool                isAnonymousChannelPost(const td::td_api::chat &chat, const td::td_api::message &message);
std::string         getIncomingGroupchatSenderPurpleName(const td::td_api::chat &chat, const td::td_api::message &message,
                                                         const TdAccountData &account);
std::string         getForwardSource(const td::td_api::messageForwardInfo &forwardInfo,
                                     const TdAccountData &accountData);
void                getNamesFromAlias(const char *alias, std::string &firstName, std::string &lastName);
std::vector<PurpleChat *> findChatsByJoinString(const std::string &joinString);
std::vector<PurpleChat *> findChatsByNewGroup(const char *name, int type);

std::string getSenderDisplayName(const td::td_api::chat &chat, const TgMessageInfo &message,
                                 PurpleAccount *account);
// Links to a message's file, which the plugin fetches and opens when one is clicked. Only where the
// front-end lets the plugin handle a scheme of its own, which Pidgin does; elsewhere, files are
// linked to directly.
constexpr const char *MESSAGE_LINK_SCHEME = "tdlib://";
// The last part of a link to a live location's message, charting its way rather than opening a file
constexpr const char *ROUTE_VARIANT = "route";
// ...and opening it in the desktop's program for GPS tracks
constexpr const char *GPX_VARIANT = "gpx";
// Whether a link a sender gave may be clicked: to the web, to Telegram, or to write or call;
// not to a file, nor to a scheme of the plugin's own, nor one that would not read as it is
bool        isLinkAllowed(const std::string &url);
bool        messageLinksEnabled();
void        setMessageLinksEnabled(bool enabled);
// A variant, if given, names one of the sizes a photo or video comes in
std::string makeMessageLink(PurpleAccount *account, ChatId chatId, MessageId messageId,
                            const std::string &variant = std::string());
bool        parseMessageLink(const char *link, std::string &accountName, ChatId &chatId,
                             MessageId &messageId, std::string &variant);
// Of the same scheme, links to a user's profile photo at its full size: the current one, or one
// of their earlier, by its id
std::string makeUserPhotoLink(PurpleAccount *account, UserId userId, int64_t photoId = 0);
bool        parseUserPhotoLink(const char *link, std::string &accountName, UserId &userId, int64_t &photoId);
// And links acting on an invitation to a chat, by its link: showing the chat, or joining it
std::string makeInviteActionLink(PurpleAccount *account, bool join, const std::string &inviteLink);
bool        parseInviteActionLink(const char *link, std::string &accountName, bool &join, std::string &inviteLink);

// Whether the link is one of Telegram's, which TDLib knows the kind of: t.me/..., telegram.me/...,
// tg:...; what kind, an invitation or another, only TDLib tells
bool        isTelegramLink(const std::string &link);
// The links in a text, as its entities mark them, in their order
void        getFormattedTextLinks(const td::td_api::formattedText &text, std::vector<std::string> &links);

// Links that scroll Pidgin's tab to a message shown in it, as where a reply quotes it or a notice
// tells of its edit. Where they cannot work, the markup is given back as it is.
constexpr const char *JUMP_LINK_SCHEME = "tdlib-message://";
bool        jumpLinksEnabled();
void        setJumpLinksEnabled(bool enabled);
std::string linkToMessage(PurpleAccount *account, ChatId chatId, MessageId messageId,
                          const std::string &markup);
// The address of the link to a message, as linkToMessage makes it
std::string getJumpLinkAddress(PurpleAccount *account, ChatId chatId, MessageId messageId);
// The markup as a link to the window of an edited message's versions; given back as it is where
// links to messages cannot work
std::string linkToMessageVersions(PurpleAccount *account, ChatId chatId, MessageId messageId,
                                  const std::string &markup);
// " (edited)", after an edited message, or a notice of one, the word linking to its versions
std::string makeEditNote(PurpleAccount *account, ChatId chatId, MessageId messageId, bool formattingOnly = false);
// Put after a message's text, for the log to say which message it is: a comment, which Pidgin's
// log viewer does not show, and which Pidgin's conversation window is not given; Finch shows no
// markup. Not where it would go on to other clients, as from BitlBee; enabled when the plugin loads.
bool        logMarkersEnabled();
void        setLogMarkersEnabled(bool enabled);
// With the time the message was sent at, where it is logged later than that; and whether it had
// been edited already, as one fetched after its edits, which then are not in the log; and whether it
// is ours, said in a group's log, where libpurple gives our messages the colour of those received
std::string makeLogMarker(MessageId messageId, time_t sentAt = 0, bool edited = false, bool own = false);
// Takes the marker out of a message's markup, telling which message it is, if it has one, when it
// was sent, if it says (or 0), whether it had been edited, and whether it says that it is ours
bool        takeLogMarker(std::string &html, MessageId *messageId = nullptr, time_t *sentAt = nullptr,
                          bool *edited = nullptr, bool *own = nullptr);
// Markup for the log only, which Pidgin's tab leaves out
std::string makeLogOnly(const std::string &html);
// Takes what is for the log only out of a message's markup; false if there was none
bool        takeLogOnly(std::string &html);
// Takes the markers of what is for the log only out, leaving what they enclose
void        unmarkLogOnly(std::string &html);
// Whether the comment there says only what the log around it is, holding nothing of a message: not
// the file of its picture, nor a live location's way
bool        isLogStructure(const std::string &html, size_t comment);
// In a line of a log as written: where the message's marker is, or npos
size_t      findLogMarker(const std::string &line, MessageId messageId);
// ...and where the new version an edit's notice gives is, between its markers
bool        findEditVersion(const std::string &line, size_t from, size_t &start, size_t &end);
// Around the new version an edit's notice gives, for the log to say where it is: the message's text,
// or its caption, its pictures staying as they were (empty if removed). Given back as it is where
// log markers are not used.
std::string markEditVersion(const std::string &html, bool caption = false);
// Put in an edit's notice after which the message is logged again, as edited; empty where log
// markers are not used
std::string markEditFollows();
// Takes those markers out, telling where what they enclosed is now; false if there were none
bool        takeEditMarkers(std::string &html, EditMarking *marking = nullptr);
// The new version of an edited message's text, its words compared with those of the previous one
// (plain text), as wdiff does: removed words put back where they were, on the one background
// color, and added ones on the other, unless any of the new version is hidden as a spoiler, which the
// color would show
std::string markChanges(const std::string &previous, const std::string &html,
                        const std::string &removedColor, const std::string &addedColor);
// The words of the HTML as markChanges takes them, between spaces: its tags, links' addresses
// among them, left out
std::string getHtmlWords(const std::string &html);
// Where a message's own text starts in what is shown or logged of it: past the quote of the message
// it replies to, if any, which the versions an edit's notice gives are without
size_t findOwnText(const std::string &html);
// Whether any of it is hidden as a spoiler, its text the color of its background, also as Pidgin's
// log writes that
bool hasSpoiler(const std::string &html);
// The words of an edited message's version before, under the quote it is shown with now, if any
std::string getWordsBefore(const std::string &html, const std::string &ownWordsBefore);
// Whether the link is a jump to a message, and to which
bool        parseJumpLink(const char *link, std::string &accountName, ChatId &chatId,
                          MessageId &messageId);
// Whether the link is to the window of a message's versions, and of which
bool        parseVersionsLink(const char *link, std::string &accountName, ChatId &chatId,
                              MessageId &messageId);

std::string getDownloadXferPeerName(ChatId chatId,
                                    const TgMessageInfo &message,
                                    TdAccountData &account);

void notifySendFailed(const td::td_api::updateMessageSendFailed &sendFailed, TdAccountData &account);
// What a send's error means, when Telegram's own words for it say little; empty if nothing to add
std::string explainSendError(const std::string &error);
// A notice Telegram's servers send for a pop-up
void showServiceNotification(const td::td_api::updateServiceNotification &notification, TdAccountData &account);
#if TDLIB_API_FREEZE_STATE
// The account frozen, usually over complaints, or no longer
void updateFreezeState(const td::td_api::updateFreezeState &state, TdAccountData &account);
#endif
void updateChatConversation(PurpleConvChat *purpleChat, const td::td_api::basicGroupFullInfo &groupInfo,
                    const TdAccountData &account);
void updateChatConversation(PurpleConvChat *purpleChat, const td::td_api::supergroupFullInfo &groupInfo,
                    const TdAccountData &account);
void updateSupergroupChatMembers(PurpleConvChat *purpleChat, const td::td_api::chatMembers &members,
                                 const TdAccountData &account);

// Pidgin's markup as Telegram's formatted text: bold, italic, underline, strikethrough and links;
// the rest of it dropped
td::td_api::object_ptr<td::td_api::formattedText> parseFormattedText(const std::string &html);

// The local file at the path, for TDLib to read
td::td_api::object_ptr<td::td_api::inputFileLocal> makeInputFileLocal(const std::string &path);
// What TDLib uploads a file as, for a kind
td::td_api::object_ptr<td::td_api::FileType> makeFileType(AttachmentKind kind);
// A file going as the kind given, with its caption; the local file at the path is read for what the
// kind needs of it, a recording's length. A document goes with the thumbnail, if one was made.
td::td_api::object_ptr<td::td_api::InputMessageContent>
makeMediaContent(AttachmentKind kind, td::td_api::object_ptr<td::td_api::InputFile> file, const std::string &path,
                 td::td_api::object_ptr<td::td_api::formattedText> caption,
                 const SentThumbnail *thumbnail = nullptr);
// What a pasted attachment goes as, from the file uploaded, with its caption
td::td_api::object_ptr<td::td_api::InputMessageContent>
makeAttachmentContent(const PlaceholderUse &use, const std::string &uploadPath,
                      td::td_api::object_ptr<td::td_api::formattedText> caption);
// An edit of a message sent, as written: the placeholders in it, and its text without them
struct ParsedEdit {
    std::vector<PlaceholderUse>                       attachments;
    td::td_api::object_ptr<td::td_api::formattedText> text;
};
ParsedEdit parseEdit(const char *message, const TdAccountData &account);
bool isSameFormattedText(const td::td_api::formattedText &a, const td::td_api::formattedText &b);
// The first of the messages sent replies to the one given, if any
int  transmitMessage(ChatId chatId, const char *message, TdAccountData &account, TdTransceiver::ResponseCb response,
                     MessageId replyTo = MessageId());

void requestRecoveryEmailConfirmation(PurpleConnection *gc, const char *emailInfo);

void updateOption(const td::td_api::updateOption &option, TdAccountData &account);
void populateGroupChatList(PurpleRoomlist *roomlist, const std::vector<const td::td_api::chat *> &chats,
                           const TdAccountData &account);

class AccountThread {
public:
    using Callback = void (PurpleTdClient::*)(AccountThread *thread);
    static void setSingleThread();
    static bool isSingleThread();
    // Waited for, and deleted with whatever they made, the threads not yet handed back: as the plugin
    // is unloaded, after which the main loop may run no more
    static void finishAll();

    AccountThread(PurpleAccount *purpleAccount);
    virtual ~AccountThread() = default;
    void startThread();
private:
    std::thread m_thread;
    std::string m_accountUserName;
    std::string m_accountProtocolId;

    void            threadFunc();
    static gboolean mainThreadCallback(gpointer data);
protected:
    virtual void run() = 0;
    virtual void callback(PurpleTdClient *tdClient) = 0;
};

// A function of the front-end's, or of a library it has loaded and the plugin does not link; null
// where there is none such. GModule looks in every module loaded, on Windows as elsewhere.
void *findFrontEndSymbol(const char *name);

// PBKDF2-HMAC-SHA256 (RFC 8018), 32 bytes of it. TDLib takes the database's key as a strong one
// already, deriving its own from it with only two iterations: a password is made into one first.
std::string deriveKey(const std::string &password, const std::string &salt, unsigned iterations);
// Whether the file is an SQLite database in the clear: TDLib built with plain SQLite rather than
// SQLCipher ignores the key given for it. An encrypted one starts with random bytes instead.
bool isPlainSqliteFile(const std::string &path);

// The library whose plain SQLite this process finds sqlite3_* in before SQLCipher's, which TDLib's
// database is opened with, or empty if there is none: as libsoup's libsqlite3, loaded first, which
// cannot read the encrypted database, and has TDLib destroy it
std::string findForeignSqlite();

#endif
