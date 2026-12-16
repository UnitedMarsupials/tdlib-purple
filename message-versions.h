#ifndef _MESSAGE_VERSIONS_H
#define _MESSAGE_VERSIONS_H

// The versions of an edited message, as the log keeps them. Of nothing but the log's lines and
// what the plugin says of them: which lines are of the message, and where in them its text is.

#include "log-history.h"
#include <functional>
#include <string>
#include <vector>

// A version of a message, as logged
struct MessageVersion {
    time_t           when = 0;
    std::string      html;
    std::vector<int> imageIds; // pictures of the image store it shows, to unreference once shown
    bool             edit = false; // rather than the message as it was sent
};

// What a logged line is of the message, and where in it that is
struct VersionPart {
    enum class Kind {
        None,        // nothing
        Message,     // the message itself, logged as sent, or again after an edit's notice
        Edit,        // an edit's notice, giving the new version; or the message, logged as edited already
        CaptionEdit, // an edit's notice, giving the new caption, the pictures staying as they were
        EditFollows, // an edit's notice, the message following it, logged again as edited
    };
    Kind   kind  = Kind::None;
    size_t start = 0;
    size_t end   = std::string::npos;
};
using VersionFinder = std::function<VersionPart(const LoggedLine &line)>;

// The versions, oldest first, of the lines; the pictures of others unreferenced. A new caption goes
// under the pictures of the version before it. One that repeats the version before it is left out.
std::vector<MessageVersion> pickMessageVersions(std::vector<LoggedLine> lines, const VersionFinder &find);

// The versions as one page: each under its time, its changes from the one before marked, as an edit
// shown in place marks them; and, where the first one logged is an edit, that those before it are
// not known
std::string formatMessageVersions(const std::vector<MessageVersion> &versions, const std::string &removedColor,
                                  const std::string &addedColor);

#endif
