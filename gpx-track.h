#ifndef _GPX_TRACK_H
#define _GPX_TRACK_H

#include "live-route.h"
#include <string>
#include <vector>

// A live location's way, written as a GPX file for the desktop's program for GPS tracks to open. Of
// no protocol, for a library both this plugin and purple-gowhatsapp may share.

// The way's points written into the file, made with its directory if there is none yet, for the user
// alone to read; false if it cannot be
bool writeTrack(const std::string &path, const std::vector<RoutePoint> &points);

// The name of the desktop's own program for GPS tracks, to open such a file with, or empty if it
// has none: one that says it takes GPX files, not merely XML, and is no web browser, which would
// only show the XML
std::string getGpxProgramName();
// For tests, which are not to depend on the desktop they run on: the name to give instead, or the
// desktop's own again with nullptr
void overrideGpxProgramName(const char *name);

#endif
