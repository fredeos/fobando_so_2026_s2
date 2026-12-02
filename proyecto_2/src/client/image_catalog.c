#include "client/image_menu.h"
#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

char *client_image_path(const char *directory, const char *name)
{
    size_t a=strlen(directory), b=strlen(name);
    if (a>SIZE_MAX-b-2) {errno=ENAMETOOLONG;return NULL;}
    char *path=malloc(a+b+2);
    if(path) {memcpy(path,directory,a);path[a]='/';memcpy(path+a+1,name,b+1);}
    return path;
}
void client_images_free(client_images *images)
{
    if(!images)return;
    for(size_t i=0;i<images->count;++i)free(images->names[i]);
    free(images->names);
    *images=(client_images){0};
}
static int supported(const char *name)
{
    const char *extension=strrchr(name,'.');
    return extension && (!strcasecmp(extension,".png") || !strcasecmp(extension,".jpg") || !strcasecmp(extension,".jpeg"));
}
static int compare_names(const void *a,const void *b)
{
    const char *left=*(char *const *)a, *right=*(char *const *)b;
    int order=strcasecmp(left,right);
    return order?order:strcmp(left,right);
}
int client_images_load(client_images *images, const char *directory)
{
    if(!images || !directory || images->names || images->count) {errno=EINVAL;return -1;}
    DIR *dir=opendir(directory);
    if(!dir)return -1;
    images->names=calloc(CLIENT_IMAGE_LIMIT,sizeof(*images->names));
    if(!images->names) {closedir(dir);return -1;}
    int error=0;
    for(;;) {
        errno=0;
        struct dirent *entry=readdir(dir);
        if(!entry) {error=errno;break;}
        if(!supported(entry->d_name))continue;
        char *path=client_image_path(directory,entry->d_name);
        if(!path) {error=errno;break;}
        struct stat info;
        int usable=stat(path,&info)==0 && S_ISREG(info.st_mode) && access(path,R_OK)==0;
        free(path);
        if(!usable)continue;
        if(images->count==CLIENT_IMAGE_LIMIT) {error=E2BIG;break;}
        char *name=strdup(entry->d_name);
        if(!name) {error=errno;break;}
        images->names[images->count++]=name;
    }
    if(closedir(dir)<0 && !error)error=errno;
    if(error) {client_images_free(images);errno=error;return -1;}
    qsort(images->names,images->count,sizeof(*images->names),compare_names);
    return 0;
}
