#include "test-transceiver.h"
#include "printout.h"
#include "buildopt.h"
#include <gtest/gtest.h>
#include <algorithm>

using namespace td::td_api;

void TestTransceiver::send(td::Client::Request &&request)
{
    ASSERT_EQ(expectedRequestId, request.id);
    expectedRequestId++;
    std::cout << "Received: " << requestToString(*request.function) << std::endl;
    m_requests.push(std::move(request));
}

uint64_t TestTransceiver::verifyRequest(const Function &request)
{
    m_lastRequestIds.clear();
    verifyRequestImpl(request);
    if (!m_requests.empty()) {
        m_lastRequestIds.push_back(m_requests.front().id);
        m_requests.pop();
    }
    verifyNoRequests();
    return m_lastRequestIds.empty() ? 0 : m_lastRequestIds.back();
}

std::vector<uint64_t> TestTransceiver::verifyRequests(std::initializer_list<td::td_api::object_ptr<td::td_api::Function>> requests)
{
    m_lastRequestIds.clear();
    for (auto &pReq: requests) {
        verifyRequestImpl(*pReq);
        if (!m_requests.empty()) {
            m_lastRequestIds.push_back(m_requests.front().id);
            m_requests.pop();
        }
    }

    verifyNoRequests();
    return m_lastRequestIds;
}

void TestTransceiver::verifyRequests(const std::vector<const td::td_api::Function *> requests)
{
    m_lastRequestIds.clear();
    for (auto pReq: requests) {
        verifyRequestImpl(*pReq);
        if (!m_requests.empty()) {
            m_lastRequestIds.push_back(m_requests.front().id);
            m_requests.pop();
        }
    }
    verifyNoRequests();
}

guint TestTransceiver::addTimeout(guint interval, GSourceFunc function, gpointer data)
{
    m_timers.emplace_back();
    m_timers.back().id = m_nextTimerId;
    m_timers.back().interval = interval;
    m_timers.back().function = function;
    m_timers.back().data = data;

    return m_nextTimerId++;
}

void TestTransceiver::cancelTimer(guint id)
{
    m_timers.erase(std::remove_if(m_timers.begin(), m_timers.end(),
                                 [id](const TimerInfo &timer) { return (timer.id == id); }),
                   m_timers.end());
}

std::vector<guint> TestTransceiver::getTimeoutIntervals()
{
    std::vector<guint> result;
    for (const TimerInfo &timer: m_timers)
        result.push_back(timer.interval);
    return result;
}

void TestTransceiver::runTimeouts()
{
    std::cout << "Waiting for all timeouts\n";
    for (const TimerInfo &timer: m_timers)
        while (timer.function(timer.data)) ;

    m_timers.clear();
}

void TestTransceiver::removeTempFiles()
{
    // The plugin removes its image file once TDLib reports on the message, which most test cases
    // never get as far as. Only its own temporary files, and not the made-up paths tests use.
    std::string prefix = std::string(g_get_tmp_dir()) + G_DIR_SEPARATOR_S "tdlib_upload_";
    for (const std::string &path: m_inputPhotoPaths)
        if (path.compare(0, prefix.size(), prefix) == 0)
            remove(path.c_str());
    m_inputPhotoPaths.clear();
}

#define COMPARE(param) ASSERT_EQ(expected.param, actual.param)

// As of TDLib 1.8 the parameters live directly on the request rather than in a nested
// tdlibParameters object, and enable_storage_optimizer_ is gone altogether.
static void compare(const setTdlibParameters &actual, const setTdlibParameters &expected)
{
    COMPARE(database_directory_);
    COMPARE(use_secret_chats_);
    COMPARE(database_encryption_key_);
}

static void compare(const setDatabaseEncryptionKey &actual, const setDatabaseEncryptionKey &expected)
{
    COMPARE(new_encryption_key_);
}

static void compare(const setOption &actual, const setOption &expected)
{
    COMPARE(name_);
    ASSERT_EQ(expected.value_ != nullptr, actual.value_ != nullptr);
    if (expected.value_) {
        ASSERT_EQ(expected.value_->get_id(), actual.value_->get_id());
        if (expected.value_->get_id() == optionValueBoolean::ID) {
            ASSERT_EQ(static_cast<const optionValueBoolean &>(*expected.value_).value_,
                      static_cast<const optionValueBoolean &>(*actual.value_).value_);
        }
    }
}

static void compare(const setAuthenticationPhoneNumber &actual, const setAuthenticationPhoneNumber &expected)
{
    COMPARE(phone_number_);
    COMPARE(settings_ != nullptr);
}

static void compare(const getChats &actual, const getChats &expected)
{
    COMPARE(chat_list_ != nullptr);
    if (expected.chat_list_) {
        COMPARE(chat_list_->get_id());
    }
    COMPARE(limit_);
}

static void compare(const loadChats &actual, const loadChats &expected)
{
    COMPARE(chat_list_->get_id());
    COMPARE(limit_);
}

static void compare(const getChatEventLog &actual, const getChatEventLog &expected)
{
    COMPARE(chat_id_);
    COMPARE(query_);
    COMPARE(from_event_id_);
    COMPARE(limit_);
    ASSERT_EQ(nullptr == expected.filters_, nullptr == actual.filters_);
    if (expected.filters_)
        ASSERT_EQ(expected.filters_->message_deletions_, actual.filters_->message_deletions_);
}

static void compare(const viewMessages &actual, const viewMessages &expected)
{
    COMPARE(chat_id_);
    COMPARE(message_ids_.size());
    for (size_t i = 0; i < actual.message_ids_.size(); i++)
        COMPARE(message_ids_[i]);
    COMPARE(force_read_);
}

static void compare(const downloadFile &actual, const downloadFile &expected)
{
    COMPARE(file_id_);
    COMPARE(priority_);
    COMPARE(offset_);
    COMPARE(limit_);
    COMPARE(synchronous_);
}

static void compare(const getChatMessageCount &actual, const getChatMessageCount &expected)
{
    COMPARE(chat_id_);
    ASSERT_NE(nullptr, actual.filter_);
    ASSERT_NE(nullptr, expected.filter_);
    COMPARE(filter_->get_id());
    COMPARE(return_local_);
}

static void compare(const searchChatMessages &actual, const searchChatMessages &expected)
{
    COMPARE(chat_id_);
    COMPARE(query_);
    ASSERT_EQ(nullptr, actual.sender_id_);
    COMPARE(from_message_id_);
    COMPARE(offset_);
    COMPARE(limit_);
    ASSERT_NE(nullptr, actual.filter_);
    ASSERT_NE(nullptr, expected.filter_);
    COMPARE(filter_->get_id());
}

static void compare(const getUserProfilePhotos &actual, const getUserProfilePhotos &expected)
{
    COMPARE(user_id_);
    COMPARE(offset_);
    COMPARE(limit_);
}

static void compare(const object_ptr<messageSendOptions> &actual, const object_ptr<messageSendOptions> &expected)
{
    ASSERT_EQ(nullptr, actual) << "not supported";
    ASSERT_EQ(nullptr, expected) << "not supported";
}

static void compare(const object_ptr<ReplyMarkup> &actual, const object_ptr<ReplyMarkup> &expected)
{
    ASSERT_EQ(nullptr, actual) << "not supported";
    ASSERT_EQ(nullptr, expected) << "not supported";
}

static void compare(const object_ptr<formattedText> &actual, const object_ptr<formattedText> &expected)
{
    ASSERT_EQ(expected != nullptr, actual != nullptr);
    if (!actual) return;

    ASSERT_EQ(expected->text_, actual->text_);
    ASSERT_EQ(expected->entities_.size(), actual->entities_.size());
    for (size_t i = 0; i < expected->entities_.size(); i++)
        ASSERT_EQ(to_string(expected->entities_[i]), to_string(actual->entities_[i]));
}

static void compare(const inputMessageText &actual,
                    const inputMessageText &expected)
{
    compare(actual.text_, expected.text_);
    // disable_web_page_preview_ became the linkPreviewOptions object link_preview_options_,
    // which the plugin never sets; assert that it stays that way.
    COMPARE(link_preview_options_ != nullptr);
    COMPARE(clear_draft_);
}

static void compare(const object_ptr<InputFile> &actual, const object_ptr<InputFile> &expected)
{
    ASSERT_EQ(expected != nullptr, actual != nullptr);
    if (!actual) return;
    ASSERT_EQ(expected->get_id(), actual->get_id());

    switch (actual->get_id()) {
        case td::td_api::inputFileLocal::ID:
            ASSERT_EQ(static_cast<const inputFileLocal &>(*expected).path_,
                      static_cast<const inputFileLocal &>(*actual).path_);
            break;
        case td::td_api::inputFileId::ID:
            ASSERT_EQ(static_cast<const inputFileId &>(*expected).id_,
                      static_cast<const inputFileId &>(*actual).id_);
            break;
        default:
            ASSERT_TRUE(false) << "not supported";
    }
}

// The file and what describes it: inputMessageDocument itself before TDLib 1.8.65, the
// inputDocument it holds since. The fields are named alike in both.
template <typename Document>
static void compareDocument(const Document &actual, const Document &expected)
{
    compare(actual.document_, expected.document_);
    COMPARE(thumbnail_ != nullptr);
    if (actual.thumbnail_) {
        compare(actual.thumbnail_->thumbnail_, expected.thumbnail_->thumbnail_);
        COMPARE(thumbnail_->width_);
        COMPARE(thumbnail_->height_);
    }
}

static void compare(const inputMessageDocument &actual,
                    const inputMessageDocument &expected)
{
#if TDLIB_API_INPUT_PHOTO
    COMPARE(document_ != nullptr);
    if (actual.document_)
        compareDocument(*actual.document_, *expected.document_);
#else
    compareDocument(actual, expected);
#endif
    compare(actual.caption_, expected.caption_);
}

// Likewise inputMessagePhoto before TDLib 1.8.65, and the inputPhoto it holds since.
template <typename Photo>
static void comparePhoto(const Photo &actual, const Photo &expected,
                         std::vector<std::string> &m_inputPhotoPaths)
{
    ASSERT_EQ(nullptr, expected.thumbnail_) << "not supported";
    ASSERT_EQ(nullptr, actual.thumbnail_) << "not supported";
    COMPARE(added_sticker_file_ids_.size());
    for (unsigned i = 0; i < actual.added_sticker_file_ids_.size(); i++)
        COMPARE(added_sticker_file_ids_[i]);
    COMPARE(width_);
    COMPARE(height_);

    COMPARE(photo_ != nullptr);
    if (actual.photo_) {
        COMPARE(photo_->get_id());
        if (actual.photo_->get_id() == inputFileLocal::ID)
            m_inputPhotoPaths.push_back(static_cast<const inputFileLocal &>(*actual.photo_).path_);
    }
}

static void compare(const inputMessagePhoto &actual, const inputMessagePhoto &expected,
                    std::vector<std::string> &m_inputPhotoPaths)
{
#if TDLIB_API_INPUT_PHOTO
    COMPARE(photo_ != nullptr);
    if (actual.photo_)
        comparePhoto(*actual.photo_, *expected.photo_, m_inputPhotoPaths);
#else
    comparePhoto(actual, expected, m_inputPhotoPaths);
#endif
    compare(actual.caption_, expected.caption_);
    // ttl_ became the MessageSelfDestructType object self_destruct_type_
    COMPARE(self_destruct_type_ != nullptr);
}

static void compare(const object_ptr<InputMessageContent> &actual,
                    const object_ptr<InputMessageContent> &expected,
                    std::vector<std::string> &m_inputPhotoPaths)
{
    ASSERT_EQ(expected != nullptr, actual != nullptr);
    if (!actual) return;

    ASSERT_EQ(expected->get_id(), actual->get_id());
    switch (actual->get_id()) {
        case inputMessageText::ID:
            compare(static_cast<const inputMessageText &>(*actual), static_cast<const inputMessageText &>(*expected));
            break;
        case inputMessagePhoto::ID:
            compare(static_cast<const inputMessagePhoto &>(*actual), static_cast<const inputMessagePhoto &>(*expected),
                    m_inputPhotoPaths);
            break;
        case inputMessageDocument::ID:
            compare(static_cast<const inputMessageDocument &>(*actual), static_cast<const inputMessageDocument &>(*expected));
            break;
        case inputMessageVideo::ID: {
            const inputMessageVideo &actualVideo   = static_cast<const inputMessageVideo &>(*actual);
            const inputMessageVideo &expectedVideo = static_cast<const inputMessageVideo &>(*expected);
#if TDLIB_API_INPUT_PHOTO
            ASSERT_EQ(expectedVideo.video_ != nullptr, actualVideo.video_ != nullptr);
            if (actualVideo.video_)
                compare(actualVideo.video_->video_, expectedVideo.video_->video_);
#else
            compare(actualVideo.video_, expectedVideo.video_);
#endif
            compare(actualVideo.caption_, expectedVideo.caption_);
            break;
        }
        case inputMessageVoiceNote::ID: {
            const inputMessageVoiceNote &actualVoice   = static_cast<const inputMessageVoiceNote &>(*actual);
            const inputMessageVoiceNote &expectedVoice = static_cast<const inputMessageVoiceNote &>(*expected);
#if TDLIB_API_INPUT_VOICE_NOTE
            ASSERT_EQ(expectedVoice.voice_note_ != nullptr, actualVoice.voice_note_ != nullptr);
            if (actualVoice.voice_note_) {
                compare(actualVoice.voice_note_->voice_note_, expectedVoice.voice_note_->voice_note_);
                ASSERT_EQ(expectedVoice.voice_note_->duration_, actualVoice.voice_note_->duration_);
            }
#else
            compare(actualVoice.voice_note_, expectedVoice.voice_note_);
            ASSERT_EQ(expectedVoice.duration_, actualVoice.duration_);
#endif
            compare(actualVoice.caption_, expectedVoice.caption_);
            break;
        }
#if TDLIB_API_POLL_MEDIA
        case inputMessagePoll::ID:
            // All of it, as made from what the user filled in
            ASSERT_EQ(to_string(*expected), to_string(*actual));
            break;
#endif
        default:
            ASSERT_TRUE(false) << "Unsupported input message content";
    }
}

// What a message sent replies to: a message of the same chat, as the plugin sends only
static void compare(const object_ptr<InputMessageReplyTo> &actual, const object_ptr<InputMessageReplyTo> &expected)
{
    ASSERT_EQ(expected != nullptr, actual != nullptr);
    if (!actual)
        return;
    ASSERT_EQ(inputMessageReplyToMessage::ID, expected->get_id());
    ASSERT_EQ(expected->get_id(), actual->get_id());
    ASSERT_EQ(static_cast<const inputMessageReplyToMessage &>(*expected).message_id_,
              static_cast<const inputMessageReplyToMessage &>(*actual).message_id_);
    ASSERT_EQ(nullptr, static_cast<const inputMessageReplyToMessage &>(*actual).quote_);
}

static void compare(const sendMessage &actual, const sendMessage &expected,
                    std::vector<std::string> &m_inputPhotoPaths)
{
    COMPARE(chat_id_);
    compare(actual.reply_to_, expected.reply_to_);

    compare(actual.options_,               expected.options_);
    compare(actual.reply_markup_,          expected.reply_markup_);
    compare(actual.input_message_content_, expected.input_message_content_, m_inputPhotoPaths);
}

static void compare(const sendMessageAlbum &actual, const sendMessageAlbum &expected,
                    std::vector<std::string> &m_inputPhotoPaths)
{
    COMPARE(chat_id_);
    compare(actual.reply_to_, expected.reply_to_);
    COMPARE(input_message_contents_.size());
    for (size_t i = 0; i < actual.input_message_contents_.size(); i++)
        compare(actual.input_message_contents_[i], expected.input_message_contents_[i], m_inputPhotoPaths);
}

static void compare(const editMessageMedia &actual, const editMessageMedia &expected,
                    std::vector<std::string> &m_inputPhotoPaths)
{
    COMPARE(chat_id_);
    COMPARE(message_id_);
    compare(actual.input_message_content_, expected.input_message_content_, m_inputPhotoPaths);
}

static void compare(const getBasicGroupFullInfo &actual, const getBasicGroupFullInfo &expected)
{
    COMPARE(basic_group_id_);
}

static void compare(const joinChatByInviteLink &actual, const joinChatByInviteLink &expected)
{
    COMPARE(invite_link_);
}

#if TDLIB_API_IMPORTED_CONTACT
static void compare(const importedContact &actual, const importedContact &expected)
{
    COMPARE(phone_number_);
    COMPARE(first_name_);
    COMPARE(last_name_);
    COMPARE(note_ != nullptr);
}
#else
static void compare(const contact &actual, const contact &expected)
{
    COMPARE(phone_number_);
    COMPARE(first_name_);
    COMPARE(last_name_);
    COMPARE(vcard_);
    COMPARE(user_id_);
}
#endif

static void compare(const importContacts &actual, const importContacts &expected)
{
    COMPARE(contacts_.size());

    for (size_t i = 0; i < actual.contacts_.size(); i++)
        compare(*actual.contacts_[i], *expected.contacts_[i]);
}

static void compare(const addContact &actual, const addContact &expected)
{
#if TDLIB_API_IMPORTED_CONTACT
    COMPARE(user_id_);
#endif
    compare(*actual.contact_, *expected.contact_);
    COMPARE(share_phone_number_);
}

static void compare(const createPrivateChat &actual, const createPrivateChat &expected)
{
    COMPARE(user_id_);
    COMPARE(force_);
}

static void compare(const checkAuthenticationCode &actual, const checkAuthenticationCode &expected)
{
    COMPARE(code_);
}

static void compare(const registerUser &actual, const registerUser &expected)
{
    COMPARE(first_name_);
    COMPARE(last_name_);
}

static void compare(const getUser &actual, const getUser &expected)
{
    COMPARE(user_id_);
}

static void compare(const getMessage &actual, const getMessage &expected)
{
    COMPARE(chat_id_);
    COMPARE(message_id_);
}

static void compare(const getCallbackQueryAnswer &actual, const getCallbackQueryAnswer &expected)
{
    COMPARE(chat_id_);
    COMPARE(message_id_);
    ASSERT_EQ(nullptr == expected.payload_, nullptr == actual.payload_);
    if (expected.payload_) {
        ASSERT_EQ(expected.payload_->get_id(), actual.payload_->get_id());
        if (expected.payload_->get_id() == callbackQueryPayloadData::ID)
            ASSERT_EQ(static_cast<const callbackQueryPayloadData &>(*expected.payload_).data_,
                      static_cast<const callbackQueryPayloadData &>(*actual.payload_).data_);
    }
}

static void compare(const getCustomEmojiStickers &actual, const getCustomEmojiStickers &expected)
{
    COMPARE(custom_emoji_ids_);
}

static void compare(const sendChatAction &actual, const sendChatAction &expected)
{
    COMPARE(chat_id_);
    COMPARE(action_ != nullptr);
    if (actual.action_) {
        COMPARE(action_->get_id());
    }
}

static void compare(const proxyTypeHttp &actual, const proxyTypeHttp &expected)
{
    COMPARE(username_);
    COMPARE(password_);
    COMPARE(http_only_);
}

static void compare(const proxyTypeSocks5 &actual, const proxyTypeSocks5 &expected)
{
    COMPARE(username_);
    COMPARE(password_);
}

// The server and how to reach it: addProxy itself before TDLib 1.8.61, the proxy it
// holds since. The fields are named alike in both.
template <typename Proxy>
static void compareProxy(const Proxy &actual, const Proxy &expected)
{
    COMPARE(server_);
    COMPARE(port_);
    COMPARE(type_ != nullptr);
    if (actual.type_ != nullptr) {
        COMPARE(type_->get_id());
        switch (actual.type_->get_id()) {
            case proxyTypeHttp::ID:
                compare(static_cast<const proxyTypeHttp &>(*actual.type_),
                        static_cast<const proxyTypeHttp &>(*expected.type_));
                break;
            case proxyTypeSocks5::ID:
                compare(static_cast<const proxyTypeSocks5 &>(*actual.type_),
                        static_cast<const proxyTypeSocks5 &>(*expected.type_));
                break;
            default:
                ASSERT_TRUE(false) << "Unsupported proxy type";
        }
    }
}

static void compare(const addProxy &actual, const addProxy &expected)
{
#if TDLIB_API_ADDED_PROXY
    COMPARE(proxy_ != nullptr);
    if (actual.proxy_)
        compareProxy(*actual.proxy_, *expected.proxy_);
#else
    compareProxy(actual, expected);
#endif
    COMPARE(enable_);
}

static void compare(const removeProxy &actual, const removeProxy &expected)
{
    COMPARE(proxy_id_);
}

static void compare(const deleteChatHistory &actual, const deleteChatHistory &expected)
{
    COMPARE(chat_id_);
    COMPARE(remove_from_chat_list_);
    COMPARE(revoke_);
}

static void compare(const optimizeStorage &actual, const optimizeStorage &expected)
{
    COMPARE(size_);
    COMPARE(ttl_);
    COMPARE(count_);
    COMPARE(immunity_delay_);
    ASSERT_EQ(expected.chat_ids_, actual.chat_ids_);
    ASSERT_EQ(expected.exclude_chat_ids_, actual.exclude_chat_ids_);
}

static void compare(const removeContacts &actual, const removeContacts &expected)
{
    COMPARE(user_ids_.size());
    for (unsigned i = 0; i < actual.user_ids_.size(); i++)
        COMPARE(user_ids_[i]);
}

static void compare(const leaveChat &actual, const leaveChat &expected)
{
    COMPARE(chat_id_);
}

static void compare(const deleteChat &actual, const deleteChat &expected)
{
    COMPARE(chat_id_);
}

static void compare(const checkAuthenticationPassword &actual, const checkAuthenticationPassword &expected)
{
    COMPARE(password_);
}

static void compare(const preliminaryUploadFile &actual, const preliminaryUploadFile &expected)
{
    compare(actual.file_, expected.file_);

    COMPARE(file_type_ != nullptr);
    if (actual.file_type_) {
        COMPARE(file_type_->get_id());
    }

    COMPARE(priority_);
}

static void compare(const closeSecretChat &actual, const closeSecretChat &expected)
{
    COMPARE(secret_chat_id_);
}

static void compare(const getSupergroupFullInfo &actual, const getSupergroupFullInfo &expected)
{
    COMPARE(supergroup_id_);
}

static void compare(const cancelDownloadFile &actual, const cancelDownloadFile &expected)
{
    COMPARE(file_id_);
    COMPARE(only_if_pending_);
}

static void compare(const messageSenderUser &actual, const messageSenderUser &expected)
{
    COMPARE(user_id_);
}

static void compare(const setChatMemberStatus &actual, const setChatMemberStatus &expected)
{
    COMPARE(chat_id_);
    COMPARE(member_id_->get_id());
    switch (actual.member_id_->get_id()) {
        case messageSenderUser::ID:
            compare(static_cast<const messageSenderUser &>(*actual.member_id_),
                    static_cast<const messageSenderUser &>(*expected.member_id_));
            break;
    }
    COMPARE(status_ != nullptr);
    if (actual.status_) {
        COMPARE(status_->get_id());
    }
}

static void compare(const addChatMember &actual, const addChatMember &expected)
{
    COMPARE(chat_id_);
    COMPARE(user_id_);
    COMPARE(forward_limit_);
}

static void compare(const createChatInviteLink &actual, const createChatInviteLink &expected)
{
    COMPARE(chat_id_);
}

static void compare(const getSupergroupMembers &actual, const getSupergroupMembers &expected)
{
    COMPARE(supergroup_id_);
    COMPARE(filter_ != nullptr);
    if (actual.filter_) {
        COMPARE(filter_->get_id());
    }
    COMPARE(offset_);
    COMPARE(limit_);
}

static void compare(const searchPublicChat &actual, const searchPublicChat &expected)
{
    COMPARE(username_);
}

static void compare(const searchUserByPhoneNumber &actual, const searchUserByPhoneNumber &expected)
{
    COMPARE(phone_number_);
    COMPARE(only_local_);
}

static void compare(const searchContacts &actual, const searchContacts &expected)
{
    COMPARE(query_);
    COMPARE(limit_);
}

static void compare(const searchChatsOnServer &actual, const searchChatsOnServer &expected)
{
    COMPARE(query_);
    COMPARE(limit_);
}

static void compare(const checkChatInviteLink &actual, const checkChatInviteLink &expected)
{
    COMPARE(invite_link_);
}

static void compare(const getInternalLinkType &actual, const getInternalLinkType &expected)
{
    COMPARE(link_);
}

// The link's kind and what it holds, which is to reach TDLib as it came from it
static void compare(const getInternalLink &actual, const getInternalLink &expected)
{
    ASSERT_EQ(to_string(expected.type_), to_string(actual.type_));
    COMPARE(is_http_);
}

static void compare(const getMessageLinkInfo &actual, const getMessageLinkInfo &expected)
{
    COMPARE(url_);
}

static void compare(const joinChat &actual, const joinChat &expected)
{
    COMPARE(chat_id_);
}

static void compare(const createNewSecretChat &actual, const createNewSecretChat &expected)
{
    COMPARE(user_id_);
}

static void compare(const getChatHistory &actual, const getChatHistory &expected)
{
    COMPARE(chat_id_);
    COMPARE(from_message_id_);
    COMPARE(offset_);
    COMPARE(limit_);
    COMPARE(only_local_);
}

static void compare(const getMessageAvailableReactions &actual, const getMessageAvailableReactions &expected)
{
    COMPARE(chat_id_);
    COMPARE(message_id_);
    COMPARE(row_size_);
}

static void compareReaction(const object_ptr<ReactionType> &actual, const object_ptr<ReactionType> &expected)
{
    ASSERT_EQ(to_string(expected), to_string(actual));
}

static void compare(const addMessageReaction &actual, const addMessageReaction &expected)
{
    COMPARE(chat_id_);
    COMPARE(message_id_);
    compareReaction(actual.reaction_type_, expected.reaction_type_);
    COMPARE(is_big_);
    COMPARE(update_recent_reactions_);
}

static void compare(const removeMessageReaction &actual, const removeMessageReaction &expected)
{
    COMPARE(chat_id_);
    COMPARE(message_id_);
    compareReaction(actual.reaction_type_, expected.reaction_type_);
}

static void compare(const getMessageProperties &actual, const getMessageProperties &expected)
{
    COMPARE(chat_id_);
    COMPARE(message_id_);
}

static void compare(const getMessageLink &actual, const getMessageLink &expected)
{
    COMPARE(chat_id_);
    COMPARE(message_id_);
    COMPARE(media_timestamp_);
    COMPARE(for_album_);
    COMPARE(in_message_thread_);
}

static void compare(const editMessageText &actual, const editMessageText &expected,
                    std::vector<std::string> &m_inputPhotoPaths)
{
    COMPARE(chat_id_);
    COMPARE(message_id_);
    COMPARE(reply_markup_ != nullptr);
    compare(actual.input_message_content_, expected.input_message_content_, m_inputPhotoPaths);
}

static void compare(const editMessageCaption &actual, const editMessageCaption &expected)
{
    COMPARE(chat_id_);
    COMPARE(message_id_);
    COMPARE(reply_markup_ != nullptr);
    compare(actual.caption_, expected.caption_);
    COMPARE(show_caption_above_media_);
}

static void compare(const deleteMessages &actual, const deleteMessages &expected)
{
    COMPARE(chat_id_);
    COMPARE(message_ids_);
    COMPARE(revoke_);
}

static void compare(const forwardMessages &actual, const forwardMessages &expected)
{
    COMPARE(chat_id_);
    COMPARE(from_chat_id_);
    COMPARE(message_ids_);
}

static void compare(const getUserFullInfo &actual, const getUserFullInfo &expected)
{
    COMPARE(user_id_);
}

static void compare(const setMessageSenderBlockList &actual, const setMessageSenderBlockList &expected)
{
    ASSERT_EQ(messageSenderUser::ID, actual.sender_id_->get_id());
    ASSERT_EQ(static_cast<const messageSenderUser &>(*expected.sender_id_).user_id_,
              static_cast<const messageSenderUser &>(*actual.sender_id_).user_id_);
    COMPARE(block_list_ != nullptr);
}

static void compare(const reportChat &actual, const reportChat &expected)
{
    COMPARE(chat_id_);
    COMPARE(option_id_);
    COMPARE(message_ids_);
    COMPARE(text_);
}

static void compare(const readAllChatReactions &actual, const readAllChatReactions &expected)
{
    COMPARE(chat_id_);
}

static void compare(const openChat &actual, const openChat &expected)
{
    COMPARE(chat_id_);
}

static void compare(const getChat &actual, const getChat &expected)
{
    COMPARE(chat_id_);
}

static void compare(const closeChat &actual, const closeChat &expected)
{
    COMPARE(chat_id_);
}

static void compare(const getMapThumbnailFile &actual, const getMapThumbnailFile &expected)
{
    COMPARE(location_ != nullptr);
    if (expected.location_) {
        COMPARE(location_->latitude_);
        COMPARE(location_->longitude_);
    }
    COMPARE(zoom_);
    COMPARE(width_);
    COMPARE(height_);
    COMPARE(scale_);
    COMPARE(chat_id_);
}

static void compare(const getMessageAddedReactions &actual, const getMessageAddedReactions &expected)
{
    COMPARE(chat_id_);
    COMPARE(message_id_);
    compareReaction(actual.reaction_type_, expected.reaction_type_);
    COMPARE(offset_);
    COMPARE(limit_);
}

static void compareRequests(const Function &actual, const Function &expected,
                            std::vector<std::string> &m_inputPhotoPaths)
{
    ASSERT_EQ(expected.get_id(), actual.get_id()) << "Wrong request type: got " <<
        requestToString(actual) << " expected " << requestToString(expected);

#define C(class) case class::ID: \
    compare(static_cast<const class &>(actual), static_cast<const class &>(expected)); \
    break;

    switch (actual.get_id()) {
        C(setTdlibParameters)
        C(setDatabaseEncryptionKey)
        C(setAuthenticationPhoneNumber)
        C(setOption)
        case getContacts::ID: break;
        C(getChats)
        C(loadChats)
        C(viewMessages)
        C(getChatEventLog)
        C(downloadFile)
        C(getUserProfilePhotos)
        C(getChatMessageCount)
        C(searchChatMessages)
        case sendMessage::ID:
            compare(static_cast<const sendMessage &>(actual), static_cast<const sendMessage &>(expected),
                    m_inputPhotoPaths);
            break;
        C(getBasicGroupFullInfo)
        C(joinChatByInviteLink)
        C(importContacts)
        C(addContact)
        C(createPrivateChat)
        C(checkAuthenticationCode)
        C(registerUser)
        C(getMessage)
        C(getCallbackQueryAnswer)
        C(getUser)
        C(getCustomEmojiStickers)
        C(sendChatAction)
        C(addProxy)
        case disableProxy::ID: break; // no data fields
        case getProxies::ID: break; // no data fields
        C(removeProxy)
        C(deleteChatHistory)
        C(optimizeStorage)
        C(removeContacts)
        C(leaveChat)
        C(deleteChat)
        C(checkAuthenticationPassword)
        C(preliminaryUploadFile)
        C(closeSecretChat)
        C(getSupergroupFullInfo)
        C(cancelDownloadFile)
        C(setChatMemberStatus)
        C(addChatMember)
        C(createChatInviteLink)
        C(getSupergroupMembers)
        C(searchPublicChat)
        C(searchUserByPhoneNumber)
        C(searchContacts)
        C(searchChatsOnServer)
        C(getInternalLinkType)
        C(getInternalLink)
        C(checkChatInviteLink)
        C(getMessageLinkInfo)
        C(joinChat)
        C(createNewSecretChat)
        C(getChatHistory)
        C(getMessageAvailableReactions)
        C(addMessageReaction)
        C(removeMessageReaction)
        C(getMessageProperties)
        C(getMessageLink)
        C(editMessageCaption)
        C(deleteMessages)
        C(forwardMessages)
        C(getUserFullInfo)
        C(setMessageSenderBlockList)
        C(reportChat)
        C(readAllChatReactions)
        C(openChat)
        C(getChat)
        C(closeChat)
        C(getMapThumbnailFile)
        C(getMessageAddedReactions)
        case editMessageMedia::ID:
            compare(static_cast<const editMessageMedia &>(actual), static_cast<const editMessageMedia &>(expected),
                    m_inputPhotoPaths);
            break;
        case sendMessageAlbum::ID:
            compare(static_cast<const sendMessageAlbum &>(actual), static_cast<const sendMessageAlbum &>(expected),
                    m_inputPhotoPaths);
            break;
        case editMessageText::ID:
            compare(static_cast<const editMessageText &>(actual), static_cast<const editMessageText &>(expected),
                    m_inputPhotoPaths);
            break;
        case getMessages::ID:
            ASSERT_EQ(to_string(expected), to_string(actual));
            break;
#if TDLIB_API_POLL_MEDIA
        // Nothing in them made up on the way: all of each
        case setPollAnswer::ID:
        case stopPoll::ID:
        case addPollOption::ID:
        case deletePollOption::ID:
            ASSERT_EQ(to_string(expected), to_string(actual));
            break;
#endif
        default: ASSERT_TRUE(false) << "Unsupported request " << requestToString(actual);
    }
}

void TestTransceiver::verifyRequestImpl(const Function &request)
{
    ASSERT_FALSE(m_requests.empty()) << "Missing request: expected " << requestToString(request);

    std::cout << "Received request " << m_requests.front().id << ": " << requestToString(*m_requests.front().function) << "\n";
    compareRequests(*m_requests.front().function, request, m_inputPhotoPaths);
}

void TestTransceiver::verifyRequestAmong(const Function &request)
{
    std::queue<td::Client::Request> others;
    bool                            found = false;
    for (; !m_requests.empty(); m_requests.pop())
        if (!found && (m_requests.front().function->get_id() == request.get_id())) {
            found = true;
            std::cout << "Received request " << m_requests.front().id << ": " << requestToString(*m_requests.front().function) << "\n";
            compareRequests(*m_requests.front().function, request, m_inputPhotoPaths);
        } else
            others.push(std::move(m_requests.front()));
    m_requests = std::move(others);
    ASSERT_TRUE(found) << "Missing request: expected " << requestToString(request);
}

void TestTransceiver::verifyNoRequests()
{
    ASSERT_TRUE(m_requests.empty()) << "Unexpected request: " << requestToString(*m_requests.front().function);
}

void TestTransceiver::update(object_ptr<Object> object)
{
    std::cout << "Sending update: " << responseToString(*object) << "\n";
    receive({0, std::move(object)});
}

void TestTransceiver::reply(object_ptr<Object> object)
{
    ASSERT_FALSE(m_lastRequestIds.empty()) << "No requests to reply to";
    reply(m_lastRequestIds.front(), std::move(object));
    m_lastRequestIds.erase(m_lastRequestIds.begin());
}

void TestTransceiver::reply(uint64_t requestId, td::td_api::object_ptr<td::td_api::Object> object)
{
    std::cout << "Replying to request " << requestId << ": " << responseToString(*object) << "\n";
    receive({requestId, std::move(object)});
}

namespace td {
namespace td_api {

// These used to pass every field of the object positionally, and so had to be rewritten -- and
// grown #if TDLIB_VERSION_NUMBER arms -- each time TDLib inserted a field. TDLib inserts fields
// constantly: `user` and `chat` have each gained some ten since this suite was written. Setting
// only the fields a test actually looks at, and letting the rest default-initialise, is what
// keeps these compiling as the API grows.
object_ptr<user> makeUser(std::int32_t id_, std::string const &first_name_,
                          std::string const &last_name_,
                          std::string const &phone_number_,
                          object_ptr<UserStatus> &&status_)
{
    auto result = make_object<user>();

    result->id_           = id_;
    result->first_name_   = first_name_;
    result->last_name_    = last_name_;
    result->phone_number_ = phone_number_;
    result->status_       = std::move(status_);
    result->have_access_  = true;
    result->type_         = make_object<userTypeRegular>();

    return result;
}

object_ptr<chat> makeChat(std::int64_t id_,
                          object_ptr<ChatType> &&type_,
                          std::string const &title_,
                          object_ptr<message> &&last_message_,
                          std::int32_t unread_count_,
                          std::int64_t last_read_inbox_message_id_,
                          std::int64_t last_read_outbox_message_id_)
{
    auto result = make_object<chat>();

    result->id_                         = id_;
    result->type_                       = std::move(type_);
    result->title_                      = title_;
    result->permissions_                = make_object<chatPermissions>();
    result->last_message_               = std::move(last_message_);
    result->is_marked_as_unread_        = (unread_count_ > 0);
    result->unread_count_               = unread_count_;
    result->last_read_inbox_message_id_ = last_read_inbox_message_id_;
    result->last_read_outbox_message_id_= last_read_outbox_message_id_;
    result->notification_settings_      = make_object<chatNotificationSettings>();

    return result;
}

object_ptr<updateChatPosition> makeUpdateChatListMain(int64_t chatId)
{
    return makeUpdateChatList(chatId, make_object<chatListMain>());
}

object_ptr<updateChatPosition> makeUpdateChatList(int64_t chatId, object_ptr<ChatList> &&chatList)
{
    return make_object<updateChatPosition>(
        chatId,
        make_object<chatPosition>(std::move(chatList), 1, false, nullptr)
    );
}

object_ptr<updateChatPosition> makeUpdateRemoveFromChatList(int64_t chatId, object_ptr<ChatList> &&removeFrom)
{
    return make_object<updateChatPosition>(
        chatId,
        make_object<chatPosition>(std::move(removeFrom), 0, false, nullptr)
    );
}

object_ptr<loadChats> getChatsRequest()
{
    return make_object<loadChats>(make_object<chatListMain>(), 200);
}

// message.reply_to_message_id_ became reply_to_, a MessageReplyTo object; getReplyMessageId()
// in identifiers.cpp reads the message_id_ out of its messageReplyToMessage form.
object_ptr<MessageReplyTo> makeReplyTo(std::int64_t message_id_)
{
    auto result = make_object<messageReplyToMessage>();

    result->message_id_ = message_id_;

    return result;
}

object_ptr<sticker> makeSticker(std::int32_t width_, std::int32_t height_,
                                const std::string &emoji_, object_ptr<file> &&sticker_,
                                object_ptr<thumbnail> &&thumbnail_)
{
    auto result = make_object<sticker>();

    result->width_   = width_;
    result->height_  = height_;
    result->emoji_   = emoji_;
    result->sticker_   = std::move(sticker_);
    result->thumbnail_ = std::move(thumbnail_);

    return result;
}

// supergroup's username became a usernames object, and it has gained boost_level_ and a dozen
// flags besides; only what the tests assert on is set here.
object_ptr<chatMemberStatusCreator> makeCreatorStatus()
{
    auto result = make_object<chatMemberStatusCreator>();
    result->is_member_ = true;
    return result;
}

object_ptr<supergroup> makeSupergroup(std::int64_t id_, object_ptr<ChatMemberStatus> &&status_,
                                      std::int32_t member_count_)
{
    auto result = make_object<supergroup>();

    result->id_           = id_;
    result->status_       = std::move(status_);
    result->member_count_ = member_count_;

    return result;
}

// Only the fields compare(setTdlibParameters) looks at; see the note on makeUser above.
object_ptr<setTdlibParameters> makeTdlibParameters(const std::string &databaseDirectory,
                                                   bool useSecretChats, const std::string &encryptionKey)
{
    auto result = make_object<setTdlibParameters>();

    result->database_directory_      = databaseDirectory;
    result->use_secret_chats_        = useSecretChats;
    result->database_encryption_key_ = encryptionKey;

    return result;
}

// Sent after setTdlibParameters at every login: the storage optimizer is on unless "Keep inline
// downloads" is set (it is not, by default).
object_ptr<setOption> makeStorageOptimizerOption(bool useStorageOptimizer)
{
    auto value     = make_object<optionValueBoolean>();
    value->value_  = useStorageOptimizer;
    auto option    = make_object<setOption>();
    option->name_  = "use_storage_optimizer";
    option->value_ = std::move(value);
    return option;
}

object_ptr<Object> getChatsNoChatsResponse()
{
    return make_object<error>(404, "No more chats");
}

object_ptr<message> makeMessage(std::int64_t id_, std::int32_t sender_user_id_, std::int64_t chat_id_,
                                bool is_outgoing_, std::int32_t date_, object_ptr<MessageContent> &&content_)
{
    auto result = make_object<message>();

    result->id_            = id_;
    // The sender is a MessageSender object now, not a bare user id
    result->sender_id_     = make_object<messageSenderUser>(sender_user_id_);
    result->chat_id_       = chat_id_;
    result->sending_state_ = is_outgoing_ ? make_object<messageSendingStatePending>() : nullptr;
    result->is_outgoing_   = is_outgoing_;
    result->can_be_saved_  = true;
    result->date_          = date_;
    result->content_       = std::move(content_);

    return result;
}

// photoSize has gained progressive_sizes_, and is built identically by each of the helpers below
object_ptr<photoSize> makePhotoSize(object_ptr<file> &&photo, unsigned width, unsigned height)
{
    auto result = make_object<photoSize>();

    result->type_   = "whatever";
    result->photo_  = std::move(photo);
    result->width_  = width;
    result->height_ = height;

    return result;
}

object_ptr<profilePhoto> makeProfilePhoto(std::int64_t id, object_ptr<file> &&small, object_ptr<file> &&big)
{
    auto result = make_object<profilePhoto>();
    result->id_    = id;
    result->small_ = std::move(small);
    result->big_   = std::move(big);
    return result;
}

object_ptr<chatPhoto> makeChatPhoto(std::int64_t id, std::int32_t addedDate, std::vector<object_ptr<photoSize>> &&sizes)
{
    auto result = make_object<chatPhoto>();
    result->id_         = id;
    result->added_date_ = addedDate;
    result->sizes_      = std::move(sizes);
    return result;
}

object_ptr<chatPhotos> makeChatPhotos(std::vector<object_ptr<chatPhoto>> &&photos)
{
    auto result = make_object<chatPhotos>();
    result->total_count_ = photos.size();
    result->photos_      = std::move(photos);
    return result;
}

object_ptr<downloadFile> makeDownloadFileRequest(std::int32_t fileId, std::int32_t priority, bool synchronous)
{
    auto result = make_object<downloadFile>();
    result->file_id_     = fileId;
    result->priority_    = priority;
    result->offset_      = 0;
    result->limit_       = 0;
    result->synchronous_ = synchronous;
    return result;
}

object_ptr<getUserProfilePhotos> makeGetUserProfilePhotos(std::int64_t userId, std::int32_t offset, std::int32_t limit)
{
    auto result = make_object<getUserProfilePhotos>();
    result->user_id_ = userId;
    result->offset_  = offset;
    result->limit_   = limit;
    return result;
}

object_ptr<getChatMessageCount> makeGetChatMessageCount(std::int64_t chatId, object_ptr<SearchMessagesFilter> &&filter)
{
    auto result = make_object<getChatMessageCount>();
    result->chat_id_      = chatId;
    result->filter_       = std::move(filter);
    result->return_local_ = false;
    return result;
}

object_ptr<searchChatMessages> makeSearchChatMessages(std::int64_t chatId, std::int32_t limit,
                                                      object_ptr<SearchMessagesFilter> &&filter)
{
    auto result = make_object<searchChatMessages>();
    result->chat_id_ = chatId;
    result->limit_   = limit;
    result->filter_  = std::move(filter);
    return result;
}

object_ptr<foundChatMessages> makeFoundChatMessages(std::int32_t totalCount, std::vector<object_ptr<message>> &&messages)
{
    auto result = make_object<foundChatMessages>();
    result->total_count_ = totalCount;
    result->messages_    = std::move(messages);
    return result;
}

object_ptr<updateChatNotificationSettings> makeChatNotificationUpdate(std::int64_t chatId,
                                                                      object_ptr<chatNotificationSettings> settings)
{
    auto result                    = make_object<updateChatNotificationSettings>();
    result->chat_id_               = chatId;
    result->notification_settings_ = std::move(settings);
    return result;
}

object_ptr<updateScopeNotificationSettings> makeScopeNotificationUpdate(object_ptr<NotificationSettingsScope> scope,
                                                                        object_ptr<scopeNotificationSettings> settings)
{
    auto result                    = make_object<updateScopeNotificationSettings>();
    result->scope_                 = std::move(scope);
    result->notification_settings_ = std::move(settings);
    return result;
}

object_ptr<messageText> makeTextMessage(const std::string &text)
{
    auto result = make_object<messageText>();

    result->text_ = make_object<formattedText>(text, std::vector<object_ptr<textEntity>>());

    return result;
}

object_ptr<photo> makePhotoRemote(int32_t fileId, unsigned size, unsigned width, unsigned height)
{
    std::vector<object_ptr<photoSize>> sizes;
    sizes.push_back(makePhotoSize(make_object<file>(
            fileId, size, size,
            make_object<localFile>("", true, true, false, false, 0, 0, 0),
            make_object<remoteFile>("beh", "bleh", false, true, size)
        ), width, height));
    return make_object<photo>(false, nullptr, std::move(sizes));
}

object_ptr<photo> makePhotoLocal(int32_t fileId, unsigned size, const std::string &path,
                                 unsigned width, unsigned height)
{
    std::vector<object_ptr<photoSize>> sizes;
    sizes.push_back(makePhotoSize(make_object<file>(
            fileId, size, size,
            make_object<localFile>(path, true, true, false, true, 0, size, size),
            make_object<remoteFile>("beh", "bleh", false, true, size)
        ), width, height));
    return make_object<photo>(false, nullptr, std::move(sizes));
}

object_ptr<photo> makePhotoUploading(int32_t fileId, unsigned size, unsigned uploaded, const std::string &path,
                                     unsigned width, unsigned height)
{
    EXPECT_TRUE(uploaded < size);

    std::vector<object_ptr<photoSize>> sizes;
    sizes.push_back(makePhotoSize(make_object<file>(
            fileId, size, size,
            make_object<localFile>(path, true, true, false, true, 0, size, size),
            make_object<remoteFile>("beh", "bleh", false, false, uploaded)
        ), width, height));
    return make_object<photo>(false, nullptr, std::move(sizes));
}

object_ptr<chatMember> makeChatMember(int32_t userId, int32_t inviteUserId, time_t joinTime,
                                      object_ptr<ChatMemberStatus> &&memberStatus, const void *)
{
    auto result = make_object<chatMember>();
    result->member_id_        = make_object<messageSenderUser>(userId);
    result->inviter_user_id_  = inviteUserId;
    result->joined_chat_date_ = joinTime;
    result->status_           = std::move(memberStatus);
    return result;
}

object_ptr<createChatInviteLink> makeInviteLinkRequest(int64_t chatId)
{
    auto result = make_object<createChatInviteLink>();
    result->chat_id_ = chatId;
    return result;
}

object_ptr<chatInviteLink> makeChatInviteLink(const std::string &link)
{
    auto result = make_object<chatInviteLink>();
    result->invite_link_ = link;
    return result;
}

object_ptr<openChat> makeOpenChat(int64_t chatId)
{
    auto result = make_object<openChat>();
    result->chat_id_ = chatId;
    return result;
}

object_ptr<closeChat> makeCloseChat(int64_t chatId)
{
    auto result = make_object<closeChat>();
    result->chat_id_ = chatId;
    return result;
}

object_ptr<getBasicGroupFullInfo> makeGetBasicGroupFullInfo(int64_t groupId)
{
    auto result = make_object<getBasicGroupFullInfo>();
    result->basic_group_id_ = groupId;
    return result;
}

object_ptr<setOption> makeOnlineOption(bool online)
{
    auto value = make_object<optionValueBoolean>();
    value->value_ = online;
    auto result = make_object<setOption>();
    result->name_  = "online";
    result->value_ = std::move(value);
    return result;
}

object_ptr<forwardMessages> makeForwardMessages(int64_t chatId, int64_t fromChatId, int64_t messageId)
{
    auto result = make_object<forwardMessages>();
    result->chat_id_      = chatId;
    result->from_chat_id_ = fromChatId;
    result->message_ids_.push_back(messageId);
    return result;
}

object_ptr<updateChatReadInbox> makeUpdateChatReadInbox(int64_t chatId, int64_t lastReadInboxMessageId,
                                                        int32_t unreadCount)
{
    auto result = make_object<updateChatReadInbox>();
    result->chat_id_                    = chatId;
    result->last_read_inbox_message_id_ = lastReadInboxMessageId;
    result->unread_count_               = unreadCount;
    return result;
}

object_ptr<importContacts> makeImportContacts(const std::string &phoneNumber)
{
    auto result = make_object<importContacts>();
#if TDLIB_API_IMPORTED_CONTACT
    auto contact = make_object<importedContact>();
#else
    auto contact = make_object<td_api::contact>();
#endif
    contact->phone_number_ = phoneNumber;
    result->contacts_.push_back(std::move(contact));
    return result;
}

object_ptr<addContact> makeAddContact(int64_t userId, const std::string &phoneNumber,
                                      const std::string &firstName, const std::string &lastName,
                                      bool sharePhoneNumber)
{
    auto result = make_object<addContact>();
#if TDLIB_API_IMPORTED_CONTACT
    result->user_id_ = userId;
    result->contact_ = make_object<importedContact>();
#else
    result->contact_ = make_object<td_api::contact>();
    result->contact_->user_id_ = userId;
#endif
    result->contact_->phone_number_ = phoneNumber;
    result->contact_->first_name_   = firstName;
    result->contact_->last_name_    = lastName;
    result->share_phone_number_     = sharePhoneNumber;
    return result;
}

object_ptr<Object> makeChatJoined([[maybe_unused]] int64_t chatId, [[maybe_unused]] object_ptr<Object> &&olderReply)
{
#if TDLIB_API_CHAT_JOIN_RESULT
    auto result = make_object<chatJoinResultSuccess>();
    result->chat_id_ = chatId;
    return std::move(result);
#else
    return std::move(olderReply);
#endif
}

object_ptr<addProxy> makeAddProxy(const std::string &server, int32_t port,
                                  object_ptr<ProxyType> &&type)
{
    auto result = make_object<addProxy>();
#if TDLIB_API_ADDED_PROXY
    result->proxy_ = make_object<proxy>(server, port, std::move(type));
#else
    result->server_ = server;
    result->port_   = port;
    result->type_   = std::move(type);
#endif
    result->enable_ = true;
    return result;
}

#if TDLIB_API_ADDED_PROXY
using AddedProxy   = addedProxy;
using AddedProxies = addedProxies;
#else
using AddedProxy   = proxy;
using AddedProxies = proxies;
#endif

static object_ptr<AddedProxy> newAddedProxy(int32_t id, bool isEnabled)
{
    auto result = make_object<AddedProxy>();
    result->id_         = id;
    result->is_enabled_ = isEnabled;
    return result;
}

object_ptr<Object> makeAddedProxy(int32_t id, bool isEnabled)
{
    return newAddedProxy(id, isEnabled);
}

object_ptr<Object> makeAddedProxies(std::initializer_list<std::pair<int32_t, bool>> idsAndEnabled)
{
    auto result = make_object<AddedProxies>();
    for (const auto &idAndEnabled: idsAndEnabled)
        result->proxies_.push_back(newAddedProxy(idAndEnabled.first, idAndEnabled.second));
    return result;
}

object_ptr<messagePhoto> makeMessagePhoto(object_ptr<photo> &&photo_, object_ptr<formattedText> &&caption_,
                                          bool show_caption_above_media_, bool has_spoiler_, bool is_secret_)
{
    auto result = make_object<messagePhoto>();
    result->photo_                    = std::move(photo_);
    result->caption_                  = std::move(caption_);
    result->show_caption_above_media_ = show_caption_above_media_;
    result->has_spoiler_              = has_spoiler_;
    result->is_secret_                = is_secret_;
    return result;
}

object_ptr<textEntity> makeTextEntity(std::int32_t offset, std::int32_t length, object_ptr<TextEntityType> &&type)
{
    auto result = make_object<textEntity>();
    result->offset_ = offset;
    result->length_ = length;
    result->type_   = std::move(type);
    return result;
}

object_ptr<messageText> makeTextMessageWithUrls(const std::string &before, const std::vector<std::string> &urls)
{
    auto result   = make_object<messageText>();
    result->text_ = make_object<formattedText>();
    std::string &text = result->text_->text_;
    text = before;
    for (const std::string &url: urls) {
        if (!text.empty())
            text += ' ';
        result->text_->entities_.push_back(makeTextEntity(text.size(), url.size(), make_object<textEntityTypeUrl>()));
        text += url;
    }
    return result;
}

object_ptr<getInternalLinkType> makeGetInternalLinkType(const std::string &link)
{
    auto result   = make_object<getInternalLinkType>();
    result->link_ = link;
    return result;
}

object_ptr<getInternalLink> makeGetInternalLink(object_ptr<InternalLinkType> &&type, bool isHttp)
{
    auto result      = make_object<getInternalLink>();
    result->type_    = std::move(type);
    result->is_http_ = isHttp;
    return result;
}

object_ptr<checkChatInviteLink> makeCheckChatInviteLink(const std::string &link)
{
    auto result          = make_object<checkChatInviteLink>();
    result->invite_link_ = link;
    return result;
}

object_ptr<internalLinkTypeChatInvite> makeChatInviteLinkType(const std::string &link)
{
    auto result          = make_object<internalLinkTypeChatInvite>();
    result->invite_link_ = link;
    return result;
}

object_ptr<internalLinkTypeChatFolderInvite> makeChatFolderInviteLinkType(const std::string &link)
{
    auto result          = make_object<internalLinkTypeChatFolderInvite>();
    result->invite_link_ = link;
    return result;
}

object_ptr<internalLinkTypeVideoChat> makeVideoChatLinkType(const std::string &username, const std::string &hash)
{
    auto result            = make_object<internalLinkTypeVideoChat>();
    result->chat_username_ = username;
    result->invite_hash_   = hash;
    return result;
}

object_ptr<internalLinkTypePublicChat> makePublicChatLinkType(const std::string &username)
{
    auto result            = make_object<internalLinkTypePublicChat>();
    result->chat_username_ = username;
    return result;
}

object_ptr<httpUrl> makeHttpUrl(const std::string &url)
{
    auto result  = make_object<httpUrl>();
    result->url_ = url;
    return result;
}

object_ptr<textEntityTypeTextUrl> makeTextUrl(const std::string &url)
{
    auto result = make_object<textEntityTypeTextUrl>();
    result->url_ = url;
    return result;
}

object_ptr<alternativeVideo> makeAlternativeVideo(std::int64_t id, std::int32_t width, std::int32_t height,
                                                  const std::string &codec, object_ptr<file> &&video)
{
    auto result = make_object<alternativeVideo>();
    result->id_     = id;
    result->width_  = width;
    result->height_ = height;
    result->codec_  = codec;
    result->video_  = std::move(video);
    return result;
}

object_ptr<messages> makeMessages(std::vector<object_ptr<message>> &&list)
{
    auto result = make_object<messages>();
    result->total_count_ = list.size();
    result->messages_    = std::move(list);
    return result;
}

object_ptr<deleteMessages> makeDeleteMessages(std::int64_t chatId, const std::vector<std::int64_t> &messageIds,
                                              bool revoke)
{
    auto result = make_object<deleteMessages>();
    result->chat_id_     = chatId;
    result->message_ids_ = messageIds;
    result->revoke_      = revoke;
    return result;
}

object_ptr<updateMessageSendSucceeded> makeUpdateMessageSendSucceeded(object_ptr<message> &&message,
                                                                      std::int64_t oldMessageId)
{
    auto result = make_object<updateMessageSendSucceeded>();
    result->message_        = std::move(message);
    result->old_message_id_ = oldMessageId;
    return result;
}

object_ptr<updateChatTitle> makeUpdateChatTitle(std::int64_t chatId, const std::string &title)
{
    auto result = make_object<updateChatTitle>();
    result->chat_id_ = chatId;
    result->title_   = title;
    return result;
}

object_ptr<updateMessageSendFailed> makeUpdateMessageSendFailed(object_ptr<message> &&message,
                                                                std::int64_t oldMessageId, std::int32_t code,
                                                                const std::string &errorMessage)
{
    auto result = make_object<updateMessageSendFailed>();
    result->message_        = std::move(message);
    result->old_message_id_ = oldMessageId;
    result->error_          = makeError(code, errorMessage);
    return result;
}

object_ptr<updateServiceNotification> makeUpdateServiceNotification(const std::string &type,
                                                                    object_ptr<MessageContent> &&content)
{
    auto result = make_object<updateServiceNotification>();
    result->type_    = type;
    result->content_ = std::move(content);
    return result;
}

#if TDLIB_API_FREEZE_STATE
object_ptr<updateFreezeState> makeUpdateFreezeState(bool isFrozen, std::int32_t freezingDate,
                                                    std::int32_t deletionDate, const std::string &appealLink)
{
    auto result = make_object<updateFreezeState>();
    result->is_frozen_     = isFrozen;
    result->freezing_date_ = freezingDate;
    result->deletion_date_ = deletionDate;
    result->appeal_link_   = appealLink;
    return result;
}
#endif

object_ptr<error> makeError(std::int32_t code, const std::string &message)
{
    auto result = make_object<error>();
    result->code_    = code;
    result->message_ = message;
    return result;
}

object_ptr<file> makeFile(std::int32_t id, std::int64_t size, const std::string &path,
                          const std::string &uniqueId)
{
    bool downloaded = !path.empty();
    auto local = make_object<localFile>();
    local->path_                     = path;
    local->can_be_downloaded_        = true;
    local->can_be_deleted_           = true;
    local->is_downloading_completed_ = downloaded;
    local->downloaded_prefix_size_   = downloaded ? size : 0;
    local->downloaded_size_          = downloaded ? size : 0;
    auto remote = make_object<remoteFile>();
    remote->id_                     = "beh";
    remote->unique_id_              = uniqueId;
    remote->is_uploading_completed_ = true;
    remote->uploaded_size_          = size;
    auto result = make_object<file>();
    result->id_            = id;
    result->size_          = size;
    result->expected_size_ = size;
    result->local_         = std::move(local);
    result->remote_        = std::move(remote);
    return result;
}

object_ptr<formattedText> makeFormattedText(const std::string &text)
{
    auto result = make_object<formattedText>();
    result->text_ = text;
    return result;
}

object_ptr<photo> makePhotoWithSizes(std::vector<object_ptr<photoSize>> &&sizes)
{
    auto result = make_object<photo>();
    result->sizes_ = std::move(sizes);
    return result;
}

object_ptr<thumbnail> makeThumbnail(object_ptr<ThumbnailFormat> &&format, std::int32_t width, std::int32_t height,
                                    object_ptr<file> &&file)
{
    auto result = make_object<thumbnail>();
    result->format_ = std::move(format);
    result->width_  = width;
    result->height_ = height;
    result->file_   = std::move(file);
    return result;
}

object_ptr<messageDocument> makeMessageDocument(const std::string &fileName, const std::string &mimeType,
                                                object_ptr<file> &&document, const std::string &caption)
{
    auto doc = make_object<td::td_api::document>();
    doc->file_name_ = fileName;
    doc->mime_type_ = mimeType;
    doc->document_  = std::move(document);
    auto result = make_object<messageDocument>();
    result->document_ = std::move(doc);
    result->caption_  = makeFormattedText(caption);
    return result;
}

object_ptr<updateMessageContent> makeUpdateMessageContent(std::int64_t chatId, std::int64_t messageId,
                                                          object_ptr<MessageContent> &&content)
{
    auto result = make_object<updateMessageContent>();
    result->chat_id_     = chatId;
    result->message_id_  = messageId;
    result->new_content_ = std::move(content);
    return result;
}

object_ptr<updateNewMessage> makeUpdateNewMessage(object_ptr<message> &&message)
{
    auto result      = make_object<updateNewMessage>();
    result->message_ = std::move(message);
    return result;
}

object_ptr<updateChatLastMessage> makeUpdateChatLastMessage(std::int64_t chatId, object_ptr<message> &&lastMessage)
{
    auto result           = make_object<updateChatLastMessage>();
    result->chat_id_      = chatId;
    result->last_message_ = std::move(lastMessage);
    return result;
}

object_ptr<messageSticker> makeMessageSticker(object_ptr<sticker> &&sticker)
{
    auto result      = make_object<messageSticker>();
    result->sticker_ = std::move(sticker);
    return result;
}

object_ptr<updateDeleteMessages> makeUpdateDeleteMessages(std::int64_t chatId, std::int64_t messageId,
                                                          bool isPermanent, bool fromCache)
{
    auto result = make_object<updateDeleteMessages>();
    result->chat_id_      = chatId;
    result->message_ids_  = {messageId};
    result->is_permanent_ = isPermanent;
    result->from_cache_   = fromCache;
    return result;
}

object_ptr<messageReaction> makeMessageReaction(object_ptr<ReactionType> &&type, std::int32_t totalCount,
                                                bool isChosen, object_ptr<MessageSender> &&usedSender,
                                                std::vector<object_ptr<MessageSender>> &&recentSenders)
{
    auto result = make_object<messageReaction>();
    result->type_              = std::move(type);
    result->total_count_       = totalCount;
    result->is_chosen_         = isChosen;
    result->used_sender_id_    = std::move(usedSender);
    result->recent_sender_ids_ = std::move(recentSenders);
    return result;
}

object_ptr<messageInteractionInfo> makeInteractionInfo(std::vector<object_ptr<messageReaction>> &&reactions)
{
    auto list = make_object<messageReactions>();
    list->reactions_ = std::move(reactions);
    auto result = make_object<messageInteractionInfo>();
    result->reactions_ = std::move(list);
    return result;
}

object_ptr<updateMessageInteractionInfo> makeUpdateReactions(std::int64_t chatId, std::int64_t messageId,
                                                             std::vector<object_ptr<messageReaction>> &&reactions)
{
    auto result = make_object<updateMessageInteractionInfo>();
    result->chat_id_          = chatId;
    result->message_id_       = messageId;
    result->interaction_info_ = makeInteractionInfo(std::move(reactions));
    return result;
}

object_ptr<unreadReaction> makeUnreadReaction(object_ptr<ReactionType> &&type, object_ptr<MessageSender> &&sender)
{
    auto result = make_object<unreadReaction>();
    result->type_      = std::move(type);
    result->sender_id_ = std::move(sender);
    return result;
}

object_ptr<updateMessageUnreadReactions> makeUpdateUnreadReactions(std::int64_t chatId, std::int64_t messageId,
                                                                   std::vector<object_ptr<unreadReaction>> &&reactions,
                                                                   std::int32_t unreadCount)
{
    auto result = make_object<updateMessageUnreadReactions>();
    result->chat_id_               = chatId;
    result->message_id_            = messageId;
    result->unread_reactions_      = std::move(reactions);
    result->unread_reaction_count_ = unreadCount;
    return result;
}

static object_ptr<location> makeLocationObject(double latitude, double longitude, double accuracy)
{
    auto result = make_object<location>();
    result->latitude_            = latitude;
    result->longitude_           = longitude;
    result->horizontal_accuracy_ = accuracy;
    return result;
}

object_ptr<MessageContent> makeMessageLocation(double latitude, double longitude, double accuracy,
                                               std::int32_t livePeriod, std::int32_t expiresIn)
{
#if TDLIB_API_LIVE_LOCATION
    if (livePeriod) {
        auto live = make_object<liveLocation>();
        live->location_    = makeLocationObject(latitude, longitude, accuracy);
        live->live_period_ = livePeriod;
        auto result = make_object<messageLiveLocation>();
        result->location_   = std::move(live);
        result->expires_in_ = expiresIn;
        return result;
    }
#endif
    auto result = make_object<messageLocation>();
    result->location_ = makeLocationObject(latitude, longitude, accuracy);
#if !TDLIB_API_LIVE_LOCATION
    result->live_period_ = livePeriod;
    result->expires_in_  = expiresIn;
#endif
    return result;
}

object_ptr<messageVenue> makeMessageVenue(double latitude, double longitude, const std::string &title,
                                          const std::string &address)
{
    auto place = make_object<venue>();
    place->location_ = makeLocationObject(latitude, longitude, 0);
    place->title_    = title;
    place->address_  = address;
    auto result = make_object<messageVenue>();
    result->venue_ = std::move(place);
    return result;
}

object_ptr<messageVideo> makeMessageVideo(object_ptr<video> &&video_,
                                          std::vector<object_ptr<alternativeVideo>> &&alternative_videos_,
                                          object_ptr<photo> &&cover_, std::int32_t start_timestamp_,
                                          object_ptr<formattedText> &&caption_,
                                          bool show_caption_above_media_, bool has_spoiler_, bool is_secret_)
{
    auto result = make_object<messageVideo>();
    result->video_                    = std::move(video_);
    result->alternative_videos_       = std::move(alternative_videos_);
    result->cover_                    = std::move(cover_);
    result->start_timestamp_          = start_timestamp_;
    result->caption_                  = std::move(caption_);
    result->show_caption_above_media_ = show_caption_above_media_;
    result->has_spoiler_              = has_spoiler_;
    result->is_secret_                = is_secret_;
    return result;
}

object_ptr<messageCall> makeMessageCall(bool is_video_, object_ptr<CallDiscardReason> &&discard_reason_,
                                        std::int32_t duration_)
{
    auto result = make_object<messageCall>();
    result->is_video_       = is_video_;
    result->discard_reason_ = std::move(discard_reason_);
    result->duration_       = duration_;
    return result;
}

object_ptr<chatMemberStatusCreator> makeChatMemberStatusCreator(std::string const &,
                                                                bool is_anonymous_, bool is_member_)
{
    // custom_title_ is gone from TDLib; the tests leave it empty anyway.
    auto result = make_object<chatMemberStatusCreator>();
    result->is_anonymous_ = is_anonymous_;
    result->is_member_    = is_member_;
    return result;
}

object_ptr<sendMessage> makeSendMessage(std::int64_t chat_id_, std::int64_t,
                                        object_ptr<InputMessageReplyTo> &&reply_to_,
                                        object_ptr<messageSendOptions> &&options_,
                                        object_ptr<ReplyMarkup> &&reply_markup_,
                                        object_ptr<InputMessageContent> &&input_message_content_)
{
    auto result = make_object<sendMessage>();
    result->chat_id_               = chat_id_;
    result->reply_to_              = std::move(reply_to_);
    result->options_               = std::move(options_);
    result->reply_markup_          = std::move(reply_markup_);
    result->input_message_content_ = std::move(input_message_content_);
    return result;
}

object_ptr<inputMessagePhoto> makeInputMessagePhoto(object_ptr<InputFile> &&photo_,
                                                    object_ptr<inputThumbnail> &&thumbnail_,
                                                    std::vector<std::int32_t> &&added_sticker_file_ids_,
                                                    std::int32_t width_, std::int32_t height_,
                                                    object_ptr<formattedText> &&caption_,
                                                    bool show_caption_above_media_,
                                                    object_ptr<MessageSelfDestructType> &&self_destruct_type_,
                                                    bool has_spoiler_)
{
    auto result = make_object<inputMessagePhoto>();
#if TDLIB_API_INPUT_PHOTO
    result->photo_ = make_object<inputPhoto>();
    inputPhoto &photo = *result->photo_;
#else
    inputMessagePhoto &photo = *result;
#endif
    photo.photo_                  = std::move(photo_);
    photo.thumbnail_              = std::move(thumbnail_);
    photo.added_sticker_file_ids_ = std::move(added_sticker_file_ids_);
    photo.width_                  = width_;
    photo.height_                 = height_;
    result->caption_                  = std::move(caption_);
    result->show_caption_above_media_ = show_caption_above_media_;
    result->self_destruct_type_       = std::move(self_destruct_type_);
    result->has_spoiler_              = has_spoiler_;
    return result;
}

object_ptr<inputMessageDocument> makeInputMessageDocument(object_ptr<InputFile> &&document_,
                                                          object_ptr<inputThumbnail> &&thumbnail_,
                                                          bool disable_content_type_detection_,
                                                          object_ptr<formattedText> &&caption_)
{
    auto result = make_object<inputMessageDocument>();
#if TDLIB_API_INPUT_PHOTO
    result->document_ = make_object<inputDocument>();
    inputDocument &document = *result->document_;
#else
    inputMessageDocument &document = *result;
#endif
    document.document_                       = std::move(document_);
    document.thumbnail_                      = std::move(thumbnail_);
    document.disable_content_type_detection_ = disable_content_type_detection_;
    result->caption_ = std::move(caption_);
    return result;
}

object_ptr<inputMessageVideo> makeInputMessageVideo(object_ptr<InputFile> &&video_, object_ptr<formattedText> &&caption_)
{
    auto result = make_object<inputMessageVideo>();
#if TDLIB_API_INPUT_PHOTO
    result->video_ = make_object<inputVideo>();
    result->video_->video_ = std::move(video_);
#else
    result->video_ = std::move(video_);
#endif
    result->caption_ = std::move(caption_);
    return result;
}

object_ptr<inputMessageVoiceNote> makeInputMessageVoiceNote(object_ptr<InputFile> &&voiceNote_, int32_t duration_,
                                                            object_ptr<formattedText> &&caption_)
{
    auto result = make_object<inputMessageVoiceNote>();
#if TDLIB_API_INPUT_VOICE_NOTE
    result->voice_note_ = make_object<inputVoiceNote>();
    result->voice_note_->voice_note_ = std::move(voiceNote_);
    result->voice_note_->duration_   = duration_;
#else
    result->voice_note_ = std::move(voiceNote_);
    result->duration_   = duration_;
#endif
    result->caption_ = std::move(caption_);
    return result;
}

object_ptr<reportOption> makeReportOption(std::string const &id_, std::string const &text_)
{
    auto result = make_object<reportOption>();
    result->id_   = id_;
    result->text_ = text_;
    return result;
}

object_ptr<reportChatResultOptionRequired> makeReportOptionRequired(std::string const &title_,
                                                                     std::vector<object_ptr<reportOption>> &&options_)
{
    auto result = make_object<reportChatResultOptionRequired>();
    result->title_   = title_;
    result->options_ = std::move(options_);
    return result;
}

object_ptr<reportChatResultTextRequired> makeReportTextRequired(std::string const &option_id_, bool is_optional_)
{
    auto result = make_object<reportChatResultTextRequired>();
    result->option_id_   = option_id_;
    result->is_optional_ = is_optional_;
    return result;
}

object_ptr<getMessageLink> makeGetMessageLink(std::int64_t chat_id_, std::int64_t message_id_)
{
    auto result = make_object<getMessageLink>();
    result->chat_id_    = chat_id_;
    result->message_id_ = message_id_;
    return result;
}

}
}
