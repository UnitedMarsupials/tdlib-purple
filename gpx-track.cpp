#include "gpx-track.h"
#include <fmt/format.h>
#include <glib.h>
#include <gio/gio.h>
#include <cstring>
#include <glib/gstdio.h>
#include <memory>

static const char TRACK_END[] = "</trkseg></trk>\n</gpx>\n";

static std::string makePoint(double latitude, double longitude, time_t when)
{
    struct tm utc;
    char      time[32] = "";
    if (gmtime_r(&when, &utc))
        strftime(time, sizeof(time), "%Y-%m-%dT%H:%M:%SZ", &utc);
    // In the same digits in every locale, with a decimal point, as fmt writes them
    return fmt::format("<trkpt lat=\"{:.6f}\" lon=\"{:.6f}\"><time>{}</time></trkpt>\n", latitude, longitude,
                       time);
}

bool appendTrackPoint(const std::string &path, double latitude, double longitude, time_t when)
{
    gchar *data = nullptr;
    gsize  size = 0;
    std::string track;
    // One there but not to be read is not written over, its points lost with it: only one that is not
    // there at all is begun anew
    GError *error  = nullptr;
    bool    exists = true;
    if (!g_file_get_contents(path.c_str(), &data, &size, &error)) {
        exists = !g_error_matches(error, G_FILE_ERROR, G_FILE_ERROR_NOENT);
        g_error_free(error);
        if (exists)
            return false;
    }
    if (data) {
        track.assign(data, size);
        g_free(data);
    }
    std::string point = makePoint(latitude, longitude, when);
    size_t      end   = track.rfind(TRACK_END);
    if (end == std::string::npos) {
        // Not one of ours, or cut short: left as it is
        if (exists)
            return false;
        gchar *dir = g_path_get_dirname(path.c_str());
        g_mkdir_with_parents(dir, 0700);
        g_free(dir);
        track = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                "<gpx version=\"1.1\" creator=\"tdlib-purple\" xmlns=\"http://www.topografix.com/GPX/1/1\">\n"
                "<trk><trkseg>\n";
        end   = track.size();
        track += TRACK_END;
    } else {
        // The last point's place, its time aside, is that of a message shown again
        size_t last = track.rfind("<trkpt ", end);
        if ((last != std::string::npos) &&
            !track.compare(last, point.find("<time>"), point, 0, point.find("<time>")))
            return true;
    }
    track.insert(end, point);
    // Written whole, and put in place at once, so that a viewer never reads it half written; someone's
    // movements, for the user's eyes only
#if GLIB_CHECK_VERSION(2, 66, 0)
    return g_file_set_contents_full(path.c_str(), track.c_str(), track.size(), G_FILE_SET_CONTENTS_CONSISTENT,
                                    0600, nullptr);
#else
    return g_file_set_contents(path.c_str(), track.c_str(), track.size(), nullptr) && !g_chmod(path.c_str(), 0600);
#endif
}

bool getLastTrackPointTime(const std::string &path, time_t &when)
{
    gchar *data = nullptr;
    if (!g_file_get_contents(path.c_str(), &data, nullptr, nullptr))
        return false;
    std::string track = data;
    g_free(data);
    size_t start = track.rfind("<time>");
    if (start == std::string::npos)
        return false;
    struct tm utc = {};
    if (!strptime(track.c_str() + start + strlen("<time>"), "%Y-%m-%dT%H:%M:%SZ", &utc))
        return false;
    when = timegm(&utc);
    return true;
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
