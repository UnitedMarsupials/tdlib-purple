#ifndef _PIDGIN_POLL_WINDOW_H
#define _PIDGIN_POLL_WINDOW_H

#include "poll-draft.h"
#include <functional>
#include <string>

// In Pidgin, a window to make a poll in: its question, description and answers, regular or a quiz,
// and how it may be voted in and when it closes, as PollLimits allow. Sent, it closes, handing the
// draft over, unless the sender says why it cannot be sent; what it lacks is said in it, and it stays. GTK's functions are looked up at run
// time; without them, there is no such window. Of no protocol, for a library both this plugin and
// purple-gowhatsapp may share.
void pidginPollWindowLoad();
// Closes the windows still open, which would call into the plugin unloaded
void pidginPollWindowUnload();
bool canShowPollWindow();
// send says why the draft cannot be sent, or nothing if it is. False if there is no window to show.
bool openPollWindow(const std::string &title, const PollLimits &limits,
                    std::function<std::string(const PollDraft &draft)> send);

#endif
