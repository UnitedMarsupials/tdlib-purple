#include "gpx-track.h"
#include <glib.h>
#include <gio/gio.h>
#include <cstring>
#include <glib/gstdio.h>
#include <memory>

static std::string makePoint(const RoutePoint &point)
{
    struct tm utc;
    char      time[32] = "";
    if (gmtime_r(&point.when, &utc))
        strftime(time, sizeof(time), "%Y-%m-%dT%H:%M:%SZ", &utc);
    return "<trkpt lat=\"" + point.latitude + "\" lon=\"" + point.longitude + "\"><time>" + time +
           "</time></trkpt>\n";
}

bool writeTrack(const std::string &path, const std::vector<RoutePoint> &points)
{
    std::string track = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                        "<gpx version=\"1.1\" creator=\"tdlib-purple\" xmlns=\"http://www.topografix.com/GPX/1/1\">\n"
                        "<trk><trkseg>\n";
    for (const RoutePoint &point: points)
        track += makePoint(point);
    track += "</trkseg></trk>\n</gpx>\n";
    gchar *dir = g_path_get_dirname(path.c_str());
    g_mkdir_with_parents(dir, 0700);
    g_free(dir);
    // Put in place at once, so that a program never reads it half written; someone's movements, for
    // the user's eyes only
#if GLIB_CHECK_VERSION(2, 66, 0)
    return g_file_set_contents_full(path.c_str(), track.c_str(), track.size(), G_FILE_SET_CONTENTS_CONSISTENT,
                                    0600, nullptr);
#else
    return g_file_set_contents(path.c_str(), track.c_str(), track.size(), nullptr) && !g_chmod(path.c_str(), 0600);
#endif
}

static std::unique_ptr<std::string> g_programOverride;

void overrideGpxProgramName(const char *name)
{
    g_programOverride.reset(name ? new std::string(name) : nullptr);
}

std::string getGpxProgramName()
{
    static const char GPX_TYPE[] = "application/gpx+xml";
    if (g_programOverride)
        return *g_programOverride;
    GAppInfo   *program = g_app_info_get_default_for_type(GPX_TYPE, FALSE);
    std::string name;
    if (!program)
        return name;
    // GIO falls back on a program for a type GPX is a kind of, as XML; a web browser takes that
    bool gpx = false, browser = false;
    const char **types = g_app_info_get_supported_types(program);
    for (const char **type = types; type && *type; type++) {
        gpx     = gpx || !strcmp(*type, GPX_TYPE);
        browser = browser || !strcmp(*type, "text/html");
    }
    const char *display = g_app_info_get_display_name(program);
    if (gpx && !browser && display)
        name = display;
    g_object_unref(program);
    return name;
}
