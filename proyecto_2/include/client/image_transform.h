#ifndef CLIENT_IMAGE_TRANSFORM_H
#define CLIENT_IMAGE_TRANSFORM_H

#include <stddef.h>
#include <stdint.h>

/* Gira 180 grados en el mismo buffer GRAY8 o BGR888, sin cambiar los canales. */
int client_image_rotate_180(uint8_t *pixels, size_t size, unsigned channels);

#endif
