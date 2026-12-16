#include "message-versions.h"
#include "client-utils.h"
#include "translate.h"

static void unreferenceImages(const std::vector<int> &imageIds)
{
    for (int id: imageIds)
        purple_imgstore_unref_by_id(id);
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
        version.imageIds = std::move(line.imageIds);
        version.edit     = (part.kind == VersionPart::Kind::Edit) || editFollows || !versions.empty();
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
        html += (i == 0) ? version.html : markChanges(getHtmlWords(versions[i - 1].html), version.html, removedColor,
                                                       addedColor);
        html += "<br><br>";
    }
    return html;
}
