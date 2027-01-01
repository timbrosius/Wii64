/* speedlog.h - what the emulator managed while a game ran, written to the card.
 * Nothing touches the card during play: readings are kept in memory and written
 * when the game is left for the menu. */
#ifndef SPEEDLOG_H
#define SPEEDLOG_H

#ifdef __cplusplus
extern "C" {
#endif

void speedlog_begin(void);	/* entering or resuming a game */
void speedlog_end(void);	/* back in the menu: writes the file */
void speedlog_vi(unsigned int waited_us);	/* once per emulated VI, with the time spent waiting */
void speedlog_picture(void);	/* a picture handed to the TV (interrupt) */
void speedlog_sound(int ms);	/* sound in hand, each time the game adds some */

extern volatile unsigned int speedlog_gaps;	/* times the sound ran dry */
extern volatile unsigned int speedlog_lost;	/* pieces of sound thrown away */

#ifdef __cplusplus
}
#endif
#endif
