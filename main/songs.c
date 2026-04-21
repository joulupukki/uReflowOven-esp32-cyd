#include "songs.h"

#include <string.h>

static const char *SONGS[] = {
    "Super Mario - Main Theme:d=4,o=5,b=125:a,8f.,16c,16d,16f,16p,f,16d,16c,16p,16f,16p,16f,16p,8c6,8a.,g,16c,a,8f.,16c,16d,16f,16p,f,16d,16c,16p,16f,16p,16a#,16a,16g,2f,16p,8a.,8f.,8c,8a.,f,16g#,16f,16c,16p,8g#.,2g,8a.,8f.,8c,8a.,f,16g#,16f,8c,2c6",
    "Super Mario - Title Music:d=4,o=5,b=125:8d7,8d7,8d7,8d6,8d7,8d7,8d7,8d6,2d#7,8d7,p,32p,8d6,8b6,8b6,8b6,8d6,8b6,8b6,8b6,8d6,8b6,8b6,8b6,16b6,16c7,b6,8a6,8d6,8a6,8a6,8a6,8d6,8a6,8a6,8a6,8d6,8a6,8a6,8a6,16a6,16b6,a6,8g6,8d6,8b6,8b6,8b6,8d6,8b6,8b6,8b6,8d6,8b6,8b6,8b6,16a6,16b6,c7,e7,8d7,8d7,8d7,8d6,8c7,8c7,8c7,8f#6,2g6",
    "SMBtheme:d=4,o=5,b=100:16e6,16e6,32p,8e6,16c6,8e6,8g6,8p,8g,8p,8c6,16p,8g,16p,8e,16p,8a,8b,16a#,8a,16g.,16e6,16g6,8a6,16f6,8g6,8e6,16c6,16d6,8b,16p,8c6,16p,8g,16p,8e,16p,8a,8b,16a#,8a,16g.,16e6,16g6,8a6,16f6,8g6,8e6,16c6,16d6,8b,8p,16g6,16f#6,16f6,16d#6,16p,16e6,16p,16g#,16a,16c6,16p,16a,16c6,16d6,8p,16g6,16f#6,16f6,16d#6,16p,16e6,16p,16c7,16p,16c7,16c7,p,16g6,16f#6,16f6,16d#6,16p,16e6,16p,16g#,16a,16c6,16p,16a,16c6,16d6,8p,16d#6,8p,16d6,8p,16c6",
    "SMBwater:d=8,o=6,b=225:4d5,4e5,4f#5,4g5,4a5,4a#5,b5,b5,b5,p,b5,p,2b5,p,g5,2e.,2d#.,2e.,p,g5,a5,b5,c,d,2e.,2d#,4f,2e.,2p,p,g5,2d.,2c#.,2d.,p,g5,a5,b5,c,c#,2d.,2g5,4f,2e.,2p,p,g5,2g.,2g.,2g.,4g,4a,p,g,2f.,2f.,2f.,4f,4g,p,f,2e.,4a5,4b5,4f,e,e,4e.,b5,2c.",
    "Pause:d=16,o=6,b=100:f5,f,d5,d,d#5,d#,2p",
    "Resume:d=16,o=6,b=100:c,c5,a5,a,a#5,a#,2p",
    "Next:d=16,o=6,b=100:c,c5,a5,a,a#5,a#,2p,f5,f,d5,d,d#5,d#,2p",
    "Stop:d=4,o=5,b=90:32c6,32c6,32c6,8p,16b,16f6,16p,16f6,16f.6,16e.6,16d6,16c6,16p,16e,16p,16c",
    "Start:d=4,o=5,b=100:16e6,16e6,32p,8e6,16c6,8e6,8g6,8p,8g,8p",
    "TAG:d=8,o=5,b=160:d6,16p,2d6",
    "Down:d=4,o=5,b=125:8d6",
    "Up:d=4,o=5,b=125:8d7",
    "Transformers:d=4,o=6,b=300:2p,16d,16d7,16d,16d7,16d,16d7,16d,16d7,16e,16e7,16e,16e7,16f,16f7,16f,16f7,16f,16f7,16f,16f7,16a5,16a5,16a5,16a5,16a#5,16a#,16a#5,16a#,16a#5,16a#,16a#5,16a#,16a#5,16a#,16a#5,16a#",
    "Finish:d=4,o=6,b=101:g5,c,8c,c,e,d",
};

const char *songs_find(const char *name) {
    if (!name) return NULL;
    int n = sizeof(SONGS) / sizeof(SONGS[0]);
    size_t nlen = strlen(name);
    for (int i = 0; i < n; i++) {
        const char *colon = strchr(SONGS[i], ':');
        if (!colon) continue;
        size_t len = (size_t)(colon - SONGS[i]);
        if (len == nlen && strncmp(SONGS[i], name, len) == 0) {
            return SONGS[i];
        }
    }
    return NULL;
}
