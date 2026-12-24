#include "map-pin.h"
#include <algorithm>
#include <cmath>

namespace {
// A drop standing on its tip: a round head, and the sides from it down to the tip
struct Pin {
    double x, y;    // the head's centre
    double radius;
    double tipY;

    bool covers(double px, double py, double grow) const
    {
        double r = radius + grow;
        if (std::hypot(px - x, py - y) <= r)
            return true;
        // The sides touch the head where they are at a right angle to its radius
        double length = tipY + grow - y;
        double sine   = r / length;
        double below  = r * sine;
        if ((py - y < below) || (py - y > length))
            return false;
        return std::fabs(px - x) <= (length - (py - y)) * sine / std::sqrt(1 - sine * sine);
    }
};
}

void drawMapPin(unsigned char *pixels, int width, int height, int rowstride, int channels)
{
    enum { SAMPLES = 4, MIN_HEIGHT = 16 }; // samples of a pixel either way, for smooth edges
    static const unsigned char RED[3] = {0xD9, 0x2B, 0x2B}, WHITE[3] = {0xFF, 0xFF, 0xFF};

    if (!pixels || (channels < 3) || (width < MIN_HEIGHT) || (height < MIN_HEIGHT))
        return;
    double size    = std::max(double(MIN_HEIGHT) / 2, height / 9.0);
    double outline = std::max(1.0, size / 14);
    Pin    pin;
    pin.tipY   = height / 2.0;
    pin.x      = width / 2.0;
    pin.radius = size / 3;
    pin.y      = pin.tipY - size + pin.radius;

    int left   = std::max(0, int(pin.x - pin.radius - outline) - 1);
    int right  = std::min(width - 1, int(pin.x + pin.radius + outline) + 1);
    int top    = std::max(0, int(pin.y - pin.radius - outline) - 1);
    int bottom = std::min(height - 1, int(pin.tipY + outline) + 1);
    for (int row = top; row <= bottom; row++)
        for (int column = left; column <= right; column++) {
            int red = 0, white = 0;
            for (int i = 0; i < SAMPLES * SAMPLES; i++) {
                double px = column + (i % SAMPLES + 0.5) / SAMPLES;
                double py = row + (i / SAMPLES + 0.5) / SAMPLES;
                bool   eye = std::hypot(px - pin.x, py - pin.y) <= pin.radius * 0.4;
                if (!eye && pin.covers(px, py, 0))
                    red++;
                else if (pin.covers(px, py, outline))
                    white++;
            }
            unsigned char *pixel = pixels + row * rowstride + column * channels;
            int            all   = SAMPLES * SAMPLES;
            for (int c = 0; c < 3; c++)
                pixel[c] = (pixel[c] * (all - red - white) + RED[c] * red + WHITE[c] * white) / all;
            if (channels == 4)
                pixel[3] = (pixel[3] * (all - red - white) + 0xFF * (red + white)) / all;
        }
}
