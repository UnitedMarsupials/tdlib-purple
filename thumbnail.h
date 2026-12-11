#ifndef _THUMBNAIL_H
#define _THUMBNAIL_H

#include <functional>
#include <memory>
#include <string>
#include <vector>

// A thumbnail of a file, as a PNG file, for a placeholder to be shown by: the one file managers
// keep, or one made by a thumbnailer registered for the file's type, as freedesktop.org has them.
// Told once there is one, the path empty if there is none, or if the thumbnailer takes too long;
// one made for it is removed after. One made is of the size, in pixels; one kept may be of another,
// as close as can be.
using ThumbnailFound = std::function<void(const std::string &png)>;
void findThumbnail(const std::string &path, const std::string &mimeType, unsigned size, ThumbnailFound found);

// How long a thumbnailer is waited for, in place of ten seconds, for tests; 0 for ten seconds again
void setThumbnailerTimeout(unsigned milliseconds);

// Where thumbnailers are looked for, in place of the XDG data directories' "thumbnailers", for tests
void setThumbnailerDirectories(const std::vector<std::string> &directories);

// A thumbnail for a picture or video sent as a file, for Telegram to show it by: a JPEG of at most
// 320 pixels either way, from what file managers keep or the desktop's thumbnailer makes. Filled in
// once found, if either has one; its file is removed with it, unless taken.
struct SentThumbnail {
    bool                  done   = false;
    std::string           path;   // empty if there is none
    int                   width  = 0;
    int                   height = 0;
    std::function<void()> whenDone; // told once done, if set before

    SentThumbnail() = default;
    ~SentThumbnail();
    SentThumbnail(const SentThumbnail &) = delete;
    SentThumbnail &operator=(const SentThumbnail &) = delete;
};
// None for a file of another kind, nor where no JPEG can be made, as without Pidgin
std::shared_ptr<SentThumbnail> makeSentThumbnail(const std::string &path, const std::string &mimeType);

// What makes the JPEG, of at most the size, from the thumbnail found, in place of Pidgin's GdkPixbuf;
// for tests. Empty for GdkPixbuf again.
using ThumbnailConverter = std::function<bool(const std::string &found, unsigned size, const std::string &jpeg,
                                              int &width, int &height)>;
void setThumbnailConverter(ThumbnailConverter converter);
// How many thumbnails for sending have been looked for so far, found or not; for tests
unsigned getSentThumbnailsDone();

#endif
