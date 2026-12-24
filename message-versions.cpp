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

LatestEdit findLatestEdit(const std::vector<std::string> &versions, const std::string &html)
{
    std::vector<std::string> texts;
    for (const std::string &version: versions) {
        std::string text = version.substr(findOwnText(version));
        // As a message logged again with only its reactions changed
        if (texts.empty() || (texts.back() != text))
            texts.push_back(std::move(text));
    }
    // The version before the one the message is now: the last one logged, if edited since
    std::string now = getHtmlWords(html);
    if (!texts.empty() && (getHtmlWords(texts.back()) == now))
        texts.pop_back();
    LatestEdit edit;
    if (!texts.empty()) {
        edit.wordsBefore    = getHtmlWords(texts.back());
        edit.formattingOnly = (edit.wordsBefore == now);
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
            html += markChanges(getWordsBefore(version.html, words), version.html, removedColor, addedColor);
        }
        html += "<br><br>";
    }
    return html;
}
