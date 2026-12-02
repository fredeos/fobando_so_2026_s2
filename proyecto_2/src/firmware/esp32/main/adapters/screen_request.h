#ifndef ESP32_SCREEN_REQUEST_H
#define ESP32_SCREEN_REQUEST_H
#include "common/json.h"
#include "common/protocol_wire.h"
#include <string.h>

/* Retorna 1 para el comando, 0 si no corresponde y -1 si el sobre es invalido. */
static inline int screen_request_parse(const uint8_t *json, size_t length,
    const char *command, JsonField root[4], uint32_t *id)
{
    if (!json || !length || length > PROTOCOL_PAYLOAD_BYTES) return -1;
    const char *value; size_t size; JSONTypes_t type;
    if (JSON_SearchConst((const char *)json,length,"command",7,&value,&size,&type) != JSONSuccess ||
        type != JSONString || size != strlen(command) || memcmp(value,command,size)) return 0;
    while (length && (json[length-1]==' ' || json[length-1]=='\t' ||
        json[length-1]=='\r' || json[length-1]=='\n')) --length;
    if (read_object((const char *)json,length,root,4) != JSON_PARSE_OK ||
        root[0].pair.jsonType != JSONNumber || !root[0].pair.valueLength ||
        root[1].pair.jsonType != JSONString || root[1].pair.valueLength != 7 ||
        memcmp(root[1].pair.value,"request",7)) return -1;
    uint32_t number=0;
    for (size_t i=0;i<root[0].pair.valueLength;++i) {
        unsigned char c=(unsigned char)root[0].pair.value[i];
        if (c<'0' || c>'9' || number>(UINT32_MAX-(c-'0'))/10u) return -1;
        number=number*10u+c-'0';
    }
    if (!number) return -1;
    *id=number;
    return 1;
}
#endif
