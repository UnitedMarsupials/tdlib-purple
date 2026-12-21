#ifndef _GPX_TRACK_H
#define _GPX_TRACK_H

#include <ctime>
#include <string>

// A live location's way, kept as a GPX file that grows with each point it is told of, for a viewer
// such as lively-track to show, following it. Of no protocol, for a library both this plugin and
// purple-gowhatsapp may share.

// Appended to the file's track, made with its directory if there is none yet; not again if it is the
// last point already, as a message shown again would give it. False if the file cannot be written,
// or is there but cannot be read, or is no track of ours: it is then left as it is.
bool appendTrackPoint(const std::string &path, double latitude, double longitude, time_t when);

// When the track's last point was, as written; false if it has none, or cannot be read
bool getLastTrackPointTime(const std::string &path, time_t &when);

// The name of the desktop's own program for GPS tracks, to open such a file with, or empty if it
// has none: one that says it takes GPX files, not merely XML, and is no web browser, which would
// only show the XML
std::string getGpxProgramName();
// For tests, which are not to depend on the desktop they run on: the name to give instead, or the
// desktop's own again with nullptr
void overrideGpxProgramName(const char *name);

#endif
