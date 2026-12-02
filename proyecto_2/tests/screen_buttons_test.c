#include "screen_buttons.h"
#include "coreJSON/core_json.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static screen_buttons_t buttons;
static uint64_t now;
static void sample(uint8_t mask, uint64_t time) { screen_buttons_sample(&buttons,mask,time); }
static void cycle(uint8_t mask) {
    sample(mask,now); sample(mask,now+30);
    sample(0,now+31); sample(0,now+61); now+=62;
}
static void poll(const char *data, const char *expected, const char *status)
{
    char json[256]; uint8_t reply[256]; size_t length;
    int size=snprintf(json,sizeof(json),"{\"id\":4294967295,\"type\":\"request\",\"command\":\"events\",\"data\":%s}",data);
    assert(screen_buttons_process(&buttons,(uint8_t *)json,(size_t)size,reply,sizeof(reply),&length)==1);
    const char *value; size_t n; JSONTypes_t type;
    assert(JSON_SearchConst((char *)reply,length,"data.status",11,&value,&n,&type)==JSONSuccess);
    assert(type==JSONString && n==strlen(status) && !memcmp(value,status,n));
    if (expected) {
        assert(JSON_SearchConst((char *)reply,length,"data.event.action",17,&value,&n,&type)==JSONSuccess);
        assert(type==JSONString && n==strlen(expected) && !memcmp(value,expected,n));
    } else {
        assert(JSON_SearchConst((char *)reply,length,"data.event",10,&value,&n,&type)==JSONSuccess && type==JSONNull);
    }
    assert(JSON_SearchConst((char *)reply,length,"id",2,&value,&n,&type)==JSONSuccess && n==10 && !memcmp(value,"4294967295",10));
}
int main(void)
{
    sample(0,0); poll("{}",NULL,"ok");
    sample(1,1);sample(0,5);sample(1,10);sample(0,20);sample(1,21);sample(1,50);
    assert(!buttons.count);sample(1,51);assert(buttons.count==1);
    sample(1,5000);assert(buttons.count==1);poll("{}","switch","ok");poll("{}",NULL,"ok");
    sample(0,5001);sample(1,5002);sample(1,6000);assert(!buttons.count);
    sample(0,6001);sample(0,6031);sample(1,6032);sample(1,6062);poll("{}","switch","ok");
    puts("OK: rebotes, pulsacion sostenida, liberacion estable y nueva pulsacion.");
    buttons=(screen_buttons_t){0};now=0;
    cycle(15); assert(buttons.count==4);
    poll("{}","switch","ok");poll("{}","prev","ok");poll("{}","next","ok");poll("{}","confirm","ok");
    for(unsigned i=0;i<5;++i)cycle(15);
    assert(buttons.count==16 && buttons.dropped==4);
    poll("{\"extra\":1}",NULL,"error");assert(buttons.count==16);
    uint8_t reply[256];size_t length=99;
    const uint8_t request[]="{\"id\":1,\"type\":\"request\",\"command\":\"events\",\"data\":{}}";
    assert(screen_buttons_process(&buttons,request,sizeof(request)-1,reply,1,&length)==-1 && !length && buttons.count==16);
    for(unsigned i=0;i<4;++i) {poll("{}","switch","ok");poll("{}","prev","ok");poll("{}","next","ok");poll("{}","confirm","ok");}
    poll("{}",NULL,"ok");cycle(4);poll("{}","next","ok");
    buttons.dropped=UINT32_MAX;for(unsigned i=0;i<5;++i)cycle(15);assert(buttons.dropped==UINT32_MAX);
    puts("OK: simultaneos, orden FIFO, vuelta circular, cola llena sin bloqueo y contador saturado.");
    const char *invalid[]={
        "{\"id\":0,\"type\":\"request\",\"command\":\"events\",\"data\":{}}",
        "{\"id\":-1,\"type\":\"request\",\"command\":\"events\",\"data\":{}}",
        "{\"id\":1e0,\"type\":\"request\",\"command\":\"events\",\"data\":{}}",
        "{\"id\":4294967296,\"type\":\"request\",\"command\":\"events\",\"data\":{}}",
        "{\"id\":1,\"id\":2,\"type\":\"request\",\"command\":\"events\",\"data\":{}}",
        "{\"id\":1,\"type\":\"response\",\"command\":\"events\",\"data\":{}}"
    };
    for(size_t i=0;i<sizeof(invalid)/sizeof(*invalid);++i) {
        unsigned before=buttons.count;
        assert(screen_buttons_process(&buttons,(const uint8_t *)invalid[i],strlen(invalid[i]),reply,sizeof(reply),&length)==-1 && !length && buttons.count==before);
    }
    buttons=(screen_buttons_t){0};sample(2,100);sample(2,20);sample(2,49);assert(!buttons.count);sample(2,50);poll("{}","prev","ok");
    puts("OK: sobres invalidos no consumen eventos y retroceso de reloj reinicia el antirrebote.");
}
