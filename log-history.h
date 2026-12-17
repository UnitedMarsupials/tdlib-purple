#ifndef _LOG_HISTORY_H
#define _LOG_HISTORY_H

#include "identifiers.h"
#include <purple.h>
#include <string>
#include <vector>

// A line of a conversation's log, as Pidgin's HTML logger writes them
// What an edit's notice in the log says of the message's new version: where in the notice it is,
// if it gives it, and whether it is only the caption; or that the message follows, logged again
struct EditMarking {
    size_t start   = std::string::npos;
    size_t end     = std::string::npos;
    bool   caption = false;
    bool   follows = false;
};

struct LoggedLine {
    time_t           when = 0;
    std::string      html;            // as logged, the time and sender included, the line break not
    bool             message = false; // someone's message, rather than a notice
    MessageId        messageId;       // which message it is, if the log says
    bool             edited = false;  // a message logged as edited already, its earlier versions not logged
    size_t           bodyStart = 0;   // where the message's own text starts in html, past its header
    std::vector<int> imageIds;        // pictures of the image store it shows, to unreference once shown
    bool             closing = false; // the last of a log Pidgin has closed, as the account signed off
    EditMarking      edit;            // an edit's notice, as the log marks it
};

// The lines of a log in Pidgin's HTML, its session begun at logStart: times of day go on from that
// day, into the next ones as they go back past midnight. Markers of the plugin's own are taken out,
// the log-only kind leaving what they enclose.
std::vector<LoggedLine> parseLoggedLines(const std::string &content, time_t logStart);

// The lines of the conversation's logs from since on, oldest first; pictures, which the log keeps
// beside it as files, go into the image store. Only of logs in HTML.
std::vector<LoggedLine> readLoggedLines(PurpleAccount *account, PurpleConversationType type, const char *name,
                                        time_t since);
// Whether the conversation has been logged at all
bool hasLog(PurpleAccount *account, PurpleConversationType type, const char *name);

// Overwrites a message with blanks in a log's text, as written: its own text, and the new versions
// its edits' notices give, all but the markers, which are comments, and the line breaks, so that
// nothing moves. The names of the pictures it showed are added. False if it was not there.
bool blankLoggedMessage(std::string &content, MessageId messageId, const std::string &linkAddress,
                        std::vector<std::string> &pictures);
// ...in the conversation's HTML logs begun since then, and the one before, in place; its pictures
// deleted, unless another of its logs shows them. How many logs were changed.
unsigned wipeLoggedMessage(PurpleAccount *account, PurpleConversationType type, const char *name, time_t since,
                           MessageId messageId, const std::string &linkAddress);

#endif
