// SPDX-License-Identifier: GPL-3.0-only
/* Run live read-only responses through the same bounded parsers as firmware. */
#include "theme_bg_model.h"
#include "weather_bg_model.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
int main(int argc,char **argv) {
    static char data[THEME_BG_PNG_MAX_BYTES+1];
    size_t n=fread(data,1,sizeof data,stdin);
    if (argc<2 || n>=sizeof data || ferror(stdin)) return 1;
    const char *type=argv[1];
    if (!strcmp(type,"components")) {
        bool enabled,available;
        return !weather_catalog_parse(data,n,&enabled,&available) || !enabled || !available;
    }
    if (!strcmp(type,"locations")) {
        weather_location_t locations[20];
        unsigned count,total,page;
        return !weather_locations_parse(data,n,locations,20,&count,&total,&page) || !count;
    }
    weather_location_t city;
    if (!strcmp(type,"location")) return !weather_location_parse(data,n,&city);
    if (!strcmp(type,"forecast")) {
        if (argc!=3 || !weather_location_parse(argv[2],strlen(argv[2]),&city)) return 1;
        weather_forecast_t forecast;
        return !weather_forecast_parse(data,n,time(NULL),&city,&forecast);
    }
    if (!strcmp(type,"weather")) {
        weather_bg_manifest_t m;
        return !weather_bg_manifest_parse(data,n,&m) || !m.enabled || !m.item_count;
    }
    bool nav=!strcmp(type,"nav");
    if (argc==3) {
        theme_bg_pack_manifest_t m;
        return !(nav?theme_bg_nav_pack_manifest_parse:theme_bg_pack_manifest_parse)(data,n,argv[2],&m)
            || !m.enabled || !m.item_count;
    }
    theme_bg_catalog_t catalog;
    return !(nav?theme_bg_nav_catalog_parse:theme_bg_catalog_parse)(data,n,&catalog) || !catalog.pack_count;
}

