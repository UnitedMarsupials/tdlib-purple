#ifndef _GPX_TRACK_H
#define _GPX_TRACK_H

#include <ctime>
#include <string>

// A live location's way, kept as a GPX file that grows with each point it is told of, for a viewer
// such as lively-track to show, following it. Of no protocol, for a library both this plugin and
// purple-gowhatsapp may share.

// Appended to the file's track, made with its directory if there is none yet; not again if it is the
// last point already, as a message shown again would give it. False if the file cannot be written.
bool appendTrackPoint(const std::string &path, double latitude, double longitude, time_t when);

#endif
