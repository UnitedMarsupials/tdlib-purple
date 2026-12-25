#ifndef _MAP_PIN_H
#define _MAP_PIN_H

// Draws a pin on a picture, 8 bits a channel, 3 (RGB) or 4 (RGBA) of them, its tip at the middle:
// where the place is on a map Telegram draws, which has no mark of it
void drawMapPin(unsigned char *pixels, int width, int height, int rowstride, int channels);

#endif
