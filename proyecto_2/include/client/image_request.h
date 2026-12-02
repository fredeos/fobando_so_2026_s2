#ifndef CLIENT_IMAGE_REQUEST_H
#define CLIENT_IMAGE_REQUEST_H
#include "common/image_job.h"
#include "common/tcp.h"

/* Devuelve un PNG autenticado; el llamador libera response con tcp_message_free. */
int client_process_image(const char *host, uint16_t port, const char *path,
    const image_job *job, tcp_message *response);
#endif
