#include "message-versions.h"
#include "client-utils.h"
#include "translate.h"
#include <cstdlib>

static void unreferenceImages(const std::vector<int> &imageIds)
{
    for (int id: imageIds)
        purple_imgstore_unref_by_id(id);
}

// The pictures of a version, each on a line of its own, for a new caption to go under; those of the
// image store referenced once more, for the new version to hold
static std::string takePictures(const MessageVersion &version, std::vector<int> &imageIds)
{
    static const char IMG[]    = "<img";
    static const char IMG_ID[] = "<img id=\"";
    std::string pictures;
    for (size_t start = 0; (start = version.html.find(IMG, start)) != std::string::npos; ) {
        size_t end = version.html.find('>', start);
        if (end == std::string::npos)
            break;
        pictures += version.html.substr(start, end + 1 - start) + "\n";
        if (version.html.compare(start, sizeof(IMG_ID) - 1, IMG_ID) == 0) {
            int id = atoi(version.html.c_str() + start + sizeof(IMG_ID) - 1);
            purple_imgstore_ref_by_id(id);
            imageIds.push_back(id);
        }
        start = end + 1;
    }
    return pictures;
}

std::vector<MessageVersion> pickMessageVersions(std::vector<LoggedLine> lines, const VersionFinder &find)
{
    std::vector<MessageVersion> versions;
    bool                        editFollows = false;
    for (LoggedLine &line: lines) {
        VersionPart part = find(line);
        if (part.kind == VersionPart::Kind::EditFollows) {
            editFollows = true;
            unreferenceImages(line.imageIds);
            continue;
        }
        if ((part.kind == VersionPart::Kind::None) || (part.start > line.html.size())) {
            unreferenceImages(line.imageIds);
            continue;
        }
        MessageVersion version;
        version.when     = line.when;
        version.html     = line.html.substr(part.start, (part.end == std::string::npos) ? std::string::npos
                                                                                        : part.end - part.start);
        // As a picture goes on a line of its own after the sender's name, which the window has not
        version.html.erase(0, version.html.find_first_not_of('\n'));
        version.imageIds = std::move(line.imageIds);
        version.edit     = (part.kind != VersionPart::Kind::Message) || editFollows || !versions.empty();
        if ((part.kind == VersionPart::Kind::CaptionEdit) && !versions.empty())
            version.html = takePictures(versions.back(), version.imageIds) + version.html;
        editFollows      = false;
        // As a message logged again with only its reactions or buttons changed
        if (!versions.empty() && (versions.back().html == version.html)) {
            unreferenceImages(version.imageIds);
            continue;
        }
        versions.push_back(std::move(version));
    }
    return versions;
}

// Of a date taken from the log, which has the time of day for certain, but not always the day
static bool isSameTimeOfDay(time_t logged, time_t date)
{
    struct tm loggedTime, time;
    localtime_r(&logged, &loggedTime);
    localtime_r(&date, &time);
    return (loggedTime.tm_hour == time.tm_hour) && (loggedTime.tm_min == time.tm_min) &&
           (loggedTime.tm_sec == time.tm_sec);
}

LatestEdit findLatestEdit(const std::vector<LoggedText> &versions, const std::string &html, time_t editDate)
{
    struct OwnText {
        std::string html;
        time_t      editDate;
        bool        hidden; // any of it
    };
    std::vector<OwnText> texts;
    for (const LoggedText &version: versions) {
        std::string text = version.html.substr(findOwnText(version.html));
        // Of all of it, as what is hidden may begin in lines only taken for a quote
        bool hidden = hasSpoiler(version.html);
        // As a message logged again with only its reactions changed
        if (texts.empty() || (texts.back().html != text))
            texts.push_back({std::move(text), version.editDate, hidden});
        else {
            if (version.editDate)
                texts.back().editDate = version.editDate;
            texts.back().hidden = texts.back().hidden || hidden;
        }
    }
    // The version before the one the message is now: the last one logged, if edited since
    std::string now = getHtmlWords(html);
    LatestEdit  edit;
    if (!texts.empty() && (getHtmlWords(texts.back().html) == now)) {
        // Edited since all the same, its words kept: their formatting changed, or only its buttons
        if (texts.back().editDate && !isSameTimeOfDay(texts.back().editDate, editDate))
            return edit;
        texts.pop_back();
    }
    if (!texts.empty()) {
        edit.wordsBefore    = getHtmlWords(texts.back().html);
        edit.formattingOnly = (edit.wordsBefore == now);
        // Marked as removed, they would be there for all to read
        if (!edit.formattingOnly && texts.back().hidden)
            edit.wordsBefore.clear();
    }
    return edit;
}

std::string formatMessageVersions(const std::vector<MessageVersion> &versions, const std::string &removedColor,
                                  const std::string &addedColor)
{
    std::string html;
    if (versions.empty() || versions.front().edit)
        // TRANSLATOR: In the window of an edited message's versions, before them, when the message as it was sent is not in Pidgin's log.
        html += std::string("<i>") + _("Earlier versions are not in the log.") + "</i><br><br>";
    for (size_t i = 0; i < versions.size(); i++) {
        const MessageVersion &version = versions[i];
        struct tm             when;
        localtime_r(&version.when, &when);
        const char *label = version.edit ?
                            // TRANSLATOR: In the window of an edited message's versions, after the time of an edit.
                            _("Edited") :
                            // TRANSLATOR: In the window of an edited message's versions, after the time of the message as it was sent.
                            _("Sent");
        html += std::string("<font size=\"2\">(") + purple_date_format_long(&when) + ")</font> <b>" + label +
                "</b><br>";
        if (i == 0)
            html += version.html;
        else {
            // The quote a reply was logged with is not removed: an edit's notice is without it
            const std::string &before = versions[i - 1].html;
            std::string        words  = getHtmlWords(before.substr(findOwnText(before)));
            // Marked as removed, what was hidden as a spoiler would be there for all to read
            html += hasSpoiler(before) ? version.html :
                    markChanges(getWordsBefore(version.html, words), version.html, removedColor, addedColor);
        }
        html += "<br><br>";
    }
    return html;
}
