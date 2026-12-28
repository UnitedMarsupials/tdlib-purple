#ifndef _PIDGIN_POLL_H
#define _PIDGIN_POLL_H

#include "identifiers.h"
#include <purple.h>
#include <string>
#include <vector>

// In Pidgin, a poll's answers under its message in the tab, as GTK widgets: a radio button or a
// check box each, its votes as a bar once they may be seen, and what may be done with the poll
// under them. A radio button votes at once, as in Telegram's apps; check boxes are voted by a
// button. Not logged, nor shown elsewhere: the message's own text is for that. GTK's functions are
// looked up at run time; without them, nothing is shown. Of no protocol, for a library both this
// plugin and purple-gowhatsapp may share.

struct ShownPollOption {
    int         index = 0;      // as the protocol counts its answers, to vote for it by
    std::string id;             // as the protocol knows it, to remove it by
    std::string text;           // plain
    int         votes = -1;     // not shown if negative, as before voting
    int         percent = 0;
    bool        chosen = false;
    bool        correct = false; // a quiz's, once it is known
    bool        canDelete = false;
};

struct ShownPoll {
    std::vector<ShownPollOption> options; // in the order to show them in
    bool                         multipleAnswers = false;
    bool                         canVote         = false; // not voted yet, or may change the vote
    bool                         canRetract      = false;
    bool                         canStop         = false;
    bool                         canAddOption    = false;
    std::string                  status;                  // plain text under it, as how many voted
};

enum class PollAction {
    Vote,         // for the answers of those indices, all at once
    Retract,
    Stop,
    AddOption,    // of that text
    DeleteOption, // of that id
};

// False if it cannot be passed on to Telegram, as with the account disconnected
using PollActionHandler = bool (*)(PurpleConversation *conv, MessageId messageId, PollAction action,
                                   const std::vector<int> &indices, const std::string &text);

void pidginPollLoad();
void setPollActionHandler(PollActionHandler handler);
// Whether polls' answers can be shown as widgets in Pidgin's tabs
bool canShowPolls();
// False if it cannot be shown: no GTK, or the message not in the tab
bool showPoll(PurpleConversation *conv, MessageId messageId, const ShownPoll &shown);
// Its message deleted, but kept in the tab: its answers can be read still, and not voted for
void disablePoll(PurpleConversation *conv, MessageId messageId);
// The polls in the tab that are not of deleted messages. They outlive the account's connection.
std::vector<MessageId> getPollsInTab(PurpleConversation *conv);
// A poll of ours sent, and known by its new id from then on: the tab's widgets for it, and what was
// ticked or typed in them, with it
void renamePollWidgets(PurpleConversation *conv, MessageId oldId, MessageId newId);

#endif
