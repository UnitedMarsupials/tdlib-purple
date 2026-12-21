#include "gpx-track.h"
#include <fmt/format.h>
#include <glib.h>
#include <glib/gstdio.h>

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
    if (g_file_get_contents(path.c_str(), &data, &size, nullptr)) {
        track.assign(data, size);
        g_free(data);
    }
    std::string point = makePoint(latitude, longitude, when);
    size_t      end   = track.rfind(TRACK_END);
    if (end == std::string::npos) {
        // New, or not one of ours: begun anew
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
    // Written whole, and put in place at once, so that a viewer never reads it half written
    return g_file_set_contents(path.c_str(), track.c_str(), track.size(), nullptr);
}
