#ifndef _DOWNLOAD_CHECK_H
#define _DOWNLOAD_CHECK_H

#include <string>
#include <cstdint>

// Telegram's servers check nothing of a file but its size: what it is said to be is only what its
// sender's app says. A file downloaded is compared with that before it is opened, and a file's name
// with it before then.

// What a file downloaded is found to be, against what its message says of it
struct FileFinding {
    std::string note;              // said next to its link and when it is not opened; empty if nothing
    bool        disguised = false; // a program said to be something else: never opened from its link
    std::string path;              // where it is, for one disguised to be had by whoever wants it
};

// The file at the path, by its first bytes and its size, against the MIME type and the size its
// message says; either may be unknown, empty or 0, and is then not compared
FileFinding inspectDownload(const std::string &path, const std::string &statedType, int64_t statedSize);

// A note on a file's name that does not fit the MIME type said, such as a program's, before the file
// is downloaded; empty if it fits, or either tells nothing
std::string checkFileName(const std::string &name, const std::string &statedType);

// Whether it is a picture of a kind contacts' pictures may come as, JPEG, WebP or PNG, by its content,
// and all of it is there, to its end: what decodes pictures may take a part of one for the whole
bool isWholePicture(const std::string &content);

// The file marked as come from elsewhere, as the system has such marks: freedesktop.org's attributes
// where there are extended attributes of the user's (the BSDs and Linux), the origin given as a link
// to the sender, if they have a public one; the quarantine on macOS; the Mark of the Web on Windows.
// False, with the reason, if it could not be marked; a file that is not there is let be.
bool markDownload(const std::string &path, const std::string &origin, std::string &error);

#endif
