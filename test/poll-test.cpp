#include "buildopt.h"
#include "fixture.h"
#include "libpurple-mock.h"
#include "td-client.h"

#if TDLIB_API_POLL_MEDIA

class PollTest: public CommTest {
protected:
    const int64_t messageId = 1;
    const int32_t date      = 10001;

    PurpleTdClient *getClient() { return PurpleTdClient::findConnected(("+" + selfPhoneNumber).c_str()); }
};

static object_ptr<poll> makePoll(bool chosen, bool closed)
{
    auto result = make_object<poll>();
    result->id_       = 77;
    result->question_ = make_object<formattedText>("Чай чи кава?", std::vector<object_ptr<textEntity>>());
    int index = 0;
    for (const char *text: {"Чай", "Кава"}) {
        auto option   = make_object<pollOption>();
        option->id_   = std::to_string(index);
        option->text_ = make_object<formattedText>(text, std::vector<object_ptr<textEntity>>());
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
    content->poll_        = makePoll(chosen, closed);
    content->description_ = make_object<formattedText>("Зранку", std::vector<object_ptr<textEntity>>());
    return content;
}

TEST_F(PollTest, Receive)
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
    tgl.update(make_object<updateMessageContent>(chatIds[0], messageId, makePollContent(false, true)));
    tgl.verifyNoRequests();
    prpl.verifyEvents(ConversationWriteEvent(purpleUserName(0), purpleUserName(0), "The poll from " + messageTime(date) + " is closed",
                                             PURPLE_MESSAGE_NO_LOG, 0));

    // Its votes as they come: nothing to show them in but Pidgin's tab
    tgl.update(make_object<updatePoll>(makePoll(true, false)));
    tgl.verifyNoRequests();
    prpl.verifyNoEvents();

    // An answer added to it, and one removed from a poll not shown
    tgl.update(make_object<updateNewMessage>(makeMessage(
        messageId + 2, userIds[0], chatIds[0], false, date + 2,
        make_object<messagePollOptionAdded>(messageId, "2", make_object<formattedText>("Какао", std::vector<object_ptr<textEntity>>())))));
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId + 2}, nullptr, true));
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), purpleUserName(0),
        userFirstNames[0] + " " + userLastNames[0] + " added the answer \"Какао\" to the poll from " + messageTime(date),
        PURPLE_MESSAGE_SYSTEM, date + 2));
    tgl.update(make_object<updateNewMessage>(makeMessage(
        messageId + 3, userIds[0], chatIds[0], false, date + 3,
        make_object<messagePollOptionDeleted>(messageId + 100, "2", make_object<formattedText>("Какао", std::vector<object_ptr<textEntity>>())))));
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId + 3}, nullptr, true));
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), purpleUserName(0),
        userFirstNames[0] + " " + userLastNames[0] + " removed the answer \"Какао\" from a poll",
        PURPLE_MESSAGE_SYSTEM, date + 3));
}

TEST_F(PollTest, Actions)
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

    client->pollAction(conv, id, PollAction::Vote, {0, 1}, "");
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
    tgl.reply(make_object<error>(400, "POLL_OPTION_INVALID <1>"));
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

// A poll whose voters are named, each answer's given as many as voted for it
static object_ptr<MessageContent> makePublicPollContent(const std::vector<int64_t> &tea,
                                                        const std::vector<int64_t> &coffee, int32_t teaVotes = -1)
{
    auto content = make_object<messagePoll>();
    content->poll_ = makePoll(true, false);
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
TEST_F(PollTest, VoteNotices)
{
    loginWithOneContact();
    tgl.update(make_object<updateNewMessage>(makeMessage(messageId, userIds[0], chatIds[0], false, date,
                                                         makePublicPollContent({}, {selfId}))));
    prpl.discardEvents();
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
    std::string        from  = " in the poll from " + messageTime(date);
    std::string        name  = userFirstNames[0] + " " + userLastNames[0];
    PurpleMessageFlags flags = PURPLE_MESSAGE_NO_LOG;

    tgl.update(make_object<updateMessageContent>(chatIds[0], messageId, makePublicPollContent({userIds[0]}, {selfId})));
    prpl.verifyEvents(ConversationWriteEvent(purpleUserName(0), purpleUserName(0), name + " voted for \"Чай\"" + from, flags, 0));
    tgl.update(make_object<updateMessageContent>(chatIds[0], messageId,
                                                 makePublicPollContent({}, {selfId, userIds[0]})));
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), purpleUserName(0), name + " changed the vote" + from + ": for \"Кава\", not \"Чай\"", flags, 0));
    tgl.update(make_object<updateMessageContent>(chatIds[0], messageId, makePublicPollContent({}, {selfId})));
    prpl.verifyEvents(ConversationWriteEvent(purpleUserName(0), purpleUserName(0), name + " took back the vote for \"Кава\"" + from,
                                             flags, 0));
    // More voted than TDLib names
    tgl.update(make_object<updateMessageContent>(chatIds[0], messageId, makePublicPollContent({}, {selfId}, 3)));
    prpl.verifyEvents(ConversationWriteEvent(purpleUserName(0), purpleUserName(0), "Votes" + from + ": \"Чай\": 0 → 3", flags, 0));
    tgl.verifyNoRequests();
}

// TDLib tells of no votes in a chat it has closed: its polls shown are fetched again once it is open
TEST_F(PollTest, FetchedWhenOpened)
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

// Changed while waiting for the message it replies to: shown as it is by then
TEST_F(PollTest, ChangedWhileQueued)
{
    const int64_t repliedId = messageId - 0x100000;
    loginWithOneContact();
    prpl.discardEvents();

    object_ptr<message> poll = makeMessage(messageId, userIds[0], chatIds[0], false, date,
                                           makePollContent(false, false));
    poll->reply_to_ = makeReplyTo(repliedId);
    tgl.update(make_object<updateNewMessage>(std::move(poll)));
    tgl.verifyRequest(getMessage(chatIds[0], repliedId));
    tgl.update(make_object<updateMessageContent>(chatIds[0], messageId, makePollContent(true, true)));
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
