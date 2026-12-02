#ifndef CLIENT_IMAGE_MENU_H
#define CLIENT_IMAGE_MENU_H
#include <stdbool.h>
#include <stddef.h>

#define CLIENT_IMAGE_LIMIT 256u
#define CLIENT_LCD_COLUMNS 20u

typedef struct { char **names; size_t count; } client_images;
int client_images_load(client_images *images, const char *directory);
void client_images_free(client_images *images);
char *client_image_path(const char *directory, const char *name);

typedef enum { MENU_IMAGE, MENU_FILTER, MENU_REVIEW, MENU_PROCESSING, MENU_RESULT, MENU_ERROR } menu_state;
typedef enum { MENU_PREV, MENU_NEXT, MENU_CONFIRM, MENU_BACK, MENU_IGNORE } menu_action;
typedef struct {
    menu_state state;
    size_t image, image_count;
    unsigned filter;
} image_menu;

bool image_menu_action(image_menu *menu, menu_action action);
void image_menu_lines(const image_menu *menu, const char *name, char lines[4][CLIENT_LCD_COLUMNS+1]);
unsigned image_menu_filter(const image_menu *menu);
int screen_client_run(int argc, char **argv);
#endif
