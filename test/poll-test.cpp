#include "buildopt.h"
#include "fixture.h"
#include "libpurple-mock.h"
#include "poll-draft.h"
#include "td-client.h"

static PollDraft makeDraft()
{
    PollDraft draft;
    draft.question = "Чай чи кава?";
    draft.options  = {"Чай", "Кава"};
    return draft;
}

TEST(PollDraft, Valid)
{
    EXPECT_EQ("", checkPollDraft(makeDraft(), PollLimits(), 1000));
}

TEST(PollDraft, Question)
{
    PollDraft draft = makeDraft();
    draft.question  = "  ";
    EXPECT_EQ("Ask a question.", checkPollDraft(draft, PollLimits(), 1000));
    // Characters, not bytes, are counted
    draft.question = std::string();
    for (int i = 0; i < 255; i++)
        draft.question += "ї";
    EXPECT_EQ("", checkPollDraft(draft, PollLimits(), 1000));
    draft.question += "ї";
    EXPECT_EQ("The question is too long: at most 255 characters.", checkPollDraft(draft, PollLimits(), 1000));
}

TEST(PollDraft, Answers)
{
    PollDraft  draft = makeDraft();
    PollLimits limits;
    draft.options.pop_back();
    EXPECT_EQ("Give at least two answers to choose from.", checkPollDraft(draft, limits, 1000));
    // Voters may add the rest
    draft.addingOptions = true;
    draft.anonymous     = false;
    EXPECT_EQ("", checkPollDraft(draft, limits, 1000));
    draft.options.clear();
    EXPECT_EQ("Give an answer to choose.", checkPollDraft(draft, limits, 1000));

    draft = makeDraft();
    draft.options.push_back("Чай");
    EXPECT_EQ("Answer 3 is given twice.", checkPollDraft(draft, limits, 1000));
    draft.options.back() = std::string(101, 'x');
    EXPECT_EQ("Answer 3 is too long: at most 100 characters.", checkPollDraft(draft, limits, 1000));
    draft.options.back() = "Какао";
    limits.maxOptions    = 2;
    EXPECT_EQ("Too many answers: at most 2.", checkPollDraft(draft, limits, 1000));
}

TEST(PollDraft, UnknownLimits)
{
    // Not known, so not checked
    PollDraft  draft = makeDraft();
    PollLimits limits;
    limits.questionLength    = 0;
    limits.optionLength      = 0;
    limits.explanationLength = 0;
    draft.question += std::string(300, 'x');
    draft.options.back() += std::string(300, 'x');
    draft.quiz        = true;
    draft.correct     = {0};
    draft.explanation = std::string(300, 'x');
    EXPECT_EQ("", checkPollDraft(draft, limits, 1000));
}

TEST(PollDraft, Quiz)
{
    PollDraft draft = makeDraft();
    draft.quiz      = true;
    EXPECT_EQ("Mark the correct answer.", checkPollDraft(draft, PollLimits(), 1000));
    draft.correct = {0, 1};
    EXPECT_EQ("Only one answer can be correct, unless several may be chosen.",
              checkPollDraft(draft, PollLimits(), 1000));
    draft.multipleAnswers = true;
    EXPECT_EQ("", checkPollDraft(draft, PollLimits(), 1000));
    // Not where voters may add answers
    draft.anonymous     = false;
    draft.addingOptions = true;
    EXPECT_EQ("Voters can add answers only to a poll that is not anonymous, nor a quiz, nor in a channel.",
              checkPollDraft(draft, PollLimits(), 1000));
}

TEST(PollDraft, Channel)
{
    PollDraft  draft = makeDraft();
    PollLimits limits;
    limits.channel  = true;
    draft.anonymous = false;
    EXPECT_EQ("A poll in a channel is anonymous.", checkPollDraft(draft, limits, 1000));
    draft.anonymous    = true;
    draft.countries    = {"UA", "PL", "DE"};
    limits.maxCountries = 2;
    EXPECT_EQ("Too many countries: at most 2.", checkPollDraft(draft, limits, 1000));
}

TEST(PollDraft, Closing)
{
    PollDraft  draft = makeDraft();
    PollLimits limits;
    limits.maxOpenPeriod = 86400 * 10;
    draft.closeDate      = 1000;
    EXPECT_EQ("The time to close the poll is past.", checkPollDraft(draft, limits, 1000));
    draft.closeDate = 1000 + 86400 * 10;
    EXPECT_EQ("", checkPollDraft(draft, limits, 1000));
    draft.closeDate++;
    EXPECT_EQ("A poll can stay open for at most 10 days.", checkPollDraft(draft, limits, 1000));
    draft.closeDate  = 0;
    draft.openPeriod = 86400 * 11;
    EXPECT_EQ("A poll can stay open for at most 10 days.", checkPollDraft(draft, limits, 1000));
}

TEST(PollDraft, CountryCodes)
{
    std::vector<std::string> codes;
    EXPECT_TRUE(parseCountryCodes(" ua, pl;UA  de ", codes));
    EXPECT_EQ(std::vector<std::string>({"UA", "PL", "DE"}), codes);
    EXPECT_TRUE(parseCountryCodes("", codes));
    EXPECT_TRUE(codes.empty());
    EXPECT_FALSE(parseCountryCodes("UKR", codes));
    EXPECT_FALSE(parseCountryCodes("U1", codes));
}

TEST(PollDraft, CloseDate)
{
    time_t date;
    ASSERT_TRUE(parseCloseDate(" 2026-12-31 18:05 ", date));
    struct tm local;
    localtime_r(&date, &local);
    EXPECT_EQ(2026 - 1900, local.tm_year);
    EXPECT_EQ(11, local.tm_mon);
    EXPECT_EQ(31, local.tm_mday);
    EXPECT_EQ(18, local.tm_hour);
    EXPECT_EQ(5, local.tm_min);
    EXPECT_FALSE(parseCloseDate("2026-02-30 18:00", date));
    EXPECT_FALSE(parseCloseDate("2026-12-31", date));
    EXPECT_FALSE(parseCloseDate("2026-12-31 18:00 tomorrow", date));
    EXPECT_FALSE(parseCloseDate("2026-12-31 24:00", date));

    // An hour skipped when the clocks go forward, which mktime would move to the next
    const char *zone  = getenv("TZ");
    std::string saved = zone ? zone : "";
    setenv("TZ", "EST5EDT,M3.2.0,M11.1.0", 1);
    tzset();
    EXPECT_FALSE(parseCloseDate("2027-03-14 02:30", date));
    EXPECT_TRUE(parseCloseDate("2027-03-14 01:30", date));
    if (zone)
        setenv("TZ", saved.c_str(), 1);
    else
        unsetenv("TZ");
    tzset();
}

#if TDLIB_API_POLL_MEDIA

class PollTest: public CommTest {
protected:
    const int32_t     groupId             = 700;
    const int64_t     groupChatId         = 7000;
    const std::string groupChatTitle      = "Title";
    const std::string groupChatPurpleName = "chat" + std::to_string(groupChatId);

    void loginWithBasicGroup(object_ptr<ChatMemberStatus> status, bool polls = true);
    PurpleTdClient *getClient() { return PurpleTdClient::findConnected(("+" + selfPhoneNumber).c_str()); }
};

void PollTest::loginWithBasicGroup(object_ptr<ChatMemberStatus> status, bool polls)
{
    auto type             = make_object<chatTypeBasicGroup>();
    type->basic_group_id_ = groupId;
    object_ptr<chat> group = makeChat(groupChatId, std::move(type), groupChatTitle, nullptr, 0, 0, 0);
    group->permissions_->can_send_basic_messages_ = true;
    group->permissions_->can_send_polls_          = polls;
    auto basic           = make_object<basicGroup>();
    basic->id_           = groupId;
    basic->member_count_ = 2;
    basic->status_       = std::move(status);
    basic->is_active_    = true;
    auto chatList          = make_object<chats>();
    chatList->total_count_ = 1;
    chatList->chat_ids_    = {groupChatId};
    auto groupUpdate          = make_object<updateBasicGroup>();
    groupUpdate->basic_group_ = std::move(basic);
    auto chatUpdate   = make_object<updateNewChat>();
    chatUpdate->chat_ = std::move(group);
    login(
        {
            std::move(groupUpdate),
            std::move(chatUpdate),
            makeUpdateChatListMain(groupChatId)
        },
        make_object<users>(),
        std::move(chatList),
        {
            std::make_unique<AddChatEvent>(groupChatPurpleName, groupChatTitle, account, nullptr, nullptr),
        },
        {
            makeGetBasicGroupFullInfo(groupId)
        }
    );
}

TEST_F(PollTest, CanSend)
{
    loginWithBasicGroup(make_object<chatMemberStatusMember>());
    PurpleTdClient *client = getClient();
    ASSERT_NE(nullptr, client);
    EXPECT_TRUE(client->canSendPoll(ChatId::fromString(std::to_string(groupChatId).c_str())));

    // Not to a person, only to a bot
    tgl.update(standardUpdateUser(0));
    tgl.update(standardPrivateChat(0));
    prpl.discardEvents();
    EXPECT_FALSE(client->canSendPoll(ChatId::fromString(std::to_string(chatIds[0]).c_str())));
}

TEST_F(PollTest, NotInGroup)
{
    // The group keeps its members from sending polls
    loginWithBasicGroup(make_object<chatMemberStatusMember>(), false);
    PurpleTdClient *client = getClient();
    ASSERT_NE(nullptr, client);
    EXPECT_FALSE(client->canSendPoll(ChatId::fromString(std::to_string(groupChatId).c_str())));
}

TEST_F(PollTest, Restricted)
{
    auto permissions = make_object<chatPermissions>();
    permissions->can_send_basic_messages_ = true;
    auto restricted          = make_object<chatMemberStatusRestricted>();
    restricted->is_member_   = true;
    restricted->permissions_ = std::move(permissions);
    loginWithBasicGroup(std::move(restricted));
    PurpleTdClient *client = getClient();
    ASSERT_NE(nullptr, client);
    EXPECT_FALSE(client->canSendPoll(ChatId::fromString(std::to_string(groupChatId).c_str())));
}

TEST_F(PollTest, Send)
{
    loginWithBasicGroup(make_object<chatMemberStatusMember>());
    PurpleTdClient *client = getClient();
    ASSERT_NE(nullptr, client);

    PollDraft draft   = makeDraft();
    draft.description = "Зранку";
    draft.anonymous   = false;
    draft.revoting    = false;
    draft.shuffle     = true;
    draft.quiz        = true;
    draft.correct     = {1};
    draft.explanation = "Кава бадьорить";
    draft.openPeriod  = 3600;
    // A chat removed while the poll was being made: the window keeps the draft, and says why
    EXPECT_EQ("This chat is no longer in the account's list.",
              client->sendPoll(ChatId::fromString(std::to_string(groupChatId + 1).c_str()), draft));
    tgl.verifyNoRequests();
    EXPECT_EQ("", client->sendPoll(ChatId::fromString(std::to_string(groupChatId).c_str()), draft));

    auto poll = make_object<inputMessagePoll>();
    poll->question_ = makeFormattedText("Чай чи кава?");
    for (const char *text: {"Чай", "Кава"}) {
        auto option   = make_object<inputPollOption>();
        option->text_ = makeFormattedText(text);
        poll->options_.push_back(std::move(option));
    }
    poll->description_     = makeFormattedText("Зранку");
    poll->is_anonymous_    = false;
    poll->shuffle_options_ = true;
    auto quiz                 = make_object<inputPollTypeQuiz>();
    quiz->correct_option_ids_ = {1};
    quiz->explanation_        = makeFormattedText("Кава бадьорить");
    poll->type_               = std::move(quiz);
    poll->open_period_ = 3600;
    auto request = make_object<sendMessage>();
    request->chat_id_               = groupChatId;
    request->input_message_content_ = std::move(poll);
    tgl.verifyRequest(*request);

    // Refused: said in the group
    tgl.reply(makeError(400, "POLL_ANSWERS_INVALID"));
    prpl.verifyEvents(ServGotJoinedChatEvent(connection, 1, groupChatPurpleName, groupChatTitle),
                      ConversationWriteEvent(groupChatPurpleName, " ",
                                             "Failed to send message: code 400 (POLL_ANSWERS_INVALID)",
                                             PURPLE_MESSAGE_SYSTEM, 0));
}

// A group deleted here while its poll is being made: the poll is kept, and a refusal of one sent
// before is told in a notice, the tab showing nothing more
TEST_F(PollTest, SendToDeletedChat)
{
    loginWithBasicGroup(make_object<chatMemberStatusMember>());
    PurpleTdClient *client = getClient();
    ASSERT_NE(nullptr, client);
    ChatId chat = ChatId::fromString(std::to_string(groupChatId).c_str());
    EXPECT_EQ("", client->sendPoll(chat, makeDraft()));
    auto poll       = make_object<inputMessagePoll>();
    poll->question_ = makeFormattedText("Чай чи кава?");
    for (const char *text: {"Чай", "Кава"}) {
        auto option   = make_object<inputPollOption>();
        option->text_ = makeFormattedText(text);
        poll->options_.push_back(std::move(option));
    }
    poll->is_anonymous_    = true;
    poll->allows_revoting_ = true;
    poll->type_            = make_object<inputPollTypeRegular>();
    auto request                    = make_object<sendMessage>();
    request->chat_id_               = groupChatId;
    request->input_message_content_ = std::move(poll);
    uint64_t sendId = tgl.verifyRequest(*request);

    takeLastNotifyMessage();
    client->deleteLocalChat(chat);
    auto history                    = make_object<deleteChatHistory>();
    history->chat_id_               = groupChatId;
    history->remove_from_chat_list_ = true;
    auto files       = make_object<optimizeStorage>();
    files->chat_ids_ = {groupChatId};
    tgl.verifyRequests({std::move(history), std::move(files)});
    prpl.discardEvents();
    EXPECT_EQ("This chat is no longer in the account's list.", client->sendPoll(chat, makeDraft()));
    tgl.verifyNoRequests();

    tgl.reply(sendId, makeError(400, "POLL_ANSWERS_INVALID"));
    EXPECT_EQ("Failed to send message\nFailed to send message: code 400 (POLL_ANSWERS_INVALID)\n",
              takeLastNotifyMessage());
    prpl.verifyNoEvents();
}

#endif

#if TDLIB_API_POLL_MEDIA

class PollVoteTest: public CommTest {
protected:
    const int64_t messageId = 1;
    const int32_t date      = 10001;

    PurpleTdClient *getClient() { return PurpleTdClient::findConnected(("+" + selfPhoneNumber).c_str()); }
};

// An answer added to a poll, or removed from it, as Telegram tells of it in a message
static object_ptr<MessageContent> makeOptionChange(bool added, int64_t pollMessageId, const std::string &id,
                                                   const std::string &text)
{
    if (added) {
        auto content              = make_object<messagePollOptionAdded>();
        content->poll_message_id_ = pollMessageId;
        content->option_id_       = id;
        content->text_            = makeFormattedText(text);
        return content;
    }
    auto content              = make_object<messagePollOptionDeleted>();
    content->poll_message_id_ = pollMessageId;
    content->option_id_       = id;
    content->text_            = makeFormattedText(text);
    return content;
}

static object_ptr<poll> makeShownPollObject(bool chosen, bool closed)
{
    auto result = make_object<poll>();
    result->id_       = 77;
    result->question_ = makeFormattedText("Чай чи кава?");
    int index = 0;
    for (const char *text: {"Чай", "Кава"}) {
        auto option   = make_object<pollOption>();
        option->id_   = std::to_string(index);
        option->text_ = makeFormattedText(text);
        option->is_chosen_        = chosen && (index == 1);
        option->voter_count_      = index + 1;
        option->vote_percentage_  = (index + 1) * 100 / 3;
        result->options_.push_back(std::move(option));
        index++;
    }
    result->total_voter_count_ = 3;
    result->can_see_results_   = true;
    result->is_anonymous_      = true;
    result->allows_revoting_   = true;
    result->type_              = make_object<pollTypeRegular>();
    result->is_closed_         = closed;
    return result;
}

static std::string messageTime(time_t timestamp)
{
    char buf[80];
    strftime(buf, sizeof(buf), "%x %X", localtime(&timestamp));
    return buf;
}

static object_ptr<MessageContent> makePollContent(bool chosen, bool closed)
{
    auto content          = make_object<messagePoll>();
    content->poll_        = makeShownPollObject(chosen, closed);
    content->description_ = makeFormattedText("Зранку");
    return content;
}

TEST_F(PollVoteTest, Receive)
{
    loginWithOneContact();

    // Not voted in: no votes shown, but how many voted
    tgl.update(make_object<updateNewMessage>(makeMessage(messageId, userIds[0], chatIds[0], false, date,
                                                         makePollContent(false, false))));
    prpl.verifyEvents(ServGotImEvent(connection, purpleUserName(0),
                                     "\xf0\x9f\x93\x8a <b>Чай чи кава?</b>\nЗранку\n"
                                     "\xe2\x97\x8b Чай\n\xe2\x97\x8b Кава\nVotes: 3 · anonymous",
                                     PURPLE_MESSAGE_RECV, date));
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));

    // Voted in: the votes, and which was chosen; closing it is no edit
    tgl.update(make_object<updateNewMessage>(makeMessage(messageId + 1, userIds[0], chatIds[0], false, date + 1,
                                                         makePollContent(true, true))));
    prpl.verifyEvents(ServGotImEvent(connection, purpleUserName(0),
                                     "\xf0\x9f\x93\x8a <b>Чай чи кава?</b>\nЗранку\n"
                                     "\xe2\x97\x8b Чай \xe2\x80\x94 1 (33%)\n\xe2\x97\x8f Кава \xe2\x80\x94 2 (66%)\n"
                                     "Closed · Votes: 3 · anonymous",
                                     PURPLE_MESSAGE_RECV, date + 1));
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId + 1}, nullptr, true));
    tgl.update(makeUpdateMessageContent(chatIds[0], messageId, makePollContent(false, true)));
    tgl.verifyNoRequests();
    prpl.verifyEvents(ConversationWriteEvent(purpleUserName(0), purpleUserName(0), "The poll from " + messageTime(date) + " is closed",
                                             PURPLE_MESSAGE_NO_LOG, 0));

    // Its votes as they come: nothing to show them in but Pidgin's tab
    tgl.update(make_object<updatePoll>(makeShownPollObject(true, false)));
    tgl.verifyNoRequests();
    prpl.verifyNoEvents();

    // An answer added to it, and one removed from a poll not shown
    tgl.update(make_object<updateNewMessage>(makeMessage(
        messageId + 2, userIds[0], chatIds[0], false, date + 2,
        makeOptionChange(true, messageId, "2", "Какао"))));
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId + 2}, nullptr, true));
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), purpleUserName(0),
        userFirstNames[0] + " " + userLastNames[0] + " added the answer \"Какао\" to the poll from " + messageTime(date),
        PURPLE_MESSAGE_SYSTEM, date + 2));
    tgl.update(make_object<updateNewMessage>(makeMessage(
        messageId + 3, userIds[0], chatIds[0], false, date + 3,
        makeOptionChange(false, messageId + 100, "2", "Какао"))));
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId + 3}, nullptr, true));
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), purpleUserName(0),
        userFirstNames[0] + " " + userLastNames[0] + " removed the answer \"Какао\" from a poll",
        PURPLE_MESSAGE_SYSTEM, date + 3));
}

TEST_F(PollVoteTest, Actions)
{
    loginWithOneContact();
    tgl.update(make_object<updateNewMessage>(makeMessage(messageId, userIds[0], chatIds[0], false, date,
                                                         makePollContent(false, false))));
    prpl.discardEvents();
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
    PurpleTdClient     *client = getClient();
    PurpleConversation *conv   = purple_find_conversation_with_account(PURPLE_CONV_TYPE_IM,
                                                                       purpleUserName(0).c_str(), account);
    ASSERT_NE(nullptr, client);
    ASSERT_NE(nullptr, conv);
    MessageId id = MessageId::fromString(std::to_string(messageId).c_str());

    EXPECT_TRUE(client->pollAction(conv, id, PollAction::Vote, {0, 1}, ""));
    tgl.verifyRequest(setPollAnswer(chatIds[0], messageId, {0, 1}));
    tgl.reply(make_object<ok>());

    client->pollAction(conv, id, PollAction::Retract, {}, "");
    tgl.verifyRequest(setPollAnswer(chatIds[0], messageId, {}));
    tgl.reply(make_object<ok>());

    client->pollAction(conv, id, PollAction::Stop, {}, "");
    tgl.verifyRequest(stopPoll(chatIds[0], messageId, nullptr));
    tgl.reply(make_object<ok>());

    client->pollAction(conv, id, PollAction::DeleteOption, {1}, "1");
    tgl.verifyRequest(deletePollOption(chatIds[0], messageId, "1"));
    // Refused: said in the conversation
    tgl.reply(makeError(400, "POLL_OPTION_INVALID <1>"));
    prpl.verifyEvents(ConversationWriteEvent(purpleUserName(0), purpleUserName(0),
                                             "The poll could not be changed: code 400 (POLL_OPTION_INVALID &lt;1&gt;)",
                                             PURPLE_MESSAGE_SYSTEM, 0));
    // And shown again as Telegram has it, not as asked for
    tgl.verifyRequest(getMessages(chatIds[0], {messageId}));
    std::vector<object_ptr<message>> messages;
    messages.push_back(makeMessage(messageId, userIds[0], chatIds[0], false, date, makePollContent(false, false)));
    tgl.reply(make_object<td::td_api::messages>(1, std::move(messages)));
    tgl.verifyNoRequests();
    prpl.verifyNoEvents();
}

// As in a tab left open, while its account is connecting again: the caller puts the choice back
TEST_F(PollVoteTest, ChatNotKnown)
{
    loginWithOneContact();
    PurpleTdClient     *client = getClient();
    PurpleConversation *conv   = purple_conversation_new(PURPLE_CONV_TYPE_IM, account, purpleUserName(1).c_str());
    ASSERT_NE(nullptr, client);
    prpl.discardEvents();

    EXPECT_FALSE(client->pollAction(conv, MessageId::fromString("1"), PollAction::Vote, {0}, ""));
    tgl.verifyNoRequests();
    prpl.verifyNoEvents();
}

// A poll whose voters are named, each answer's given as many as voted for it
static object_ptr<MessageContent> makePublicPollContent(const std::vector<int64_t> &tea,
                                                        const std::vector<int64_t> &coffee, int32_t teaVotes = -1)
{
    auto content = make_object<messagePoll>();
    content->poll_ = makeShownPollObject(true, false);
    content->poll_->is_anonymous_ = false;
    int index = 0;
    for (const std::vector<int64_t> *voters: {&tea, &coffee}) {
        pollOption &option = *content->poll_->options_[index++];
        option.voter_count_ = voters->size();
        option.recent_voter_ids_.clear();
        for (int64_t voter: *voters)
            option.recent_voter_ids_.push_back(make_object<messageSenderUser>(voter));
    }
    if (teaVotes >= 0)
        content->poll_->options_[0]->voter_count_ = teaVotes;
    return content;
}

// Votes told of in the tab, unlogged: by whom, if all who voted are known, else as counts
TEST_F(PollVoteTest, VoteNotices)
{
    loginWithOneContact();
    tgl.update(make_object<updateNewMessage>(makeMessage(messageId, userIds[0], chatIds[0], false, date,
                                                         makePublicPollContent({}, {selfId}))));
    prpl.discardEvents();
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
    std::string        from  = " in the poll from " + messageTime(date);
    std::string        name  = userFirstNames[0] + " " + userLastNames[0];
    PurpleMessageFlags flags = PURPLE_MESSAGE_NO_LOG;

    tgl.update(makeUpdateMessageContent(chatIds[0], messageId, makePublicPollContent({userIds[0]}, {selfId})));
    prpl.verifyEvents(ConversationWriteEvent(purpleUserName(0), purpleUserName(0), name + " voted for \"Чай\"" + from, flags, 0));
    tgl.update(makeUpdateMessageContent(chatIds[0], messageId,
                                                 makePublicPollContent({}, {selfId, userIds[0]})));
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), purpleUserName(0), name + " changed the vote" + from + ": for \"Кава\", not \"Чай\"", flags, 0));
    tgl.update(makeUpdateMessageContent(chatIds[0], messageId, makePublicPollContent({}, {selfId})));
    prpl.verifyEvents(ConversationWriteEvent(purpleUserName(0), purpleUserName(0), name + " took back the vote for \"Кава\"" + from,
                                             flags, 0));
    // More voted than TDLib names
    tgl.update(makeUpdateMessageContent(chatIds[0], messageId, makePublicPollContent({}, {selfId}, 3)));
    prpl.verifyEvents(ConversationWriteEvent(purpleUserName(0), purpleUserName(0), "Votes" + from + ": \"Чай\": 0 → 3", flags, 0));
    tgl.verifyNoRequests();
}

// Deleted, its message is not fetched for its votes as the chat is opened, nor, so, drawn again
TEST_F(PollVoteTest, DeletedForgotten)
{
    loginWithOneContact();
    for (int64_t id: {messageId, messageId + 1}) {
        tgl.update(make_object<updateNewMessage>(makeMessage(id, userIds[0], chatIds[0], false, date,
                                                             makePollContent(false, false))));
        tgl.verifyRequest(viewMessages(chatIds[0], {id}, nullptr, true));
    }
    tgl.update(makeUpdateDeleteMessages(chatIds[0], messageId, true, false));
    prpl.discardEvents();
    PurpleTdClient     *client = getClient();
    PurpleConversation *conv   = purple_find_conversation_with_account(PURPLE_CONV_TYPE_IM,
                                                                       purpleUserName(0).c_str(), account);
    ASSERT_NE(nullptr, client);
    ASSERT_NE(nullptr, conv);

    client->conversationShown(conv, true);
    tgl.verifyRequest(openChat(chatIds[0]));
    tgl.reply(make_object<ok>());
    tgl.verifyRequest(getMessages(chatIds[0], {messageId + 1}));
}

// TDLib tells of no votes in a chat it has closed: its polls shown are fetched again once it is open
TEST_F(PollVoteTest, FetchedWhenOpened)
{
    loginWithOneContact();
    tgl.update(make_object<updateNewMessage>(makeMessage(messageId, userIds[0], chatIds[0], false, date,
                                                         makePollContent(false, false))));
    prpl.discardEvents();
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
    PurpleTdClient     *client = getClient();
    PurpleConversation *conv   = purple_find_conversation_with_account(PURPLE_CONV_TYPE_IM,
                                                                       purpleUserName(0).c_str(), account);
    ASSERT_NE(nullptr, client);
    ASSERT_NE(nullptr, conv);

    client->conversationShown(conv, true);
    tgl.verifyRequest(openChat(chatIds[0]));
    tgl.reply(make_object<ok>());
    tgl.verifyRequest(getMessages(chatIds[0], {messageId}));
    std::vector<object_ptr<message>> messages;
    messages.push_back(makeMessage(messageId, userIds[0], chatIds[0], false, date, makePollContent(true, false)));
    tgl.reply(make_object<td::td_api::messages>(1, std::move(messages)));
    // Drawn again in Pidgin's tab only
    tgl.verifyNoRequests();
    prpl.verifyNoEvents();
}

// Our own vote, as by clicking an answer, is no news to be told of under the polls
TEST_F(PollVoteTest, OwnVoteNotTold)
{
    auto makeVoted = [](bool voted) {
        auto content = makePollContent(voted, false);
        auto &poll   = *static_cast<messagePoll &>(*content).poll_;
        for (auto &option: poll.options_)
            option->voter_count_ = option->is_chosen_ ? 1 : 0;
        poll.total_voter_count_ = voted ? 1 : 0;
        return content;
    };
    loginWithOneContact();
    auto received      = make_object<updateNewMessage>();
    received->message_ = makeMessage(messageId, userIds[0], chatIds[0], false, date, makeVoted(false));
    tgl.update(std::move(received));
    prpl.discardEvents();
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));

    tgl.update(makeUpdateMessageContent(chatIds[0], messageId, makeVoted(true)));
    tgl.verifyNoRequests();
    prpl.verifyNoEvents();
    // ...nor taking it back
    tgl.update(makeUpdateMessageContent(chatIds[0], messageId, makeVoted(false)));
    tgl.verifyNoRequests();
    prpl.verifyNoEvents();
}

// Where TDLib names only the most recent voters, our vote may push another off the list: no news, but
// our own vote
TEST_F(PollVoteTest, OwnVotePushesVoterOffList)
{
    loginWithOneContact();
    auto received      = make_object<updateNewMessage>();
    received->message_ = makeMessage(messageId, userIds[0], chatIds[0], false, date,
                                     makePublicPollContent({userIds[0], userIds[1]}, {}, 5));
    received->message_->content_ = [&]() {
        auto content = makePublicPollContent({userIds[0], userIds[1]}, {}, 5);
        auto &before = *static_cast<messagePoll &>(*content).poll_;
        before.options_[1]->is_chosen_ = false;
        before.total_voter_count_      = 5;
        return content;
    }();
    tgl.update(std::move(received));
    prpl.discardEvents();
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));

    auto voted = makePublicPollContent({selfId, userIds[0]}, {}, 6);
    auto &poll = *static_cast<messagePoll &>(*voted).poll_;
    poll.options_[0]->is_chosen_ = true;
    poll.options_[1]->is_chosen_ = false;
    poll.total_voter_count_      = 6;
    tgl.update(makeUpdateMessageContent(chatIds[0], messageId, std::move(voted)));
    prpl.verifyNoEvents();
}

// The same, with the counts seen before and after: our vote moved from coffee to tea, the list of
// tea's latest voters shorter than its votes both times, one of them pushed off by ours
TEST_F(PollVoteTest, OwnVoteMovedPushesVoterOffList)
{
    loginWithOneContact();
    auto received      = make_object<updateNewMessage>();
    received->message_ = makeMessage(messageId, userIds[0], chatIds[0], false, date,
                                     makePublicPollContent({userIds[0], userIds[1], 200, 201}, {selfId}, 5));
    // Coffee is ours, as makeShownPollObject has it
    static_cast<messagePoll &>(*received->message_->content_).poll_->total_voter_count_ = 6;
    tgl.update(std::move(received));
    prpl.discardEvents();
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));

    auto voted = makePublicPollContent({selfId, userIds[0], userIds[1], 200}, {}, 6);
    auto &poll = *static_cast<messagePoll &>(*voted).poll_;
    poll.options_[0]->is_chosen_ = true;
    poll.options_[1]->is_chosen_ = false;
    poll.total_voter_count_      = 6;
    tgl.update(makeUpdateMessageContent(chatIds[0], messageId, std::move(voted)));
    prpl.verifyNoEvents();
}

// One voter taking theirs back as another votes for the same answer leaves every count as it was, but
// is news all the same, not our own vote
TEST_F(PollVoteTest, VotersSwapped)
{
    loginWithOneContact();
    auto received      = make_object<updateNewMessage>();
    received->message_ = makeMessage(messageId, userIds[0], chatIds[0], false, date,
                                     makePublicPollContent({userIds[0]}, {selfId}));
    tgl.update(std::move(received));
    prpl.discardEvents();
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));

    tgl.update(makeUpdateMessageContent(chatIds[0], messageId, makePublicPollContent({userIds[1]}, {selfId})));
    // The one who votes is no contact, and has no name here
    std::string from = " in the poll from " + messageTime(date);
    prpl.verifyEvents(
        ConversationWriteEvent(purpleUserName(0), purpleUserName(0), " voted for \"Чай\"" + from, PURPLE_MESSAGE_NO_LOG, 0),
        ConversationWriteEvent(purpleUserName(0), purpleUserName(0),
                               userFirstNames[0] + " " + userLastNames[0] + " took back the vote for \"Чай\"" + from,
                               PURPLE_MESSAGE_NO_LOG, 0));
}

// Changed while no tab shows it: told once one does, the poll fetched again then
TEST_F(PollVoteTest, ChangedWhileClosed)
{
    loginWithOneContact();
    tgl.update(make_object<updateNewMessage>(makeMessage(messageId, userIds[0], chatIds[0], false, date,
                                                         makePollContent(false, false))));
    prpl.discardEvents();
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
    PurpleTdClient     *client = getClient();
    PurpleConversation *conv   = purple_find_conversation_with_account(PURPLE_CONV_TYPE_IM,
                                                                       purpleUserName(0).c_str(), account);
    ASSERT_NE(nullptr, client);
    ASSERT_NE(nullptr, conv);
    purple_conversation_destroy(conv);
    prpl.discardEvents();

    tgl.update(makeUpdateMessageContent(chatIds[0], messageId, makePollContent(false, true)));
    tgl.verifyNoRequests();
    prpl.verifyNoEvents();

    conv = purple_conversation_new(PURPLE_CONV_TYPE_IM, account, purpleUserName(0).c_str());
    prpl.discardEvents();
    client->conversationShown(conv, true);
    tgl.verifyRequest(openChat(chatIds[0]));
    tgl.reply(make_object<ok>());
    tgl.verifyRequest(getMessages(chatIds[0], {messageId}));
    std::vector<object_ptr<message>> messages;
    messages.push_back(makeMessage(messageId, userIds[0], chatIds[0], false, date, makePollContent(false, true)));
    tgl.reply(makeMessages(std::move(messages)));
    prpl.verifyEvents(ConversationWriteEvent(purpleUserName(0), purpleUserName(0),
                                             "The poll from " + messageTime(date) + " is closed",
                                             PURPLE_MESSAGE_NO_LOG, 0));
}

// Changed while waiting for the message it replies to: shown as it is by then
TEST_F(PollVoteTest, ChangedWhileQueued)
{
    const int64_t repliedId = messageId - 0x100000;
    loginWithOneContact();
    prpl.discardEvents();

    object_ptr<message> poll = makeMessage(messageId, userIds[0], chatIds[0], false, date,
                                           makePollContent(false, false));
    poll->reply_to_ = makeReplyTo(repliedId);
    tgl.update(make_object<updateNewMessage>(std::move(poll)));
    tgl.verifyRequest(getMessage(chatIds[0], repliedId));
    tgl.update(makeUpdateMessageContent(chatIds[0], messageId, makePollContent(true, true)));
    tgl.verifyNoRequests();
    prpl.verifyNoEvents();

    tgl.reply(makeMessage(repliedId, userIds[0], chatIds[0], false, date - 1, makeTextMessage("Hi")));
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
    prpl.verifyEvents(ServGotImEvent(connection, purpleUserName(0),
                                     "<b>&gt; " + userFirstNames[0] + " " + userLastNames[0] + " wrote:</b>\n"
                                     "&gt; Hi\n"
                                     "\xf0\x9f\x93\x8a <b>Чай чи кава?</b>\nЗранку\n"
                                     "\xe2\x97\x8b Чай \xe2\x80\x94 1 (33%)\n\xe2\x97\x8f Кава \xe2\x80\x94 2 (66%)\n"
                                     "Closed · Votes: 3 · anonymous",
                                     PURPLE_MESSAGE_RECV, date));
}

#endif
