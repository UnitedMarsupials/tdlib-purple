#include "log-history.h"
#include "client-utils.h"
#include "config.h"
#include "receiving.h"
#include <algorithm>
#include <glib/gstdio.h>
#include <fcntl.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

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

static const char LOGGED_ROUTE_START[] = "<!--tdlib-route ";
static const char LOGGED_ROUTE_END[]   = "-->";

// The live location's points logged there; whether there were any
static bool blankLoggedRoute(std::string &content, MessageId messageId, size_t from, size_t to)
{
    std::string start = LOGGED_ROUTE_START + std::to_string(messageId.value()) + " ";
    bool        found = false;
    for (size_t at = from; (at = content.find(start, at)) < to; found = true) {
        size_t end = content.find(LOGGED_ROUTE_END, at);
        if (end >= to)
            break;
        end += sizeof(LOGGED_ROUTE_END) - 1;
        std::fill(content.begin() + at, content.begin() + end, ' ');
        at = end;
    }
    return found;
}

bool blankLoggedMessage(std::string &content, MessageId messageId, const std::string &linkAddress,
                        std::vector<std::string> &pictures)
{
    static const char HEADER_END[] = "</b></span> ";
    std::string       href         = "href=\"" + linkAddress + "\"";
    bool              blanked      = false;
    for (const auto &span: findLoggedLines(content)) {
        size_t lineStart = span.first, lineEnd = span.second;
        size_t marker    = findLogMarker(content, messageId, lineStart, lineEnd);
        bool   route     = blankLoggedRoute(content, messageId, lineStart, lineEnd);
        blanked          = blanked || route;
        if (marker != std::string::npos) {
            // The message: all after its sender's name
            size_t timeEnd = content.find(TIME_END, lineStart);
            size_t body    = (timeEnd < marker) ? content.find(HEADER_END, timeEnd) : std::string::npos;
            if (body < marker) {
                blankRange(content, body + sizeof(HEADER_END) - 1, marker, pictures);
                blanked = true;
            }
            continue;
        }
        // A notice: "(time)</span><b> text</b>", not someone's message quoting it
        size_t timeEnd = content.find(TIME_END, lineStart);
        size_t link    = content.find(href, lineStart);
        if ((timeEnd >= lineEnd) || (content.compare(timeEnd + sizeof(TIME_END) - 1, 4, "<b> ") != 0))
            continue;
        if (link >= lineEnd) {
            // A line of the log alone, with a live location's place and points
            size_t close = content.rfind("</b>", lineEnd);
            if (route && (close != std::string::npos) && (close > timeEnd))
                blankRange(content, timeEnd + sizeof(TIME_END) - 1 + strlen("<b> "), close, pictures);
            continue;
        }
        // A notice of it: an edit's, the new version it gives, after a colon, which goes too, not
        // to be left introducing nothing
        static const char COLON[] = "</a>: ";
        size_t colon = content.find(COLON, link);
        size_t start, end;
        if (findEditVersion(content, link, lineEnd, start, end)) {
            blankRange(content, start, end, pictures);
            if (colon < start)
                content[colon + sizeof(COLON) - 3] = ' ';
            blanked = true;
            continue;
        }
        // ...as logged before that was marked: what follows the link to the message
        size_t close = content.rfind("</b>", lineEnd);
        if ((colon < lineEnd) && (close != std::string::npos) && (close > colon)) {
            blankRange(content, colon + sizeof(COLON) - 1, close, pictures);
            content[colon + sizeof(COLON) - 3] = ' ';
            blanked = true;
        }
    }
    return blanked;
}

bool findLoggedSenders(const std::string &content, const std::set<int64_t> &ids, std::map<int64_t, bool> &senders)
{
    // libpurple's own, of a message sent
    static const char SENT_START[] = "<span style=\"color: #16569E\">";
    int64_t latest   = 0;
    bool    messages = false;
    for (const auto &span: findLoggedLines(content)) {
        std::string line = content.substr(span.first, span.second - span.first);
        MessageId   id;
        messages = messages || (line.find("</b></span> ") != std::string::npos);
        if (!takeLogMarker(line, &id, nullptr, nullptr))
            continue;
        latest = std::max(latest, id.value());
        if (ids.count(id.value()))
            senders.emplace(id.value(), line.compare(0, sizeof(SENT_START) - 1, SENT_START) == 0);
    }
    // A log of messages with no ids is from before they were logged
    if (!latest)
        return !messages;
    for (int64_t id: ids)
        if (!senders.count(id) && (id < latest))
            return true;
    return false;
}

std::map<int64_t, bool> findLoggedSenders(PurpleAccount *account, PurpleConversationType type, const char *name,
                                          const std::set<int64_t> &ids, time_t &begun)
{
    std::map<int64_t, bool> senders;
    GList *logs = purple_log_get_logs((type == PURPLE_CONV_TYPE_CHAT) ? PURPLE_LOG_CHAT : PURPLE_LOG_IM, name, account);
    bool   older = true;
    for (GList *item = logs; item && older; item = item->next) {
        PurpleLog                 *log  = static_cast<PurpleLog *>(item->data);
        PurpleLogCommonLoggerData *data = static_cast<PurpleLogCommonLoggerData *>(log->logger_data);
        gchar                     *text = nullptr;
        if (log->logger && log->logger->id && !strcmp(log->logger->id, "html") && data && data->path &&
            g_file_get_contents(data->path, &text, nullptr, nullptr)) {
            size_t found = senders.size();
            older = findLoggedSenders(text, ids, senders);
            if (senders.size() > found)
                begun = log->time;
        }
        g_free(text);
    }
    for (GList *item = logs; item; item = item->next)
        purple_log_free(static_cast<PurpleLog *>(item->data));
    g_list_free(logs);
    return senders;
}

// A picture of the log's folder, unless another log there still shows it
static void deleteLoggedPicture(const char *directory, const std::string &name)
{
    if (name.empty() || (name.find('/') != std::string::npos))
        return;
    GDir *dir = g_dir_open(directory, 0, nullptr);
    std::string src = "src='" + name + "'";
    bool        used = false;
    for (const char *entry; !used && dir && (entry = g_dir_read_name(dir)); ) {
        if (!g_str_has_suffix(entry, ".html"))
            continue;
        gchar *path = g_build_filename(directory, entry, nullptr);
        gchar *text = nullptr;
        if (g_file_get_contents(path, &text, nullptr, nullptr))
            used = strstr(text, src.c_str()) || strstr(text, ("src=\"" + name + "\"").c_str());
        g_free(text);
        g_free(path);
    }
    if (dir)
        g_dir_close(dir);
    if (!used) {
        gchar *path = g_build_filename(directory, name.c_str(), nullptr);
        g_unlink(path);
        g_free(path);
    }
}

unsigned wipeLoggedMessage(PurpleAccount *account, PurpleConversationType type, const char *name, time_t since,
                           MessageId messageId, const std::string &linkAddress)
{
    PurpleLogType logType = (type == PURPLE_CONV_TYPE_CHAT) ? PURPLE_LOG_CHAT : PURPLE_LOG_IM;
    GList        *logs    = purple_log_get_logs(logType, name, account);
    unsigned      wiped   = 0;
    for (GList *item = logs; item; item = item->next) {
        PurpleLog                 *log  = static_cast<PurpleLog *>(item->data);
        PurpleLogCommonLoggerData *data = static_cast<PurpleLogCommonLoggerData *>(log->logger_data);
        if (log->logger && log->logger->id && !strcmp(log->logger->id, "html") && data && data->path) {
            gchar *text = nullptr;
            gsize  size = 0;
            if (g_file_get_contents(data->path, &text, &size, nullptr)) {
                std::string              content(text, size);
                std::vector<std::string> pictures;
                // In place, every byte where it was: Pidgin may be writing at the end meanwhile
                if (blankLoggedMessage(content, messageId, linkAddress, pictures)) {
                    int fd = g_open(data->path, O_WRONLY, 0);
                    if ((fd >= 0) && (pwrite(fd, content.data(), content.size(), 0) == ssize_t(content.size())))
                        wiped++;
                    else
                        purple_debug_warning(config::pluginId, "Could not wipe message %" G_GINT64_FORMAT
                                             " from a log of %s\n", messageId.value(), name);
                    if (fd >= 0)
                        close(fd);
                    gchar *directory = g_path_get_dirname(data->path);
                    for (const std::string &picture: pictures)
                        deleteLoggedPicture(directory, picture);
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
    purple_debug_misc(config::pluginId, "Message %" G_GINT64_FORMAT " wiped from %u logs of %s\n",
                      messageId.value(), wiped, name);
    return wiped;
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
        if (kept) {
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
                    loadLoggedImages(line, directory);
                loadHiddenImages(line);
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
