#include "controllers/st7735s.h"
#include "gpio/gpio.h"
#include "freertos/task.h"
#include "common/screen_image.h"
#include <assert.h>
#include <stdio.h>

static uint8_t image[SCREEN_IMAGE_RGB_BYTES];
static gpio_level_t dc;
static size_t sent, commands;
static pixel_mode_t mode;

int board_gpio_write(uint32_t pin, gpio_level_t level)
{
    if (pin==17) dc=level;
    return 0;
}
void vTaskDelay(TickType_t ticks) { (void)ticks; }
spi_err_t spi_write(spi_device_handle_t *device, const void *data, size_t size)
{
    (void)device;
    assert(size==1);
    uint8_t value=*(const uint8_t *)data;
    if (dc==GPIO_LOW) {
        assert(value==0x2c);
        ++commands;
        return SPI_OK;
    }
    if (mode==PIXEL_RGB666) {
        assert(sent<sizeof(image) && value==(image[sent]&0xfc));
    } else {
        size_t pixel=sent/2;
        uint16_t packed=(uint16_t)(((image[3*pixel]>>3)<<11) |
            ((image[3*pixel+1]>>2)<<5) | (image[3*pixel+2]>>3));
        assert(value==(uint8_t)(sent%2 ? packed : packed>>8));
    }
    ++sent;
    return SPI_OK;
}
int main(void)
{
    for (size_t i=0;i<sizeof(image);++i) image[i]=(uint8_t)(i*37+19);
    st7735s_t device={.gpio_dc=17,.width={0,127},.height={0,159}};
    const pixel_mode_t modes[]={PIXEL_RGB666,PIXEL_RGB565};
    for (size_t i=0;i<2;++i) {
        mode=device.pixel_mode=modes[i];
        sent=commands=0;
        assert(st7735s_draw(&device,image,sizeof(image))==0);
        assert(commands==1 && sent==SCREEN_IMAGE_PIXELS*(mode==PIXEL_RGB666 ? 3u:2u));
        printf("OK: controlador real RGB%u, 128x160 completos, %zu bytes SPI exactos.\n",
            mode==PIXEL_RGB666 ? 666u:565u,sent);
    }
    device.width.end=device.height.end=0;
    mode=device.pixel_mode=PIXEL_RGB666;
    sent=commands=0;
    assert(st7735s_draw(&device,image,3)==0 && sent==3 && commands==1);
    sent=commands=0;
    device.width.start=1;
    assert(st7735s_draw(&device,image,sizeof(image))==-1 && sent==0 && commands==0);
    puts("OK: area inclusiva de un pixel y rechazo de rango invertido.");
    return 0;
}
