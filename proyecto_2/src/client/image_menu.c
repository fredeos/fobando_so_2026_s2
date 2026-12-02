#include "client/image_menu.h"
#include "filters/filters.h"
#include <stdio.h>
#include <string.h>

static const unsigned filters[]={FILTER_BLUR,FILTER_SHARPEN,FILTER_SOBEL};
static const char *const filter_names[]={"Blur","Sharpen","Sobel"};
unsigned image_menu_filter(const image_menu *menu) {return filters[menu->filter];}

bool image_menu_action(image_menu *menu, menu_action action)
{
    if(!menu || !menu->image_count)return false;
    switch(menu->state) {
    case MENU_IMAGE:
        if(action==MENU_NEXT)menu->image=(menu->image+1)%menu->image_count;
        else if(action==MENU_PREV)menu->image=(menu->image+menu->image_count-1)%menu->image_count;
        else if(action==MENU_CONFIRM)menu->state=MENU_FILTER;
        break;
    case MENU_FILTER:
        if(action==MENU_NEXT)menu->filter=(menu->filter+1)%3;
        else if(action==MENU_PREV)menu->filter=(menu->filter+2)%3;
        else if(action==MENU_BACK)menu->state=MENU_IMAGE;
        else if(action==MENU_CONFIRM)menu->state=MENU_REVIEW;
        break;
    case MENU_REVIEW:
        if(action==MENU_BACK)menu->state=MENU_FILTER;
        else if(action==MENU_CONFIRM) {menu->state=MENU_PROCESSING;return true;}
        break;
    case MENU_RESULT:
        if(action==MENU_CONFIRM)menu->state=MENU_IMAGE;
        else if(action==MENU_BACK)menu->state=MENU_REVIEW;
        break;
    case MENU_ERROR:
        if(action==MENU_CONFIRM)menu->state=MENU_REVIEW;
        else if(action==MENU_BACK)menu->state=MENU_IMAGE;
        break;
    case MENU_PROCESSING:
        break;
    }
    return false;
}
static void line(char out[CLIENT_LCD_COLUMNS+1],const char *text)
{
    size_t length=strlen(text), count=length<CLIENT_LCD_COLUMNS?length:CLIENT_LCD_COLUMNS;
    memset(out,' ',CLIENT_LCD_COLUMNS);out[CLIENT_LCD_COLUMNS]=0;
    for(size_t i=0;i<count;++i) {
        unsigned char c=(unsigned char)text[i];
        out[i]=c>=32 && c<=126 && c!='"' && c!='\\'?(char)c:'?';
    }
    if(length>CLIENT_LCD_COLUMNS)memcpy(out+CLIENT_LCD_COLUMNS-3,"...",3);
}
void image_menu_lines(const image_menu *menu,const char *name,char lines[4][CLIENT_LCD_COLUMNS+1])
{
    for(unsigned row=0;row<4;++row)line(lines[row],"");
    if (!menu->image_count) {
        line(lines[0],"No hay imagenes");
        line(lines[1],"Copia PNG/JPG a la");
        line(lines[2],"carpeta de imagenes");
        line(lines[3],"OK: volver a cargar");
        return;
    }
    char position[64];
    switch(menu->state) {
    case MENU_IMAGE:
        line(lines[0],"Escoge la imagen:");line(lines[1],name);
        snprintf(position,sizeof(position),"Imagen %zu/%zu",menu->image+1,menu->image_count);
        line(lines[2],position);line(lines[3],"Ant/Sig  OK: elegir");break;
    case MENU_FILTER:
        line(lines[0],"Escoge el filtro:");line(lines[1],filter_names[menu->filter]);
        line(lines[2],"SW: volver a imagen");line(lines[3],"Ant/Sig  OK: elegir");break;
    case MENU_REVIEW:
        line(lines[0],"Revisar y aplicar");line(lines[1],name);
        snprintf(position,sizeof(position),"Filtro: %s",filter_names[menu->filter]);
        line(lines[2],position);line(lines[3],"OK: aplicar SW: atras");break;
    case MENU_PROCESSING:
        line(lines[0],"Procesando...");line(lines[1],name);
        line(lines[2],"Espera el resultado");break;
    case MENU_RESULT:
        line(lines[0],"Imagen lista en TFT");line(lines[1],name);
        line(lines[2],"OK: nueva seleccion");line(lines[3],"SW: revisar de nuevo");break;
    case MENU_ERROR:
        line(lines[0],"Error de solicitud");line(lines[1],"Revisa la terminal");
        line(lines[2],"OK: revisar y probar");line(lines[3],"SW: escoger imagen");break;
    }
}
