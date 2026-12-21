#ifndef _LIVE_ROUTE_H
#define _LIVE_ROUTE_H

#include <string>

// A live location's way, charted in the web browser from the GPX file it is kept in, the page
// following it as points are added: served on 127.0.0.1, under a path no one else is told, by
// libsoup, 2.4 or 3, as the plugin was built with. Of no protocol, for a library both this plugin
// and purple-gowhatsapp may share.

// Whether the plugin was built to chart them
bool canChartLiveRoutes();

// The address of the page charting the way kept in the file, the server started for it if need be;
// empty if it cannot be
std::string serveLiveRoute(const std::string &gpxPath);

// A point added to the file: pages waiting for one are answered
void liveRouteUpdated(const std::string &gpxPath);

// The ways kept in the files whose paths start so, or in that one file, deleted: their addresses lead
// nowhere from now on, whatever is written there later
void forgetLiveRoutes(const std::string &pathPrefix);

// At the plugin's unloading
void stopLiveRoutes();

#endif
