#include "client/image_menu.h"
#include "client/image_request.h"
#include "client/image_transform.h"
#include "common/image_codec.h"
#include "common/json.h"
#include "common/screen_link_config.h"
#include "common/screen_image.h"
#include "filters/filters.h"
#include "screen/screen.h"
#include <arpa/inet.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct {
    char lines[4][CLIENT_LCD_COLUMNS + 1];
    bool initialized;
} lcd_view;

static volatile sig_atomic_t stopped;
static void stop(int signal_number) {(void)signal_number;stopped=1;}

static menu_action event_action(const uint8_t *event,size_t length)
{
    JsonField fields[]={{.name="event"},{.name="action"}};
    char kind[32],action[16];
    if(read_object((const char *)event,length,fields,COUNT(fields))!=JSON_PARSE_OK ||
        read_string(&fields[0],kind,sizeof(kind))!=JSON_PARSE_OK || strcmp(kind,"button_pressed") ||
        read_string(&fields[1],action,sizeof(action))!=JSON_PARSE_OK)return MENU_IGNORE;
    printf("Boton recibido: %s\n", action);
    fflush(stdout);
    if(!strcmp(action,"prev"))return MENU_PREV;
    if(!strcmp(action,"next"))return MENU_NEXT;
    if(!strcmp(action,"confirm"))return MENU_CONFIRM;
    if(!strcmp(action,"switch"))return MENU_BACK;
    return MENU_IGNORE;
}
static int render(screen_t *screen,const image_menu *menu,const client_images *images, lcd_view *view)
{
    char lines[4][CLIENT_LCD_COLUMNS+1];
    const char *name = images->count ? images->names[menu->image] : "";
    image_menu_lines(menu,name,lines);
    for(unsigned row=0;row<4;++row) {
        /* Evitar transferencias I2C de filas que conservan el mismo texto. */
        if (view->initialized && !memcmp(view->lines[row], lines[row], sizeof(lines[row])))
            continue;
        screen_status_t result=screen_lcd_write(screen,row,lines[row]);
        if(result!=SCREEN_OK) {fprintf(stderr,"Fallo LCD: %d\n",result);return -1;}
        memcpy(view->lines[row], lines[row], sizeof(lines[row]));
    }
    view->initialized = true;
    printf("Menu: estado=%d imagen=%s filtro=%u\n",menu->state,name,image_menu_filter(menu));
    fflush(stdout);
    return 0;
}
/* Descartar pulsaciones acumuladas mientras la solicitud estaba ocupada. */
static int discard_busy_events(screen_t *screen)
{
    for(unsigned i=0;i<17;++i) {
        uint8_t event[512];size_t length;
        screen_status_t status=screen_read(screen,event,sizeof(event),&length);
        if(status==SCREEN_NO_EVENT)return 0;
        if(status!=SCREEN_OK) {fprintf(stderr,"Fallo de botones: %d\n",status);return -1;}
    }
    return 0;
}
/* Retorna -1 si falla el hardware, 0 si falla la solicitud y 1 al mostrarla. */
static int process(screen_t *screen,const char *host,uint16_t port,const char *path,const image_menu *menu)
{
    image_job job={image_menu_filter(menu),SCREEN_IMAGE_WIDTH,SCREEN_IMAGE_HEIGHT,16,0,1,2};
    tcp_message response={0};uint8_t *pixels=NULL;uint32_t width,height;
    int result=0;
    if(client_process_image(host,port,path,&job,&response)<0) {perror("Procesamiento remoto");goto cleanup;}
    unsigned channels=filters_channels(job.filter);
    if(image_decode_png(response.payload,response.payload_size,channels,&pixels,&width,&height)<0 ||
        width!=SCREEN_IMAGE_WIDTH || height!=SCREEN_IMAGE_HEIGHT) {fprintf(stderr,"PNG de resultado invalido\n");goto cleanup;}
    size_t pixel_bytes = (size_t)width * height * channels;
    if (client_image_rotate_180(pixels, pixel_bytes, channels) < 0) {
        perror("Giro de imagen");
        goto cleanup;
    }
    screen_image_t image={pixels,pixel_bytes,width,height,(uint8_t)channels};
    screen_status_t status=screen_write(screen,&image);
    if(status!=SCREEN_OK) {fprintf(stderr,"Fallo al enviar a TFT: %d\n",status);result=-1;goto cleanup;}
    result=1;
cleanup:
    free(pixels);tcp_message_free(&response);
    return result;
}
int screen_client_run(int argc,char **argv)
{
    struct in_addr address;
    char *end=NULL;
    errno=0;
    unsigned long port=argc>=4?strtoul(argv[3],&end,10):0;
    if((argc!=5 && argc!=6) || errno || !end || end==argv[3] || *end || port<1 || port>65535 ||
        inet_pton(AF_INET,argv[2],&address)!=1) {
        fprintf(stderr,"Uso: %s --screen IP PUERTO /dev/esp_screenN [directorio: images]\n",argv[0]);return EXIT_FAILURE;
    }
    uint8_t key[CRYPTO_KEY_SIZE];
    if(crypto_load_key(key)<0) {fprintf(stderr,"DIPS_AES_KEY debe contener 64 digitos hexadecimales.\n");return EXIT_FAILURE;}
    crypto_clear(key,sizeof(key));
    const char *directory=argc==6?argv[5]:"images";
    client_images images={0};screen_t *screen=NULL;
    int result=EXIT_FAILURE;
    if(client_images_load(&images,directory)<0) {perror("Leer catalogo de imagenes");return result;}
    screen_status_t status=screen_create(&screen);
    if(status==SCREEN_OK)status=screen_init_device(screen,argv[4],SCREEN_LINK_BAUDRATE);
    if(status!=SCREEN_OK) {fprintf(stderr,"No se pudo abrir la pantalla: %d\n",status);goto cleanup;}
    struct sigaction action={0};action.sa_handler=stop;sigemptyset(&action.sa_mask);
    if(sigaction(SIGINT,&action,NULL)<0 || sigaction(SIGTERM,&action,NULL)<0)goto cleanup;
    stopped=0;
    image_menu menu={.state=MENU_IMAGE,.image_count=images.count};
    lcd_view view = {0};
    if(discard_busy_events(screen)<0 || render(screen,&menu,&images,&view)<0)goto cleanup;
    puts("Cliente LCD activo. switch: atras; prev/next: recorrer; confirm: elegir/aplicar. Ctrl+C termina.");
    while(!stopped) {
        uint8_t event[512];size_t length;
        status=screen_read(screen,event,sizeof(event),&length);
        if(status!=SCREEN_OK && status!=SCREEN_NO_EVENT) {fprintf(stderr,"Fallo al leer botones: %d\n",status);goto cleanup;}
        if(status==SCREEN_OK) {
            menu_action pressed = event_action(event,length);
            if (!images.count) {
                if (pressed == MENU_CONFIRM) {
                    client_images_free(&images);
                    if (client_images_load(&images,directory)<0) {perror("Recargar imagenes");goto cleanup;}
                    menu.image_count=images.count;
                    if (render(screen,&menu,&images,&view)<0)goto cleanup;
                }
                continue;
            }
            image_menu before=menu;
            bool apply=image_menu_action(&menu,pressed);
            if(menu.state!=before.state || menu.image!=before.image || menu.filter!=before.filter)
                if(render(screen,&menu,&images,&view)<0)goto cleanup;
            if(apply && !stopped) {
                char *path=client_image_path(directory,images.names[menu.image]);
                if(!path)goto cleanup;
                int processed=process(screen,argv[2],(uint16_t)port,path,&menu);
                free(path);
                if(processed<0)goto cleanup;
                menu.state=processed?MENU_RESULT:MENU_ERROR;
                if(stopped)break;
                if(discard_busy_events(screen)<0 || render(screen,&menu,&images,&view)<0)goto cleanup;
            }
        }
        struct timespec pause={.tv_nsec=100000000};nanosleep(&pause,NULL);
    }
    result=EXIT_SUCCESS;
cleanup:
    if(screen && screen_destroy(screen)!=SCREEN_OK)result=EXIT_FAILURE;
    client_images_free(&images);
    return result;
}
