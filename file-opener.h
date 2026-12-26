#ifndef _FILE_OPENER_H
#define _FILE_OPENER_H

#include <purple.h>
#include <functional>
#include <string>

// Why a file could not be opened, as the user is to be told it; empty if the opener says it did, though
// the program it left the file to may fail yet, which nobody is told
using OpenEnded = std::function<void(const std::string &reason)>;

// A file of this computer opened by the desktop's opener, xdg-open, where the front-end is Pidgin on
// a desktop of its own: told ended, with xdg-open's exit code and what it wrote to its standard
// error, if it says it failed. Elsewhere, and where there is no xdg-open, the file goes to the
// front-end, as purple_notify_uri has it, and nothing is told back.
void openLocalFile(PurpleConnection *gc, const std::string &path, OpenEnded ended);

// Whether there is a file at the path
bool isFileThere(const std::string &path);
// Said of any path, or no more; for tests, whose files are but names
void setFilesTakenForThere(bool taken);

// Another program than xdg-open run as the opener, given the file's URI, even without Pidgin; for
// tests. Empty for xdg-open again.
void setFileOpener(const std::string &program);
// How many openers have ended so far, failed or not, as told; for tests
unsigned getOpenersEnded();

#endif
