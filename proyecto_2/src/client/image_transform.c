#include "client/image_transform.h"

#include <errno.h>

int client_image_rotate_180(uint8_t *pixels, size_t size, unsigned channels)
{
    if (!pixels || !size || (channels != 1 && channels != 3) || size % channels) {
        errno = EINVAL;
        return -1;
    }

    size_t count = size / channels;
    for (size_t first = 0; first < count / 2; ++first) {
        size_t last = count - 1 - first;
        for (unsigned channel = 0; channel < channels; ++channel) {
            uint8_t value = pixels[first * channels + channel];
            pixels[first * channels + channel] = pixels[last * channels + channel];
            pixels[last * channels + channel] = value;
        }
    }
    return 0;
}
