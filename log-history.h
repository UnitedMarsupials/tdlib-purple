#ifndef _LOG_HISTORY_H
#define _LOG_HISTORY_H

#include "identifiers.h"
#include "live-route.h"
#include <purple.h>
#include <map>
#include <set>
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
    std::string      directory;       // of its log, where the pictures the log keeps are
    std::vector<int> imageIds;        // pictures of the image store it shows, once loaded, to unreference then
    bool             wiped = false;   // a message overwritten with blanks, as it was deleted
    bool             closing = false; // the last of a log Pidgin has closed, as the account signed off
    EditMarking      edit;            // an edit's notice, as the log marks it
};

// The lines of a log in Pidgin's HTML, its session begun at logStart: times of day go on from that
// day, into the next ones as they go back past midnight. Markers of the plugin's own are taken out,
// the log-only kind leaving what they enclose.
std::vector<LoggedLine> parseLoggedLines(const std::string &content, time_t logStart);

// The lines of the conversation's logs from since on, oldest first, their pictures not loaded. Only
// of logs in HTML.
std::vector<LoggedLine> readLoggedLines(PurpleAccount *account, PurpleConversationType type, const char *name,
                                        time_t since);
// Puts the line's pictures into the image store: those the log keeps beside it as files, and those left
// to TDLib's cache. Only for a line to be shown: a channel's log may have hundreds, slow to read.
void loadLoggedPictures(LoggedLine &line);
// Whether the conversation has been logged at all
bool hasLog(PurpleAccount *account, PurpleConversationType type, const char *name);

// Overwrites a message with blanks in a log's text, as written: its own text, and the new versions
// its edits' notices give, all but the markers of what the log is, and the line breaks, so that
// nothing moves. The names of the pictures it showed are added. False if it was not there.
bool blankLoggedMessage(std::string &content, MessageId messageId, const std::string &linkAddress,
                        std::vector<std::string> &pictures);
enum class LogWipe { NotLogged, Wiped, Failed };
// ...in the conversation's HTML logs begun since then, and the one before, in place; its pictures
// deleted, unless another of its logs shows them. Failed if any of it may be left there.
LogWipe wipeLoggedMessage(PurpleAccount *account, PurpleConversationType type, const char *name, time_t since,
                          MessageId messageId, const std::string &linkAddress);
// Whose messages the ids are of, as the text of a log begun at logStart tells by their markers, by the
// colour of their senders, or, for ours in a group, logged before the markers said so, by our name, if
// given: added to senders, true for ours, and earliest is no later than any of them. Those found are
// taken out of ids, but for ones logged as edited, as an older log may have them as they were. False
// if no older log can have the rest, as their ids only grow.
bool findLoggedSenders(const std::string &content, time_t logStart, std::set<int64_t> &ids,
                       std::map<int64_t, bool> &senders, time_t &earliest, const std::string &ownName = std::string());
// ...in the conversation's HTML logs, as far back as any of them may be
std::map<int64_t, bool> findLoggedSenders(PurpleAccount *account, PurpleConversationType type, const char *name,
                                          std::set<int64_t> ids, time_t &earliest, const std::string &ownName);
// A live location's points, of its message, for the log alone: "<!--tdlib-route 15 lat,lon,time ...-->"
std::string makeLoggedRoute(MessageId messageId, const std::vector<RoutePoint> &points);
// Those a log's text has of the message, in the order they were logged, after what points has
void parseLoggedRoute(const std::string &content, MessageId messageId, std::vector<RoutePoint> &points);
// The live location's way, as the conversation's logs have it from since on; only logs in HTML
std::vector<RoutePoint> readLoggedRoute(PurpleAccount *account, PurpleConversationType type, const char *name,
                                        MessageId messageId, time_t since);

#endif
