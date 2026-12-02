#include "screen/screen.h"
#include "common/screen_link_config.h"
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static volatile sig_atomic_t stopped;
static void stop(int signal_number) { (void)signal_number; stopped=1; }
static time_t seconds(void) {
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC,&now)!=0) return 0;
    return now.tv_sec;
}
int main(int argc, char **argv)
{
    char *end=NULL;
    errno=0;
    unsigned long duration=argc==3?strtoul(argv[2],&end,10):60;
    if ((argc!=2 && argc!=3) || (argc==3 && (errno || end==argv[2] || *end)) || duration<1 || duration>3600) {
        fprintf(stderr,"Uso: %s /dev/esp_screenN [segundos: 1..3600, predeterminado 60]\n",argv[0]);
        return EXIT_FAILURE;
    }
    struct sigaction action={0};
    action.sa_handler=stop;
    sigemptyset(&action.sa_mask);
    sigaction(SIGINT,&action,NULL);
    screen_t *screen=NULL;
    screen_status_t result=screen_create(&screen);
    if(result==SCREEN_OK)result=screen_init_device(screen,argv[1],SCREEN_LINK_BAUDRATE);
    if(result==SCREEN_OK) {
        printf("Consultando botones durante %lu segundos. Pulsa y suelta cada boton; Ctrl+C termina.\n",duration);
        fflush(stdout);
        time_t deadline=seconds()+(time_t)duration;
        while(!stopped && seconds()<deadline) {
            uint8_t event[512];size_t size;
            result=screen_read(screen,event,sizeof(event),&size);
            if(result==SCREEN_OK) {printf("Evento: %.*s\n",(int)size,(char *)event);fflush(stdout);}
            else if(result!=SCREEN_NO_EVENT)break;
            struct timespec pause={.tv_nsec=100000000};
            nanosleep(&pause,NULL);
        }
    }
    int failed=result!=SCREEN_OK && result!=SCREEN_NO_EVENT;
    if(failed)fprintf(stderr,"Fallo al consultar botones: codigo %d\n",result);
    screen_status_t closed=screen_destroy(screen);
    return !failed && closed==SCREEN_OK?EXIT_SUCCESS:EXIT_FAILURE;
}
