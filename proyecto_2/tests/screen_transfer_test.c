#include "screen_transfer.h"
#include "coreJSON/core_json.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static screen_transfer_t transfer;
static uint8_t rgb[SCREEN_IMAGE_RGB_BYTES], reply[256];
static size_t reply_length;
static unsigned draws;
static int draw(void *context, uint8_t *pixels, size_t length)
{
    (void)context; (void)pixels; (void)length;
    ++draws;
    return 0;
}
static void fresh(void)
{
    assert(screen_transfer_init(&transfer,rgb,sizeof(rgb),100,draw,NULL));
    reply_length=99;
}
static screen_transfer_result_t chunk(unsigned id,unsigned index,unsigned total,
    const char *hex,uint64_t now,size_t capacity)
{
    char json[256];
    int length=snprintf(json,sizeof(json),
        "{\"id\":%u,\"type\":\"request\",\"command\":\"send\",\"data\":{"
        "\"width\":128,\"height\":160,\"format\":\"BGR888\",\"chunk\":%u,"
        "\"total_chunks\":%u,\"pixels\":\"%s\"}}",id,index,total,hex);
    assert(length>0 && (size_t)length<sizeof(json));
    return screen_transfer_process(&transfer,(const uint8_t *)json,(size_t)length,now,
        reply,capacity,&reply_length);
}
static void error_reply(unsigned id)
{
    assert(reply_length>0 && reply_length<=sizeof(reply));
    const char *value; size_t length; JSONTypes_t type;
    assert(JSON_SearchConst((const char *)reply,reply_length,"data.status",11,
        &value,&length,&type)==JSONSuccess && type==JSONString && length==5 && !memcmp(value,"error",5));
    assert(JSON_SearchConst((const char *)reply,reply_length,"id",2,
        &value,&length,&type)==JSONSuccess && type==JSONNumber && length==1 && value[0]==(char)('0'+id));
}
int main(void)
{
    assert(!screen_transfer_init(NULL,rgb,sizeof(rgb),100,draw,NULL));
    assert(!screen_transfer_init(&transfer,rgb,sizeof(rgb),100,NULL,NULL));
    fresh();
    const uint8_t legacy[]="{\"command\":\"led\",\"action\":0}";
    assert(screen_transfer_process(&transfer,legacy,sizeof(legacy)-1,0,reply,sizeof(reply),&reply_length)
        ==SCREEN_TRANSFER_UNHANDLED && reply_length==0);
    assert(chunk(1,0,3,"gg",0,sizeof(reply))==SCREEN_TRANSFER_WAIT && !reply_length && !draws);
    assert(chunk(1,0,3,"00",1,sizeof(reply))==SCREEN_TRANSFER_WAIT && !reply_length);
    assert(chunk(1,1,3,"gg",2,sizeof(reply))==SCREEN_TRANSFER_WAIT && !reply_length && transfer.discarding);
    assert(chunk(1,2,3,"00",3,sizeof(reply))==SCREEN_TRANSFER_REPLY);
    error_reply(1);
    assert(!draws && !transfer.receiver.active && !transfer.discarding);
    puts("OK: solo ACK intermedio; error de imagen una sola vez al final del descarte.");

    fresh();
    assert(chunk(1,0,4,"00",0,sizeof(reply))==SCREEN_TRANSFER_WAIT);
    assert(chunk(1,1,4,"gg",1,sizeof(reply))==SCREEN_TRANSFER_WAIT && transfer.discarding);
    assert(chunk(2,0,3,"01",2,sizeof(reply))==SCREEN_TRANSFER_WAIT);
    assert(!transfer.discarding && transfer.receiver.id==2 && transfer.receiver.next_chunk==1);
    screen_transfer_expire(&transfer,102);
    assert(!transfer.receiver.active);
    assert(chunk(2,1,3,"01",103,sizeof(reply))==SCREEN_TRANSFER_WAIT && !reply_length);
    puts("OK: un inicio valido reemplaza el descarte y una imagen incompleta expira.");

    fresh();
    assert(chunk(1,0,3,"00",0,sizeof(reply))==SCREEN_TRANSFER_WAIT);
    assert(chunk(1,1,3,"gg",1,sizeof(reply))==SCREEN_TRANSFER_WAIT);
    screen_transfer_expire(&transfer,101);
    assert(!transfer.discarding && !transfer.receiver.active);
    assert(chunk(1,2,3,"00",102,sizeof(reply))==SCREEN_TRANSFER_WAIT && !reply_length);
    fresh();
    assert(chunk(1,0,2,"00",0,sizeof(reply))==SCREEN_TRANSFER_WAIT);
    assert(chunk(1,1,2,"00",1,1)==SCREEN_TRANSFER_ERROR && !reply_length && !draws);
    puts("OK: descarte con plazo acotado y nunca transmitir un JSON truncado.");
    return 0;
}
