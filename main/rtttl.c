#include "rtttl.h"

#include <ctype.h>
#include <stddef.h>
#include <string.h>

/* A..G, pad; A#..G# etc. Matches rtttl.py NOTE table. */
static const double NOTE_TABLE[16] = {
    440.0,  /* A */
    493.9,  /* B */
    261.6,  /* C */
    293.7,  /* D */
    329.6,  /* E */
    349.2,  /* F */
    392.0,  /* G */
    0.0,
    466.2,  /* A# */
    0.0,
    277.2,  /* C# */
    311.1,  /* D# */
    0.0,
    370.0,  /* F# */
    415.3,  /* G# */
    0.0,
};

static int next_char(rtttl_t *r) {
    if (r->tune_idx < (int)strlen(r->tune)) {
        char c = r->tune[r->tune_idx++];
        if (c == ',') c = ' ';
        return c;
    }
    return '|';
}

static void parse_defaults(rtttl_t *r, const char *defaults) {
    int val = 0;
    char id = ' ';
    r->default_duration = 4;
    r->default_octave = 6;
    r->bpm = 63;
    for (const char *p = defaults; *p; p++) {
        char c = (char)tolower((unsigned char)*p);
        if (c >= '0' && c <= '9') {
            val = val * 10 + (c - '0');
            if (id == 'o') r->default_octave = val;
            else if (id == 'd') r->default_duration = val;
            else if (id == 'b') r->bpm = val;
        } else if ((c >= 'a' && c <= 'z')) {
            id = c;
            val = 0;
        }
    }
    if (r->bpm <= 0) r->bpm = 63;
    r->msec_per_whole_note = 240000.0 / (double)r->bpm;
}

int rtttl_init(rtttl_t *r, const char *full) {
    if (!r || !full) return -1;
    const char *first = strchr(full, ':');
    if (!first) return -1;
    const char *second = strchr(first + 1, ':');
    if (!second) return -1;

    /* Defaults span from first+1 to second. */
    char defaults[64];
    size_t len = (size_t)(second - (first + 1));
    if (len >= sizeof(defaults)) len = sizeof(defaults) - 1;
    memcpy(defaults, first + 1, len);
    defaults[len] = '\0';

    r->tune = second + 1;
    r->tune_idx = 0;
    r->done = 0;
    parse_defaults(r, defaults);
    return 0;
}

int rtttl_next(rtttl_t *r, double *freq_out, double *msec_out) {
    if (r->done) return -1;
    int c = next_char(r);
    while (c == ' ') c = next_char(r);

    int duration = 0;
    while (c >= '0' && c <= '9') {
        duration = duration * 10 + (c - '0');
        c = next_char(r);
    }
    if (duration == 0) duration = r->default_duration;
    if (duration == 0) duration = 4;

    if (c == '|') { r->done = 1; return -1; }

    int note_idx;
    char note = (char)tolower((unsigned char)c);
    if (note >= 'a' && note <= 'g') note_idx = note - 'a';
    else if (note == 'h') note_idx = 1;  /* H == B */
    else note_idx = 7;                    /* pause */
    c = next_char(r);

    if (c == '#') { note_idx += 8; c = next_char(r); }

    double dur_mult = 1.0;
    if (c == '.') { dur_mult = 1.5; c = next_char(r); }

    int octave = r->default_octave;
    if (c >= '4' && c <= '7') {
        octave = c - '0';
        c = next_char(r);
    }

    if (c == '.') { dur_mult = 1.5; /* c = next_char(r); */ }

    double base = NOTE_TABLE[note_idx];
    double freq = base * (double)(1 << (octave - 4));
    double msec = (r->msec_per_whole_note / (double)duration) * dur_mult;

    *freq_out = freq;
    *msec_out = msec;
    return 0;
}
