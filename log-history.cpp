#include "log-history.h"
#include "client-utils.h"
#include "pidgin-ui.h"
#include "config.h"
#include "receiving.h"
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <glib/gstdio.h>
#include <string.h>
#include <time.h>

static const char TIME_START[] = "<span style=\"font-size: smaller\">(";
static const char TIME_END[]   = ")</span>";

// Within the parentheses: the time of day, or, for what was logged long after it was sent, the date
// and time in the locale's way, which is Pidgin's process's too
static bool parseLoggedTime(const std::string &text, time_t day, time_t &when, bool &timeOfDay)
{
    struct tm tm = {};
    const char *end = strptime(text.c_str(), "%x %X", &tm);
    if (end && !*end) {
        tm.tm_isdst = -1;
        when      = mktime(&tm);
        timeOfDay = false;
        return when != time_t(-1);
    }
    tm = {};
    end = strptime(text.c_str(), "%X", &tm);
    if (!end || *end) {
        tm  = {};
        end = strptime(text.c_str(), "%H:%M:%S", &tm);
        if (!end || *end)
            return false;
    }
    struct tm date;
    localtime_r(&day, &date);
    date.tm_hour  = tm.tm_hour;
    date.tm_min   = tm.tm_min;
    date.tm_sec   = tm.tm_sec;
    date.tm_isdst = -1;
    when      = mktime(&date);
    timeOfDay = true;
    return when != time_t(-1);
}

static time_t nextDay(time_t when)
{
    struct tm date;
    localtime_r(&when, &date);
    date.tm_mday++;
    date.tm_isdst = -1;
    return mktime(&date);
}

// Where the time of a logged line ends, if the line starts one
static size_t findTimeEnd(const std::string &line)
{
    size_t timeStart = line.find(TIME_START);
    // Past the sender's color, if any
    if ((timeStart == std::string::npos) || (timeStart > 32))
        return std::string::npos;
    return line.find(TIME_END, timeStart);
}

// The document's own lines after those it logs, as Pidgin ends it
static bool endsDocument(const std::string &line)
{
    return (line == "</p>") || (line == "</body>") || (line == "</html>");
}

// Where each logged line is, as it was written: a message of several lines, as one with a picture,
// goes on in lines of its own, with no time, until the next that has one; the document's own lines
// are before them and after them
static std::vector<std::pair<size_t, size_t>> findLoggedLines(const std::string &content)
{
    std::vector<std::pair<size_t, size_t>> logged;
    bool                                   inLine = false;
    for (size_t start = 0, end; start < content.size(); start = end + 1) {
        end = content.find('\n', start);
        if (end == std::string::npos)
            end = content.size();
        std::string line = content.substr(start, end - start);
        if (findTimeEnd(line) != std::string::npos) {
            logged.emplace_back(start, end);
            inLine = true;
        } else if (inLine && !endsDocument(line))
            logged.back().second = end;
        else
            inLine = false;
    }
    return logged;
}

static std::vector<std::string> splitLoggedLines(const std::string &content)
{
    std::vector<std::string> logged;
    for (const auto &span: findLoggedLines(content))
        logged.push_back(content.substr(span.first, span.second - span.first));
    return logged;
}

static const char LOGGED_ROUTE_START[] = "<!--tdlib-route ";
static const char LOGGED_ROUTE_END[]   = "-->";

// The log's alone: Pidgin's tab shows the text of comments
static void removeLoggedRoutes(std::string &html)
{
    for (size_t start = 0; (start = html.find(LOGGED_ROUTE_START, start)) != std::string::npos; ) {
        size_t end = html.find(LOGGED_ROUTE_END, start);
        if (end == std::string::npos)
            break;
        html.erase(start, end + sizeof(LOGGED_ROUTE_END) - 1 - start);
    }
}

std::vector<LoggedLine> parseLoggedLines(const std::string &content, time_t logStart)
{
    std::vector<LoggedLine> lines;
    time_t day    = logStart;
    time_t latest = logStart;
    for (std::string &html: splitLoggedLines(content)) {
        size_t timeEnd   = findTimeEnd(html);
        size_t timeStart = html.find(TIME_START);
        if ((html.size() >= 4) && (html.compare(html.size() - 4, 4, "<br>") == 0))
            html.erase(html.size() - 4);

        LoggedLine line;
        // At the line's end, past what is parsed by place below
        time_t sentAt = 0;
        takeLogMarker(html, &line.messageId, &sentAt, &line.edited);
        timeStart += sizeof(TIME_START) - 1;
        bool timeOfDay;
        if (!parseLoggedTime(html.substr(timeStart, timeEnd - timeStart), day, line.when, timeOfDay)) {
            purple_debug_warning(config::pluginId, "Logged line without a time: %s\n", html.c_str());
            continue;
        }
        // A message of ours logged as it was sent, which may be well after it was written, says when
        // that was; that time of day is no later one than those before it
        if (sentAt)
            line.when = sentAt;
        // Times of day go on past midnight
        else if (timeOfDay) {
            for (unsigned days = 0; (line.when + 60 < latest) && (days < 2); days++) {
                day       = nextDay(day);
                line.when = nextDay(line.when);
            }
            latest = std::max(latest, line.when);
        }

        // Someone's: "(time)</span> <b>name:</b></span> text"; a notice: "(time)</span><b> text</b>"
        size_t afterTime = timeEnd + sizeof(TIME_END) - 1;
        if (html.compare(afterTime, 4, " <b>") == 0) {
            size_t headerEnd = html.find("</b></span> ", afterTime);
            if (headerEnd != std::string::npos) {
                line.message   = true;
                line.bodyStart = headerEnd + strlen("</b></span> ");
            }
        }
        unmarkLogOnly(html);
        // Before a picture left to TDLib's cache is looked for, which may be gone from there
        line.wiped = line.message && line.messageId.valid() &&
                     (html.find_first_not_of(" \n", line.bodyStart) == std::string::npos);
        removeLoggedRoutes(html);
        // Nothing left of a notice, as wiped with the message it was of
        static const char NOTICE_START[] = "<b> ";
        if ((html.compare(afterTime, sizeof(NOTICE_START) - 1, NOTICE_START) == 0) &&
            (html.find_first_not_of(" \n", afterTime + sizeof(NOTICE_START) - 1) == html.rfind("</b>")))
            continue;
        takeEditMarkers(html, &line.edit);
        line.html = std::move(html);
        lines.push_back(std::move(line));
    }
    // Pidgin ends the document only as it closes the log; one still written to has no end yet
    if (!lines.empty() && (content.find("</body>") != std::string::npos))
        lines.back().closing = true;
    return lines;
}

// "<img src='name'": the file beside the log, put in the image store, by its id
static void loadLoggedImages(LoggedLine &line, const std::string &directory)
{
    static const char IMG_SRC[] = "<img src=";
    for (size_t start = 0; (start = line.html.find(IMG_SRC, start)) != std::string::npos; ) {
        size_t nameStart = start + sizeof(IMG_SRC) - 1;
        char   quote     = (nameStart < line.html.size()) ? line.html[nameStart] : '\0';
        size_t nameEnd   = ((quote == '\'') || (quote == '"')) ? line.html.find(quote, nameStart + 1) : std::string::npos;
        if (nameEnd == std::string::npos)
            break;
        std::string name = line.html.substr(nameStart + 1, nameEnd - nameStart - 1);
        gchar      *path = (name.find('/') == std::string::npos) ? g_build_filename(directory.c_str(), name.c_str(), nullptr)
                                                                   : nullptr;
        gchar      *data = nullptr;
        gsize       size = 0;
        std::string replacement;
        if (path && g_file_get_contents(path, &data, &size, nullptr)) {
            // The store takes the data
            int id = purple_imgstore_add_with_id(data, size, name.c_str());
            line.imageIds.push_back(id);
            replacement = "<img id=\"" + std::to_string(id) + "\"";
        } else
            replacement = "<img";
        g_free(path);
        line.html.replace(start, nameEnd + 1 - start, replacement);
        // What follows has moved
        for (size_t *offset: {&line.edit.start, &line.edit.end})
            if ((*offset != std::string::npos) && (*offset > start))
                *offset = *offset + replacement.size() - (nameEnd + 1 - start);
        start += replacement.size();
    }
}

// All of it blanks, but the markers of what the log is, and the line breaks; the pictures' names
static void blankRange(std::string &content, size_t start, size_t end, std::vector<std::string> &pictures)
{
    static const char IMG_SRC[] = "<img src=";
    for (size_t at = start; (at = content.find(IMG_SRC, at)) < end; at++) {
        size_t nameStart = at + sizeof(IMG_SRC) - 1;
        char   quote     = (nameStart < end) ? content[nameStart] : '\0';
        size_t nameEnd   = ((quote == '\'') || (quote == '"')) ? content.find(quote, nameStart + 1) : std::string::npos;
        if (nameEnd < end)
            pictures.push_back(content.substr(nameStart + 1, nameEnd - nameStart - 1));
    }
    for (size_t i = start; i < end; ) {
        if (isLogStructure(content, i)) {
            size_t close = content.find("-->", i);
            if ((close != std::string::npos) && (close + 3 <= end)) {
                i = close + 3;
                continue;
            }
        }
        if (content[i] != '\n')
            content[i] = ' ';
        i++;
    }
}

// The live location's points logged in the line; whether there were any
static bool blankLoggedRoute(std::string &line, MessageId messageId)
{
    std::string start = LOGGED_ROUTE_START + std::to_string(messageId.value()) + " ";
    bool        found = false;
    for (size_t at = 0; (at = line.find(start, at)) != std::string::npos; found = true) {
        size_t end = line.find(LOGGED_ROUTE_END, at);
        if (end == std::string::npos)
            break;
        end += sizeof(LOGGED_ROUTE_END) - 1;
        std::fill(line.begin() + at, line.begin() + end, ' ');
        at = end;
    }
    return found;
}

// Where a colon of a notice's words is, not one within a tag, nor in brackets, as after "sender" where
// a language names them so
static size_t findColon(const std::string &line, size_t from)
{
    unsigned brackets = 0;
    for (size_t at = from; at < line.size(); at++) {
        if ((line[at] == ':') && !brackets)
            return at;
        if (line[at] == '(')
            brackets++;
        else if ((line[at] == ')') && brackets)
            brackets--;
        if (line[at] == '<') {
            at = line.find('>', at);
            if (at == std::string::npos)
                break;
        }
    }
    return std::string::npos;
}

// What of a logged line is the message's; whether anything was
static bool blankLoggedLine(std::string &line, MessageId messageId, const std::string &href,
                            std::vector<std::string> &pictures)
{
    static const char HEADER_END[]   = "</b></span> ";
    static const char NOTICE_START[] = "<b> ", NOTICE_END[] = "</b>";
    bool   route   = blankLoggedRoute(line, messageId);
    size_t marker  = findLogMarker(line, messageId);
    size_t timeEnd = line.find(TIME_END);
    if (timeEnd == std::string::npos)
        return route;
    if (marker != std::string::npos) {
        // The message: all after its sender's name
        size_t body = line.find(HEADER_END, timeEnd);
        if (body >= marker)
            return route;
        blankRange(line, body + sizeof(HEADER_END) - 1, marker, pictures);
        return true;
    }
    // A notice: "(time)</span><b> text</b>", not someone's message quoting it
    size_t notice = timeEnd + sizeof(TIME_END) - 1;
    if (line.compare(notice, sizeof(NOTICE_START) - 1, NOTICE_START) != 0)
        return route;
    size_t link  = line.find(href, notice);
    size_t close = line.rfind(NOTICE_END);
    if (link == std::string::npos) {
        // A line of the log alone, with a live location's place and points
        if (route && (close != std::string::npos) && (close > notice))
            blankRange(line, notice + sizeof(NOTICE_START) - 1, close, pictures);
        return route;
    }
    // A notice of it: an edit's, the new version it gives, after a colon, which goes too, not to be
    // left introducing nothing, with all that follows. Some languages have words between the link,
    // its time with colons of its own, and the colon.
    size_t colon = findColon(line, line.find("</a>", link));
    size_t start = colon, end = close;
    bool   given = (colon != std::string::npos) && (close != std::string::npos) && (colon < close);
    if (!given && !findEditVersion(line, link, start, end))
        return route;
    blankRange(line, start, end, pictures);
    return true;
}

bool blankLoggedMessage(std::string &content, MessageId messageId, const std::string &linkAddress,
                        std::vector<std::string> &pictures)
{
    std::string href    = "href=\"" + linkAddress + "\"";
    bool        blanked = false;
    for (const auto &span: findLoggedLines(content)) {
        std::string line = content.substr(span.first, span.second - span.first);
        if (blankLoggedLine(line, messageId, href, pictures)) {
            content.replace(span.first, line.size(), line);
            blanked = true;
        }
    }
    return blanked;
}

bool findLoggedSenders(const std::string &content, time_t logStart, std::set<int64_t> &ids,
                       std::map<int64_t, bool> &senders, time_t &earliest, const std::string &ownName)
{
    // libpurple's own, of a message sent; in a group, ours are logged as received, but for an account
    // named there as Pidgin names it
    static const char SENT_START[] = "<span style=\"color: #16569E\">";
    gchar            *escaped      = g_markup_escape_text(ownName.c_str(), -1);
    const std::string ownStart     = std::string(TIME_END) + " <b>" + escaped + ":</b></span> ";
    g_free(escaped);
    int64_t           latest = 0;
    std::set<int64_t> found;
    for (const auto &span: findLoggedLines(content)) {
        std::string line = content.substr(span.first, span.second - span.first);
        MessageId   id;
        time_t      sentAt = 0;
        bool        edited = false;
        bool        own    = false;
        if (!takeLogMarker(line, &id, &sentAt, &edited, &own))
            continue;
        // One logged late, once its picture came, or again, as edited, may be in a log begun after logs
        // of later messages
        bool late = sentAt && (sentAt < logStart);
        if (!late && !edited)
            latest = std::max(latest, id.value());
        if (ids.count(id.value())) {
            own = own || (line.compare(0, sizeof(SENT_START) - 1, SENT_START) == 0) ||
                  (!ownName.empty() && (line.compare(findTimeEnd(line), ownStart.size(), ownStart) == 0));
            senders.emplace(id.value(), own);
            time_t since = late ? sentAt : logStart;
            earliest = earliest ? std::min(earliest, since) : since;
            if (!edited)
                found.insert(id.value());
        }
    }
    for (int64_t id: found)
        ids.erase(id);
    // One with no ids tells nothing: messages have none where another front-end logged them, as Finch,
    // to the same folder
    return !ids.empty() && (!latest || (*ids.begin() < latest));
}

std::map<int64_t, bool> findLoggedSenders(PurpleAccount *account, PurpleConversationType type, const char *name,
                                          std::set<int64_t> ids, time_t &earliest, const std::string &ownName)
{
    // October 28, 2026: no log last written before then says which message is which
    const time_t            IDS_LOGGED_SINCE = 1793145600;
    std::map<int64_t, bool> senders;
    GList *logs = purple_log_get_logs((type == PURPLE_CONV_TYPE_CHAT) ? PURPLE_LOG_CHAT : PURPLE_LOG_IM, name, account);
    bool   older = true;
    for (GList *item = logs; item && older; item = item->next) {
        PurpleLog                 *log  = static_cast<PurpleLog *>(item->data);
        PurpleLogCommonLoggerData *data = static_cast<PurpleLogCommonLoggerData *>(log->logger_data);
        gchar                     *text = nullptr;
        GStatBuf                   file;
        if ((log->time < IDS_LOGGED_SINCE) &&
            (!data || !data->path || g_stat(data->path, &file) || (file.st_mtime < IDS_LOGGED_SINCE)))
            break;
        if (log->logger && log->logger->id && !strcmp(log->logger->id, "html") && data && data->path) {
            if (g_file_get_contents(data->path, &text, nullptr, nullptr))
                older = findLoggedSenders(text, log->time, ids, senders, earliest, ownName);
            else
                purple_debug_warning(config::pluginId, "Cannot look for deleted messages in a log of %s\n", name);
        }
        g_free(text);
    }
    for (GList *item = logs; item; item = item->next)
        purple_log_free(static_cast<PurpleLog *>(item->data));
    g_list_free(logs);
    return senders;
}

// A picture of the log's folder, unless another log there still shows it, or may, as it cannot be
// read; false if it is there still, though none shows it
static bool deleteLoggedPicture(const char *directory, const std::string &name)
{
    if (name.empty() || (name.find('/') != std::string::npos))
        return true;
    GDir *dir = g_dir_open(directory, 0, nullptr);
    std::string src = "src='" + name + "'";
    bool        used = !dir;
    for (const char *entry; !used && dir && (entry = g_dir_read_name(dir)); ) {
        if (!g_str_has_suffix(entry, ".html"))
            continue;
        gchar *path = g_build_filename(directory, entry, nullptr);
        gchar *text = nullptr;
        used = !g_file_get_contents(path, &text, nullptr, nullptr) || strstr(text, src.c_str()) ||
               strstr(text, ("src=\"" + name + "\"").c_str());
        g_free(text);
        g_free(path);
    }
    if (dir)
        g_dir_close(dir);
    if (used)
        return true;
    gchar *path    = g_build_filename(directory, name.c_str(), nullptr);
    bool   deleted = (g_unlink(path) == 0) || (errno == ENOENT);
    g_free(path);
    return deleted;
}

LogWipe wipeLoggedMessage(PurpleAccount *account, PurpleConversationType type, const char *name, time_t since,
                          MessageId messageId, const std::string &linkAddress)
{
    PurpleLogType logType = (type == PURPLE_CONV_TYPE_CHAT) ? PURPLE_LOG_CHAT : PURPLE_LOG_IM;
    GList        *logs    = purple_log_get_logs(logType, name, account);
    unsigned      wiped   = 0, failed = 0;
    for (GList *item = logs; item; item = item->next) {
        PurpleLog                 *log  = static_cast<PurpleLog *>(item->data);
        PurpleLogCommonLoggerData *data = static_cast<PurpleLogCommonLoggerData *>(log->logger_data);
        if (log->logger && log->logger->id && !strcmp(log->logger->id, "html") && data && data->path) {
            gchar *text = nullptr;
            gsize  size = 0;
            if (!g_file_get_contents(data->path, &text, &size, nullptr))
                failed++;
            else {
                std::string              content(text, size);
                std::vector<std::string> pictures;
                // In place, every byte where it was: Pidgin may be writing at the end meanwhile
                if (blankLoggedMessage(content, messageId, linkAddress, pictures)) {
                    FILE *file    = g_fopen(data->path, "r+b");
                    bool  written = file && (fwrite(content.data(), 1, content.size(), file) == content.size());
                    if (file && (fclose(file) != 0))
                        written = false;
                    gchar *directory = g_path_get_dirname(data->path);
                    // Shown there still, if it could not be written
                    for (const std::string &picture: pictures)
                        written = written && deleteLoggedPicture(directory, picture);
                    if (written)
                        wiped++;
                    else
                        failed++;
                    g_free(directory);
                }
            }
            g_free(text);
        }
        // Newest first: the one begun before then may go on past it
        if (log->time < since)
            break;
    }
    for (GList *item = logs; item; item = item->next)
        purple_log_free(static_cast<PurpleLog *>(item->data));
    g_list_free(logs);
    if (failed)
        purple_debug_warning(config::pluginId, "Message %" G_GINT64_FORMAT " could not be wiped from %u logs of %s\n",
                             messageId.value(), failed, name);
    purple_debug_misc(config::pluginId, "Message %" G_GINT64_FORMAT " wiped from %u logs of %s\n",
                      messageId.value(), wiped, name);
    return failed ? LogWipe::Failed : wiped ? LogWipe::Wiped : LogWipe::NotLogged;
}

// "<!--tdlib-img N file:///...-->": a picture left to TDLib's cache, read from there while it is
// still there, else left out. One still in the image store, as an animated sticker converted in
// this session, is taken from there: the sticker's own file is no picture to show.
static void loadHiddenImages(LoggedLine &line)
{
    size_t      start, end;
    std::string path;
    for (size_t from = 0; findHiddenImage(line.html, from, start, end, path); ) {
        gchar      *data = nullptr;
        gsize       size = 0;
        std::string replacement;
        int         kept = path.empty() ? 0 : findImageFile(path);
        int         map  = (!kept && isTelegramMap(path)) ? makePinnedMap(path) : 0;
        if (map) {
            rememberImageFile(map, path);
            line.imageIds.push_back(map);
            replacement = "<img id=\"" + std::to_string(map) + "\">";
        } else if (kept) {
            purple_imgstore_ref_by_id(kept);
            line.imageIds.push_back(kept);
            replacement = "<img id=\"" + std::to_string(kept) + "\">";
        } else if (!path.empty() && !isStickerAnimated(path) &&
                   g_file_get_contents(path.c_str(), &data, &size, nullptr)) {
            gchar *name = g_path_get_basename(path.c_str());
            // The store takes the data
            int    id   = purple_imgstore_add_with_id(data, size, name);
            g_free(name);
            line.imageIds.push_back(id);
            replacement = "<img id=\"" + std::to_string(id) + "\">";
        }
        line.html.replace(start, end - start, replacement);
        for (size_t *offset: {&line.edit.start, &line.edit.end})
            if ((*offset != std::string::npos) && (*offset > start))
                *offset = *offset + replacement.size() - (end - start);
        from = start + replacement.size();
    }
}

std::string makeLoggedRoute(MessageId messageId, const std::vector<RoutePoint> &points)
{
    if (points.empty())
        return std::string();
    std::string comment = LOGGED_ROUTE_START + std::to_string(messageId.value());
    for (const RoutePoint &point: points)
        comment += " " + point.latitude + "," + point.longitude + "," + std::to_string(int64_t(point.when));
    return comment + LOGGED_ROUTE_END;
}

void parseLoggedRoute(const std::string &content, MessageId messageId, std::vector<RoutePoint> &points)
{
    std::string start = LOGGED_ROUTE_START + std::to_string(messageId.value()) + " ";
    for (size_t at = content.find(start); at != std::string::npos; at = content.find(start, at + 1)) {
        size_t end = content.find(LOGGED_ROUTE_END, at);
        if (end == std::string::npos)
            break;
        gchar **fields = g_strsplit(content.substr(at + start.size(), end - at - start.size()).c_str(), " ", -1);
        for (gchar **field = fields; *field; field++) {
            gchar **parts = g_strsplit(*field, ",", 3);
            if (parts[0] && parts[1] && parts[2] && *parts[0] && *parts[1])
                points.push_back({parts[0], parts[1], time_t(g_ascii_strtoll(parts[2], nullptr, 10))});
            g_strfreev(parts);
        }
        g_strfreev(fields);
    }
}

// The logs that may have lines from since on, newest first: those begun since then, and the one
// before, which may go on past it. Only logs in HTML.
static std::vector<PurpleLog *> getLogsSince(GList *logs, time_t since)
{
    std::vector<PurpleLog *> used;
    for (GList *item = logs; item; item = item->next) {
        PurpleLog *log = static_cast<PurpleLog *>(item->data);
        if (log->logger && log->logger->id && !strcmp(log->logger->id, "html"))
            used.push_back(log);
        if (log->time < since)
            break;
    }
    return used;
}

std::vector<RoutePoint> readLoggedRoute(PurpleAccount *account, PurpleConversationType type, const char *name,
                                        MessageId messageId, time_t since)
{
    std::vector<RoutePoint> points;
    GList *logs = purple_log_get_logs((type == PURPLE_CONV_TYPE_CHAT) ? PURPLE_LOG_CHAT : PURPLE_LOG_IM, name,
                                      account);
    std::vector<PurpleLog *> used = getLogsSince(logs, since);
    for (auto it = used.rbegin(); it != used.rend(); ++it) {
        PurpleLogReadFlags flags;
        char              *text = purple_log_read(*it, &flags);
        if (text)
            parseLoggedRoute(text, messageId, points);
        g_free(text);
    }
    for (GList *item = logs; item; item = item->next)
        purple_log_free(static_cast<PurpleLog *>(item->data));
    g_list_free(logs);
    purple_debug_misc(config::pluginId, "%zu logged points of live location %" G_GINT64_FORMAT "\n", points.size(),
                      messageId.value());
    return points;
}

bool hasLog(PurpleAccount *account, PurpleConversationType type, const char *name)
{
    return purple_log_get_total_size((type == PURPLE_CONV_TYPE_CHAT) ? PURPLE_LOG_CHAT : PURPLE_LOG_IM, name,
                                     account) > 0;
}

void loadLoggedPictures(LoggedLine &line)
{
    if (!line.directory.empty())
        loadLoggedImages(line, line.directory);
    loadHiddenImages(line);
}

std::vector<LoggedLine> readLoggedLines(PurpleAccount *account, PurpleConversationType type, const char *name,
                                        time_t since)
{
    std::vector<LoggedLine> lines;
    PurpleLogType logType = (type == PURPLE_CONV_TYPE_CHAT) ? PURPLE_LOG_CHAT : PURPLE_LOG_IM;
    GList *logs = purple_log_get_logs(logType, name, account);
    std::vector<PurpleLog *> used = getLogsSince(logs, since);
    for (auto it = used.rbegin(); it != used.rend(); ++it) {
        PurpleLog                 *log   = *it;
        PurpleLogReadFlags         flags;
        char                      *text  = purple_log_read(log, &flags);
        PurpleLogCommonLoggerData *data  = static_cast<PurpleLogCommonLoggerData *>(log->logger_data);
        gchar                     *directory = (data && data->path) ? g_path_get_dirname(data->path) : nullptr;
        for (LoggedLine &line: parseLoggedLines(text ? text : "", log->time))
            if (line.when >= since) {
                if (directory)
                    line.directory = directory;
                lines.push_back(std::move(line));
            }
        g_free(directory);
        g_free(text);
    }
    for (GList *item = logs; item; item = item->next)
        purple_log_free(static_cast<PurpleLog *>(item->data));
    g_list_free(logs);
    purple_debug_misc(config::pluginId, "%zu logged lines of %s since %" G_GINT64_FORMAT "\n", lines.size(), name,
                      int64_t(since));
    return lines;
}
