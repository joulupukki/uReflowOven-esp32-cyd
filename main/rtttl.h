#pragma once

/* Minimal RTTTL parser. Provides a streaming note iterator. */

typedef struct {
    const char *tune;   /* "after last colon" body of the rtttl string */
    int tune_idx;
    int default_octave;
    int default_duration;
    int bpm;
    double msec_per_whole_note;
    int done;
} rtttl_t;

/** Initialize from a full RTTTL string ("Name:defaults:notes").
 *  Returns 0 on success, -1 on parse error. */
int rtttl_init(rtttl_t *r, const char *full_rtttl);

/** Fetch the next note. Returns 0 if a note was produced, -1 if end-of-tune.
 *  On success, *freq is the tone frequency in Hz (0 for rest) and
 *  *msec is the duration in milliseconds. */
int rtttl_next(rtttl_t *r, double *freq, double *msec);
