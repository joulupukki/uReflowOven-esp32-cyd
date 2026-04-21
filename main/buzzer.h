#pragma once

/* Passive-buzzer tone player driven by LEDC/PWM. Behaviourally mirrors the
 * MicroPython Buzzer class: activate(song_name) queues a named RTTTL tune
 * from songs.[ch] for playback on the dedicated buzzer task. */

void buzzer_init(int pin);

/* Queue a song by its name (must match an entry in songs.c). Non-blocking.
 * Playing a new song while one is in progress will mute the current one. */
void buzzer_activate(const char *song_name);
