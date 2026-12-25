#ifndef _LIVE_ROUTE_H
#define _LIVE_ROUTE_H

#include <ctime>
#include <string>
#include <vector>

// A live location's way, charted in the web browser, the page following it as points are added:
// served on 127.0.0.1, under a path no one else is told, by libsoup, 2.4 or 3, as the plugin was built
// with. Of no protocol, for a library both this plugin and purple-gowhatsapp may share.
//
// Each way goes by a name of its own, given by the plugin: ways whose names start alike, as those of
// a chat or of an account, are forgotten together.

// A point of a way: its coordinates in the same digits in every locale, with a decimal point, and
// when it was
struct RoutePoint {
    std::string latitude, longitude;
    time_t      when;
};

// Whether the plugin was built to chart them
bool canChartLiveRoutes();

// The address of the page charting the way, the server started for it if need be; empty if it cannot
// be
std::string serveLiveRoute(const std::string &name);

// A point added to the way: pages waiting for one are answered
void liveRouteUpdated(const std::string &name);

// A point of a way, kept in memory, in the order the points came, gone with the plugin. Pages waiting
// for one are answered. Given back as kept.
RoutePoint addLiveRoutePoint(const std::string &name, double latitude, double longitude, time_t when);
// What the way had before memory did, as read from where it was kept: charted first, those as late
// as memory's first point or later left to memory. Pages waiting for points are answered.
void setLiveRouteHistory(const std::string &name, std::vector<RoutePoint> points);
// Whether the way has points, and when its last one was, if it does
bool getLiveRouteEnd(const std::string &name, time_t &when);
// All its points, in the order they came
std::vector<RoutePoint> getLiveRoutePoints(const std::string &name);

// The ways whose names start so forgotten: their addresses lead nowhere from now on, whatever is
// added to them later
void forgetLiveRoutes(const std::string &namePrefix);
// Whether the way is one of those: its name begins so, a number at the end of that being all of one,
// as a message's way is not that of another whose id only begins with its own
bool isRouteOf(const std::string &name, const std::string &namePrefix);

// At the plugin's unloading
void stopLiveRoutes();

#endif
