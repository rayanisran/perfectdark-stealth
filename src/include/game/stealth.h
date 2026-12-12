#ifndef _IN_GAME_STEALTH_H
#define _IN_GAME_STEALTH_H
#include <ultra64.h>
#include "data.h"
#include "types.h"

/*
 * Perfect Dark Stealth: every solo mission, every difficulty, with 1000
 * stealth points. One goes for every 1/60 s an enemy sees Joanna; at 0 the
 * mission fails. Shared by the PC port and the N64 ROM (stealth/).
 */

#define STEALTH_POINTS 1000

/* finishing a mission to look at the end screen: PD_STEALTH_WIN=seconds on PC, or
 * EXTRA_DEFS=-DSTEALTH_TEST_WIN=seconds for build_n64.sh */
#if !defined(PLATFORM_N64) || defined(STEALTH_TEST_WIN)
#define STEALTH_TESTS
#endif

/* who is looking (stealthSeen, and the log) */
#define STEALTH_BY_CAMERA  0
#define STEALTH_BY_TURRET  1
#define STEALTH_BY_CHOPPER 2

/* lv.c: a stage loads; once per frame; last thing in a frame (the counter) */
void stealthStageLoad(s32 stagenum);
void stealthTick(void);
Gfx *stealthRender(Gfx *gdl);

/* propobj.c: a camera, turret or chopper has someone in view this frame */
void stealthSeen(s32 by, struct prop *target);
void stealthChopper(struct chopperobj *chopper, struct prop *target);

/* objectives.c, endscreen.c: true = the points ran out, the mission failed */
bool stealthDetected(void);
#ifdef STEALTH_TESTS
bool stealthTestWin(void);
#endif
/* endscreen.c: the mission is over */
void stealthStageFinished(void);

/* endscreen.c, mainmenu.c, menuitem.c: the score on the end screen and the
 * difficulty page. The rows are known by their handlers. */
MenuItemHandlerResult stealthHandleTimeRow(s32 operation, struct menuitem *item, union handlerdata *data);
MenuItemHandlerResult stealthHandleStatusRow(s32 operation, struct menuitem *item, union handlerdata *data);
MenuItemHandlerResult stealthHandleBestTimeRow(s32 operation, struct menuitem *item, union handlerdata *data);
MenuItemHandlerResult stealthHandleScoreRow(s32 operation, struct menuitem *item, union handlerdata *data);
MenuItemHandlerResult stealthHandleBestScoreRow(s32 operation, struct menuitem *item, union handlerdata *data);
MenuItemHandlerResult stealthHandleHeaderRow(s32 operation, struct menuitem *item, union handlerdata *data);
char *stealthTextBestTime(struct menuitem *item);
char *stealthTextScore(struct menuitem *item);
char *stealthTextBestScore(struct menuitem *item);
s32  stealthRowWidth(struct menuitem *item);
Gfx *stealthRowRender(Gfx *gdl, struct menurendercontext *context, u32 colour);

#ifdef PLATFORM_N64
void stealthDefaultSettings(struct gamefile *file);   /* gamefile.c: a new agent */
#endif

#endif
