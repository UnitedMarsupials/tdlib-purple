#ifndef _PIDGIN_LINK_PROGRESS_H
#define _PIDGIN_LINK_PROGRESS_H

#include "pidgin-ui.h"
#include <memory>
#include <string>

// What becomes of a link clicked, said in grey right after it, as "Downloading… ✳", in Pidgin's tab
// or a window of information; nowhere else, and never logged. Taken off as this is destroyed, unless
// finished. Of no protocol, for a library both this plugin and purple-gowhatsapp may share.
class LinkProgress {
public:
    LinkProgress() = default;
    virtual ~LinkProgress() = default;
    LinkProgress(const LinkProgress &) = delete;
    LinkProgress &operator=(const LinkProgress &) = delete;
    // Plain text, with a character turning after it until the next; not shown if over at once, as it
    // could not be read
    virtual void say(const std::string &text) = 0;
    // The last word, which stays for a few seconds
    virtual void finish(const std::string &text) = 0;
};
using LinkProgressRef = std::shared_ptr<LinkProgress>;

void pidginLinkProgressLoad();
void pidginLinkProgressUnload();
// None, if it cannot be shown
LinkProgressRef startLinkProgress(PidginIMHtml *imhtml, PidginIMHtmlLink *link);
// Out of the text for now, which is about to be read, and put back in a moment
void hideLinkProgress(PidginIMHtml *imhtml);

#endif
