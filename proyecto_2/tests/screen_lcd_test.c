#include "adapters/screen_lcd.h"
#include "controllers/hd44780u.h"
#include "freertos/task.h"
#include "coreJSON/core_json.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static unsigned writes, fail_at, calls;
static uint8_t bytes[128];
static hd44780u_t lcd = {.rows=4,.columns=20};
void vTaskDelay(TickType_t ticks) { (void)ticks; }
i2c_err_t i2c_write(i2c_master_dev_handle_t *device, const void *data, size_t size)
{
    (void)device;
    assert(size == 1 && writes < sizeof(bytes));
    bytes[writes++] = *(const uint8_t *)data;
    return fail_at && writes == fail_at ? I2C_FAIL : I2C_OK;
}
static int write_line(void *context, unsigned row, const char *line)
{
    assert(context == &lcd && strlen(line) == 20);
    ++calls;
    lcd.cursor = (cursor_t){.row=(uint8_t)row};
    return hd44780u_write(&lcd,line);
}
static void check(const char *data, const char *status, unsigned expected_calls)
{
    char json[256]; uint8_t reply[256]; size_t size;
    int n=snprintf(json,sizeof(json),"{\"id\":4294967295,\"type\":\"request\",\"command\":\"lcd\",\"data\":%s}",data);
    assert(n>0 && (size_t)n<sizeof(json));
    calls=0; writes=0;
    assert(screen_lcd_process((uint8_t *)json,(size_t)n,write_line,&lcd,reply,sizeof(reply),&size)==SCREEN_LCD_REPLY);
    assert(calls==expected_calls);
    const char *value; size_t length; JSONTypes_t type;
    assert(JSON_SearchConst((char *)reply,size,"data.status",11,&value,&length,&type)==JSONSuccess);
    assert(type==JSONString && length==strlen(status) && !memcmp(value,status,length));
    assert(JSON_SearchConst((char *)reply,size,"id",2,&value,&length,&type)==JSONSuccess && length==10 && !memcmp(value,"4294967295",10));
}
static uint8_t sent_byte(unsigned index)
{
    unsigned offset=index*4;
    assert(offset+3<writes);
    assert((bytes[offset]&4) && !(bytes[offset+1]&4));
    assert((bytes[offset+2]&4) && !(bytes[offset+3]&4));
    return (bytes[offset]&0xf0) | (bytes[offset+2]>>4);
}
int main(void)
{
    const unsigned addresses[]={0x80,0xc0,0x94,0xd4};
    for(unsigned row=0;row<4;++row) {
        char data[64]; snprintf(data,sizeof(data),"{\"row\":%u,\"text\":\"Hola\"}",row);
        check(data,"ok",1);
        assert(writes==84 && sent_byte(0)==addresses[row]);
        for(unsigned i=0;i<20;++i) assert(sent_byte(i+1)==(uint8_t)(i<4?"Hola"[i]:' '));
    }
    check("{\"row\":0,\"text\":\"12345678901234567890\"}","ok",1);
    check("{\"row\":0,\"text\":\"\"}","ok",1);
    for(unsigned i=1;i<=20;++i) assert(sent_byte(i)==' ');
    const char *invalid[]={
        "{\"row\":4,\"text\":\"Hola\"}","{\"row\":-1,\"text\":\"Hola\"}",
        "{\"row\":1.0,\"text\":\"Hola\"}","{\"row\":1e0,\"text\":\"Hola\"}",
        "{\"row\":0,\"text\":\"123456789012345678901\"}",
        "{\"row\":0,\"text\":\"hola\\n\"}","{\"row\":0,\"text\":\"niño\"}",
        "{\"row\":0}","{\"row\":0,\"row\":1,\"text\":\"\"}",
        "{\"row\":0,\"text\":null}","{\"row\":0,\"text\":\"\",\"extra\":1}"
    };
    for(size_t i=0;i<sizeof(invalid)/sizeof(*invalid);++i) {check(invalid[i],"error",0);assert(!writes);}
    for(fail_at=1;fail_at<=84;++fail_at) { check("{\"row\":0,\"text\":\"Hola\"}","error",1); assert(writes==fail_at); }
    fail_at=0;
    check("{\"row\":3,\"text\":\"Recuperado\"}","ok",1);
    uint8_t reply[256];size_t size=99;
    const uint8_t bad[]="{\"id\":0,\"type\":\"request\",\"command\":\"lcd\",\"data\":{}}";
    assert(screen_lcd_process(bad,sizeof(bad)-1,write_line,&lcd,reply,sizeof(reply),&size)==SCREEN_LCD_ERROR && !size);
    const uint8_t small[]="{\"id\":1,\"type\":\"request\",\"command\":\"lcd\",\"data\":{\"row\":0,\"text\":\"Hola\"}}";
    calls=0;
    assert(screen_lcd_process(small,sizeof(small)-1,write_line,&lcd,reply,1,&size)==SCREEN_LCD_ERROR && !size && !calls);
    puts("OK: filas DDRAM, relleno, limites, esquema, 84 fallos I2C y recuperacion.");
}
