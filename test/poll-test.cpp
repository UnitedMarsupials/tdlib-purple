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
