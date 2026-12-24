#ifndef _TEST_TRANSCEIVER_H
#define _TEST_TRANSCEIVER_H

#include "transceiver.h"
#include "buildopt.h"
#include <queue>
#include <vector>

class TestTransceiver: public ITransceiverBackend {
public:
    void  send(td::Client::Request &&request) override;
    guint addTimeout(guint interval, GSourceFunc function, gpointer data) override;
    void  cancelTimer(guint id) override;
    void  runTimeouts();
    // Of the timers set and not yet run, in the order set
    std::vector<guint> getTimeoutIntervals();

    // Check that given requests, and no others, have been received, and clear the queue
    uint64_t verifyRequest(const td::td_api::Function &request);
    std::vector<uint64_t> verifyRequests(std::initializer_list<td::td_api::object_ptr<td::td_api::Function>> requests);
    void verifyRequests(std::vector<const td::td_api::Function *> requests);
    void verifyNoRequests();
    // One request among those sent, wherever it is: the others are left to be verified
    void verifyRequestAmong(const td::td_api::Function &request);
    // A client made anew, as on logging in again, numbers its requests from the first
    void restartRequestIds() { expectedRequestId = 1; }

    void update(td::td_api::object_ptr<td::td_api::Object> object);

    // Replies to the first non-replied request from the last verifyRequest(s) batch, or fails the
    // test case if there is no such request
    void reply(td::td_api::object_ptr<td::td_api::Object> object);
    void reply(uint64_t requestId, td::td_api::object_ptr<td::td_api::Object> object);

    const std::string &getInputPhotoPath(unsigned index) { return m_inputPhotoPaths.at(index); }
    void removeTempFiles();
private:
    struct TimerInfo {
        guint       id;
        guint       interval;
        GSourceFunc function;
        gpointer    data;
    };

    std::queue<td::Client::Request> m_requests;
    std::vector<uint64_t>           m_lastRequestIds;
    uint64_t                        expectedRequestId = 1;
    std::vector<std::string>        m_inputPhotoPaths;
    std::vector<TimerInfo>          m_timers;
    guint                           m_nextTimerId = 1;

    void verifyRequestImpl(const td::td_api::Function &request);
};

// Put the following functions in td::td_api namespace so that tdlib types can be used without
// namespace in function prototypes, while avoiding "using namespace..." in this header.
namespace td {
namespace td_api {

object_ptr<user> makeUser(std::int32_t id_, std::string const &first_name_,
                          std::string const &last_name_,
                          std::string const &phone_number_,
                          object_ptr<UserStatus> &&status_);

object_ptr<chat> makeChat(std::int64_t id_,
                          object_ptr<ChatType> &&type_,
                          std::string const &title_,
                          object_ptr<message> &&last_message_,
                          std::int32_t unread_count_,
                          std::int64_t last_read_inbox_message_id_,
                          std::int64_t last_read_outbox_message_id_);

object_ptr<updateChatPosition> makeUpdateChatListMain(int64_t chatId);
object_ptr<updateChatPosition> makeUpdateChatList(int64_t chatId, object_ptr<ChatList> &&chatList);
object_ptr<updateChatPosition> makeUpdateRemoveFromChatList(int64_t chatId, object_ptr<ChatList> &&removeFrom);
object_ptr<loadChats> getChatsRequest();
object_ptr<setTdlibParameters> makeTdlibParameters(const std::string &databaseDirectory,
                                                   bool useSecretChats,
                                                   const std::string &encryptionKey = std::string());
object_ptr<setOption> makeStorageOptimizerOption(bool useStorageOptimizer = true);
object_ptr<MessageReplyTo> makeReplyTo(std::int64_t message_id_);
object_ptr<photoSize> makePhotoSize(object_ptr<file> &&photo, unsigned width, unsigned height);
object_ptr<sticker> makeSticker(std::int32_t width_, std::int32_t height_,
                                const std::string &emoji_, object_ptr<file> &&sticker_,
                                object_ptr<thumbnail> &&thumbnail_ = nullptr);
// The owner's status; its constructor differs between TDLib versions
object_ptr<chatMemberStatusCreator> makeCreatorStatus();
object_ptr<supergroup> makeSupergroup(std::int64_t id_, object_ptr<ChatMemberStatus> &&status_,
                                      std::int32_t member_count_);
object_ptr<Object> getChatsNoChatsResponse();

object_ptr<message> makeMessage(std::int64_t id_, std::int32_t sender_user_id_, std::int64_t chat_id_,
                                bool is_outgoing_, std::int32_t date_, object_ptr<MessageContent> &&content_);

object_ptr<messageText> makeTextMessage(const std::string &text);

object_ptr<updateChatNotificationSettings> makeChatNotificationUpdate(std::int64_t chatId,
                                                                      object_ptr<chatNotificationSettings> settings);
object_ptr<updateScopeNotificationSettings> makeScopeNotificationUpdate(object_ptr<NotificationSettingsScope> scope,
                                                                        object_ptr<scopeNotificationSettings> settings);

object_ptr<photo> makePhotoRemote(int32_t fileId, unsigned size, unsigned width, unsigned height);
object_ptr<photo> makePhotoLocal(int32_t fileId, unsigned size, const std::string &path,
                                 unsigned width, unsigned height);
object_ptr<photo> makePhotoUploading(int32_t fileId, unsigned size, unsigned uploaded, const std::string &path,
                                     unsigned width, unsigned height);
object_ptr<chatMember> makeChatMember(int32_t userId, int32_t inviteUserId, time_t joinTime,
                                      object_ptr<ChatMemberStatus> &&memberStatus, const void *);
object_ptr<createChatInviteLink> makeInviteLinkRequest(int64_t chatId);
object_ptr<chatInviteLink> makeChatInviteLink(const std::string &link);
object_ptr<openChat> makeOpenChat(int64_t chatId);
object_ptr<closeChat> makeCloseChat(int64_t chatId);
object_ptr<getBasicGroupFullInfo> makeGetBasicGroupFullInfo(int64_t groupId);
object_ptr<setOption> makeOnlineOption(bool online);
object_ptr<forwardMessages> makeForwardMessages(int64_t chatId, int64_t fromChatId, int64_t messageId);
object_ptr<updateChatReadInbox> makeUpdateChatReadInbox(int64_t chatId, int64_t lastReadInboxMessageId,
                                                        int32_t unreadCount);

// Requests and replies whose shape depends on the TDLib version (see buildopt.h).
object_ptr<importContacts> makeImportContacts(const std::string &phoneNumber);
object_ptr<addContact> makeAddContact(int64_t userId, const std::string &phoneNumber,
                                      const std::string &firstName, const std::string &lastName,
                                      bool sharePhoneNumber = true);
object_ptr<addProxy> makeAddProxy(const std::string &server, int32_t port,
                                  object_ptr<ProxyType> &&type);
object_ptr<Object> makeAddedProxy(int32_t id, bool isEnabled);
object_ptr<Object> makeAddedProxies(std::initializer_list<std::pair<int32_t, bool>> idsAndEnabled);
// A chat joined: joinChat's and joinChatByInviteLink's reply, which TDLib before 1.8.65 gave as
// ok and a chat, given as olderReply
object_ptr<Object> makeChatJoined(int64_t chatId, object_ptr<Object> &&olderReply);

// These take what the constructors of TDLib 1.8.50 or so took, in that order, and set fields by
// name: TDLib keeps inserting fields, which breaks every positional constructor call.
object_ptr<messagePhoto> makeMessagePhoto(object_ptr<photo> &&photo_, object_ptr<formattedText> &&caption_,
                                          bool show_caption_above_media_, bool has_spoiler_, bool is_secret_);
object_ptr<messageVideo> makeMessageVideo(object_ptr<video> &&video_,
                                          std::vector<object_ptr<alternativeVideo>> &&alternative_videos_,
                                          object_ptr<photo> &&cover_, std::int32_t start_timestamp_,
                                          object_ptr<formattedText> &&caption_,
                                          bool show_caption_above_media_, bool has_spoiler_, bool is_secret_);
object_ptr<textEntity> makeTextEntity(std::int32_t offset, std::int32_t length, object_ptr<TextEntityType> &&type);
object_ptr<textEntityTypeTextUrl> makeTextUrl(const std::string &url);
// A text message with links: each a URL, between spaces, after the text before them
object_ptr<messageText> makeTextMessageWithUrls(const std::string &before, const std::vector<std::string> &urls);
object_ptr<getInternalLinkType> makeGetInternalLinkType(const std::string &link);
object_ptr<getInternalLink> makeGetInternalLink(object_ptr<InternalLinkType> &&type, bool isHttp);
object_ptr<checkChatInviteLink> makeCheckChatInviteLink(const std::string &link);
object_ptr<internalLinkTypeChatInvite> makeChatInviteLinkType(const std::string &link);
object_ptr<internalLinkTypeChatFolderInvite> makeChatFolderInviteLinkType(const std::string &link);
object_ptr<internalLinkTypeVideoChat> makeVideoChatLinkType(const std::string &username, const std::string &hash);
object_ptr<internalLinkTypePublicChat> makePublicChatLinkType(const std::string &username);
object_ptr<httpUrl> makeHttpUrl(const std::string &url);
object_ptr<alternativeVideo> makeAlternativeVideo(std::int64_t id, std::int32_t width, std::int32_t height,
                                                  const std::string &codec, object_ptr<file> &&video);
object_ptr<messages> makeMessages(std::vector<object_ptr<message>> &&list);
object_ptr<deleteMessages> makeDeleteMessages(std::int64_t chatId, const std::vector<std::int64_t> &messageIds,
                                              bool revoke);
object_ptr<updateMessageSendSucceeded> makeUpdateMessageSendSucceeded(object_ptr<message> &&message,
                                                                      std::int64_t oldMessageId);
object_ptr<updateChatTitle> makeUpdateChatTitle(std::int64_t chatId, const std::string &title);
object_ptr<error> makeError(std::int32_t code, const std::string &message);
object_ptr<updateServiceNotification> makeUpdateServiceNotification(const std::string &type,
                                                                    object_ptr<MessageContent> &&content);
#if TDLIB_API_FREEZE_STATE
object_ptr<updateFreezeState> makeUpdateFreezeState(bool isFrozen, std::int32_t freezingDate,
                                                    std::int32_t deletionDate, const std::string &appealLink);
#endif
object_ptr<updateMessageSendFailed> makeUpdateMessageSendFailed(object_ptr<message> &&message,
                                                                std::int64_t oldMessageId, std::int32_t code,
                                                                const std::string &errorMessage);
// A file Telegram has, downloaded here if it has a path
object_ptr<file> makeFile(std::int32_t id, std::int64_t size, const std::string &path = "",
                          const std::string &uniqueId = "bleh");
object_ptr<formattedText> makeFormattedText(const std::string &text);
object_ptr<photo> makePhotoWithSizes(std::vector<object_ptr<photoSize>> &&sizes);
object_ptr<thumbnail> makeThumbnail(object_ptr<ThumbnailFormat> &&format, std::int32_t width, std::int32_t height,
                                    object_ptr<file> &&file);
object_ptr<profilePhoto> makeProfilePhoto(std::int64_t id, object_ptr<file> &&small, object_ptr<file> &&big);
object_ptr<chatPhoto> makeChatPhoto(std::int64_t id, std::int32_t addedDate, std::vector<object_ptr<photoSize>> &&sizes);
object_ptr<chatPhotos> makeChatPhotos(std::vector<object_ptr<chatPhoto>> &&photos);
object_ptr<downloadFile> makeDownloadFileRequest(std::int32_t fileId, std::int32_t priority, bool synchronous);
object_ptr<getUserProfilePhotos> makeGetUserProfilePhotos(std::int64_t userId, std::int32_t offset, std::int32_t limit);
object_ptr<getChatMessageCount> makeGetChatMessageCount(std::int64_t chatId, object_ptr<SearchMessagesFilter> &&filter);
object_ptr<searchChatMessages> makeSearchChatMessages(std::int64_t chatId, std::int32_t limit,
                                                      object_ptr<SearchMessagesFilter> &&filter);
object_ptr<foundChatMessages> makeFoundChatMessages(std::int32_t totalCount, std::vector<object_ptr<message>> &&messages);
object_ptr<messageDocument> makeMessageDocument(const std::string &fileName, const std::string &mimeType,
                                                object_ptr<file> &&document, const std::string &caption);
object_ptr<updateMessageContent> makeUpdateMessageContent(std::int64_t chatId, std::int64_t messageId,
                                                          object_ptr<MessageContent> &&content);
object_ptr<updateNewMessage> makeUpdateNewMessage(object_ptr<message> &&message);
object_ptr<updateChatLastMessage> makeUpdateChatLastMessage(std::int64_t chatId, object_ptr<message> &&lastMessage);
object_ptr<messageSticker> makeMessageSticker(object_ptr<sticker> &&sticker);
object_ptr<updateDeleteMessages> makeUpdateDeleteMessages(std::int64_t chatId, std::int64_t messageId,
                                                          bool isPermanent, bool fromCache);
object_ptr<messageReaction> makeMessageReaction(object_ptr<ReactionType> &&type, std::int32_t totalCount,
                                                bool isChosen, object_ptr<MessageSender> &&usedSender,
                                                std::vector<object_ptr<MessageSender>> &&recentSenders);
object_ptr<messageInteractionInfo> makeInteractionInfo(std::vector<object_ptr<messageReaction>> &&reactions);
object_ptr<updateMessageInteractionInfo> makeUpdateReactions(std::int64_t chatId, std::int64_t messageId,
                                                             std::vector<object_ptr<messageReaction>> &&reactions);
object_ptr<unreadReaction> makeUnreadReaction(object_ptr<ReactionType> &&type, object_ptr<MessageSender> &&sender);
object_ptr<updateMessageUnreadReactions> makeUpdateUnreadReactions(std::int64_t chatId, std::int64_t messageId,
                                                                   std::vector<object_ptr<unreadReaction>> &&reactions,
                                                                   std::int32_t unreadCount);
// A location, live if livePeriod is not 0; TDLib 1.8.65 made live locations a type of their own
object_ptr<MessageContent> makeMessageLocation(double latitude, double longitude, double accuracy,
                                               std::int32_t livePeriod = 0, std::int32_t expiresIn = 0);
object_ptr<messageVenue> makeMessageVenue(double latitude, double longitude, const std::string &title,
                                          const std::string &address);
object_ptr<messageCall> makeMessageCall(bool is_video_, object_ptr<CallDiscardReason> &&discard_reason_,
                                        std::int32_t duration_);
object_ptr<chatMemberStatusCreator> makeChatMemberStatusCreator(std::string const &custom_title_,
                                                                bool is_anonymous_, bool is_member_);
// message_thread_id_ is always 0 here, as no test sends into a thread; TDLib has since replaced it.
object_ptr<sendMessage> makeSendMessage(std::int64_t chat_id_, std::int64_t message_thread_id_,
                                        object_ptr<InputMessageReplyTo> &&reply_to_,
                                        object_ptr<messageSendOptions> &&options_,
                                        object_ptr<ReplyMarkup> &&reply_markup_,
                                        object_ptr<InputMessageContent> &&input_message_content_);
object_ptr<inputMessagePhoto> makeInputMessagePhoto(object_ptr<InputFile> &&photo_,
                                                    object_ptr<inputThumbnail> &&thumbnail_,
                                                    std::vector<std::int32_t> &&added_sticker_file_ids_,
                                                    std::int32_t width_, std::int32_t height_,
                                                    object_ptr<formattedText> &&caption_,
                                                    bool show_caption_above_media_,
                                                    object_ptr<MessageSelfDestructType> &&self_destruct_type_,
                                                    bool has_spoiler_);
object_ptr<inputMessageDocument> makeInputMessageDocument(object_ptr<InputFile> &&document_,
                                                          object_ptr<inputThumbnail> &&thumbnail_,
                                                          bool disable_content_type_detection_,
                                                          object_ptr<formattedText> &&caption_);
object_ptr<inputMessageVideo> makeInputMessageVideo(object_ptr<InputFile> &&video_, object_ptr<formattedText> &&caption_);
object_ptr<inputMessageVoiceNote> makeInputMessageVoiceNote(object_ptr<InputFile> &&voiceNote_, int32_t duration_,
                                                            object_ptr<formattedText> &&caption_);
object_ptr<getMessageLink> makeGetMessageLink(std::int64_t chat_id_, std::int64_t message_id_);
object_ptr<reportOption> makeReportOption(std::string const &id_, std::string const &text_);
object_ptr<reportChatResultOptionRequired> makeReportOptionRequired(std::string const &title_,
                                                                     std::vector<object_ptr<reportOption>> &&options_);
object_ptr<reportChatResultTextRequired> makeReportTextRequired(std::string const &option_id_, bool is_optional_);
}
}

#endif
