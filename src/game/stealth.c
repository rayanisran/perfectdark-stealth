/*
 * Perfect Dark Stealth (see include/game/stealth.h).
 *
 * "Seen" = an enemy has spotted Joanna and has a clear line to her right now.
 * Spotting is the game's own: a guard notices her by its field of view, its
 * range and a chance roll, and keeps her in mind for 10 seconds after the last
 * clear look (chrSawTargetRecently). Only the line is tested here, every
 * frame, because the guards' scripts test it at odd moments. chrHasLosToChr
 * doesn't touch the guard's memory, so the guards behave as always.
 */

#include <ultra64.h>
#include <string.h>
#ifndef PLATFORM_N64
#include <stdlib.h>
#endif
#include "constants.h"
#include "bss.h"
#include "data.h"
#include "types.h"

#ifdef PD_STEALTH

#include "game/stealth.h"
#include "game/cheats.h"
#include "game/chr.h"
#include "game/chraction.h"
#include "game/game_1531a0.h"
#include "game/gamefile.h"
#include "game/lv.h"
#include "game/mainmenu.h"
#include "game/menu.h"
#include "game/objectives.h"
#include "game/options.h"
#include "game/pad.h"
#include "game/pak.h"
#include "game/player.h"
#include "game/prop.h"
#include "game/savebuffer.h"
#include "lib/collision.h"
#include "lib/main.h"
#include "lib/snd.h"
#include "lib/vi.h"

#ifndef PLATFORM_N64
#include <stdio.h>
#include <stdarg.h>
#include <time.h>
#include "fs.h"
#include "system.h"
#endif

#define LEVELS          21      /* solo stage index */
#define DIFFS           4       /* Agent, Special Agent, Perfect Agent, Perfect Dark */
#define LINES_PER_FRAME 8       /* guards tested per frame after the last one that saw her (N64 speed) */
#define INTRO_WAIT      180     /* ticks of play without an intro: there is none */
#define FAIL_HOLD       30      /* ticks at 0 before the fade */
#define FAIL_FADE       90      /* ticks the fade to black takes */
#define SILVER          500
#define GOLD            800

#define INK_HIDDEN      0xf4f4f4ff
#define INK_ALERT       0xffd040ff   /* out of sight, but a guard still has her in mind */
#define INK_SEEN        0xff4030ff

static s32 s_level = -1;        /* solo stage index in play, -1 = none */
static s32 s_diff;
static bool s_started;          /* play has begun (after the intro) */
static bool s_intro;            /* the intro has begun (every mission has one) */
static s32 s_points;
static s32 s_clock;             /* the game's mission time at the last tick */
static bool s_seenNow;          /* seen this frame */
static bool s_alert;            /* a guard has her in mind */
static s32 s_prop;              /* bits: 1 << STEALTH_BY_* since the last tick */
static s32 s_lastSeer;          /* the character that saw her last */
static s32 s_next;              /* where the next frame's search starts */
static bool s_failed;           /* 0 points: kept for the end screen */
static s32 s_failTicks;
static bool s_fading, s_ended;

/* the mission just completed, for the end screen */
static bool s_result, s_newBest;
static s32 s_resPoints;

/* ------------------------------------------------------------ best scores */

/* 24 bits each: points + 1 in the top 10, 0x3fff - seconds below, so bigger is
 * better (points first, then the shorter time); 0 = none. Stored as "PDS1" and
 * 3 bytes per mission and difficulty: the 256 bytes the cartridge has left. */
#define SAVE_SIZE 256

static u32 s_best[LEVELS][DIFFS];
static bool s_bestLoaded;
static u8 s_save[SAVE_SIZE] __attribute__((aligned(16)));

static s32 scorePoints(u32 score)
{
	return (s32)(score >> 14) - 1;
}

static s32 scoreSecs(u32 score)
{
	return 0x3fff - (s32)(score & 0x3fff);
}

#ifndef PLATFORM_N64

static void stealthLog(const char *fmt, ...)
{
	char line[256], stamp[32];
	time_t now = time(NULL);
	va_list ap;
	FILE *f;

	va_start(ap, fmt);
	vsnprintf(line, sizeof(line), fmt, ap);
	va_end(ap);
	sysLogPrintf(LOG_NOTE, "stealth: %s", line);
	fsCreateDir("$S/stealth");
	f = fopen(fsFullPath("$S/stealth/log.txt"), "a");
	if (f) {
		strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", localtime(&now));
		fprintf(f, "%s  %s\n", stamp, line);
		fclose(f);
	}
}

static void saveRead(void)
{
	FILE *f = fopen(fsFullPath("$S/stealth/scores.bin"), "rb");

	if (f) {
		if (fread(s_save, sizeof(s_save), 1, f) != 1) {
			s_save[0] = 0;
		}
		fclose(f);
	}
}

static void saveWrite(const u8 *data)
{
	FILE *f;

	fsCreateDir("$S/stealth");
	f = fopen(fsFullPath("$S/stealth/scores.bin"), "wb");
	if (!f) {
		stealthLog("can't write scores.bin");
		return;
	}
	fwrite(data, SAVE_SIZE, 1, f);
	fclose(f);
}

#else

/* The last 256 bytes of the cartridge's EEPROM (stealth/n64.patch keeps the
 * game's own saves out of them). */
#define EEP_BLOCK 224

extern u32 g_PakHasEeprom;
void pakProbeEeprom(void);
PakErr1 pakReadEeprom(u8 address, u8 *buffer, u32 len);
PakErr1 pakWriteEeprom(u8 address, u8 *buffer, u32 len);

static void saveRead(void)
{
	pakProbeEeprom();
	if (g_PakHasEeprom) {
		pakReadEeprom(EEP_BLOCK, s_save, SAVE_SIZE);
	}
}

static void saveWrite(const u8 *data)
{
	s32 b, i;

	if (!g_PakHasEeprom) {
		return;
	}
	for (b = 0; b < SAVE_SIZE; b += 8) {     /* only the blocks that changed */
		bool differs = false;

		for (i = 0; i < 8; i++) {
			if (s_save[b + i] != data[b + i]) {
				s_save[b + i] = data[b + i];
				differs = true;
			}
		}
		if (differs) {
			pakWriteEeprom(EEP_BLOCK + b / 8, &s_save[b], 8);
		}
	}
}

#endif

static void bestLoad(void)
{
	s32 i;

	if (s_bestLoaded) {
		return;
	}
	s_bestLoaded = true;
	saveRead();
	if (s_save[0] == 'P' && s_save[1] == 'D' && s_save[2] == 'S' && s_save[3] == '1') {
		for (i = 0; i < LEVELS * DIFFS; i++) {
			const u8 *p = &s_save[4 + i * 3];
			u32 score = ((u32)p[0] << 16) | ((u32)p[1] << 8) | p[2];

			s_best[i / DIFFS][i % DIFFS] = scorePoints(score) <= STEALTH_POINTS ? score : 0;
		}
	}
}

static void bestSave(void)
{
	static u8 data[SAVE_SIZE];
	s32 i;

	data[0] = 'P';
	data[1] = 'D';
	data[2] = 'S';
	data[3] = '1';
	for (i = 0; i < LEVELS * DIFFS; i++) {
		u32 score = s_best[i / DIFFS][i % DIFFS];

		data[4 + i * 3] = score >> 16;
		data[5 + i * 3] = score >> 8;
		data[6 + i * 3] = score;
	}
	saveWrite(data);
}

/* ------------------------------------------------------------ who sees her */

/* on his feet, armed or not human, against Joanna, and has noticed her in the last 10 s */
static bool isWatching(struct chrdata *chr, struct chrdata *jo)
{
	if (chr->chrnum < 0 || !chr->prop || !chr->model || chr == jo || chr->prop->type != PROPTYPE_CHR) {
		return false;
	}
	switch (chr->actiontype) {
	case ACT_DIE:
	case ACT_DEAD:
	case ACT_SURRENDER:
	case ACT_DRUGGEDDROP:
	case ACT_DRUGGEDKO:
	case ACT_DRUGGEDCOMINGUP:
		return false;
	}
	if ((chr->chrflags & CHRCFLAG_HIDDEN) || (chr->hidden & CHRHFLAG_PSYCHOSISED) || chr->race == RACE_EYESPY) {
		return false;
	}
	if (chr->race == RACE_HUMAN && !chr->weapons_held[0] && !chr->weapons_held[1]) {
		return false;
	}
	if (chrGetTargetProp(chr) != jo->prop) {
		return false;
	}
	if (g_Vars.stagenum == STAGE_DUEL) {
		/* the opponents there aim without ever looking for her: facing her is enough */
		f32 angle = chrGetAngleToTarget(chr);

		return angle < BADDEG2RAD(60) || angle > BADDEG2RAD(300);
	}
	if (!chrSawTargetRecently(chr)) {
		return false;
	}
	if (chr->team == TEAM_NONCOMBAT) {
		return false;
	}
	if (!chrCompareTeams(chr, jo, COMPARE_ENEMIES)) {
		return false;
	}
	/* in disguise, only a guard who has seen through it counts */
	if ((jo->hidden & CHRHFLAG_DISGUISED) && !(jo->hidden & CHRHFLAG_DISGUISE_UNCOVERED) && chr->alertness < 100) {
		return false;
	}
	return true;
}

static bool guardsSee(void)
{
	struct chrdata *jo = g_Vars.bond->prop->chr;
	s32 n = chrsGetNumSlots(), i, slot = 0, lines = 0;

	s_alert = false;
	if (n <= 0 || !jo || !g_Vars.bondvisible) {
		return false;
	}
	if (s_lastSeer < n && isWatching(&g_ChrSlots[s_lastSeer], jo)) {
		s_alert = true;
		if (chrHasLosToChr(&g_ChrSlots[s_lastSeer], jo, NULL)) {
			return true;
		}
	}
	for (i = 0; i < n; i++) {
		slot = (s_next + i) % n;
		if (slot == s_lastSeer || !isWatching(&g_ChrSlots[slot], jo)) {
			continue;
		}
		s_alert = true;
		if (lines++ >= LINES_PER_FRAME) {
			break;              /* the rest next frame */
		}
		if (chrHasLosToChr(&g_ChrSlots[slot], jo, NULL)) {
			s_lastSeer = slot;
			s_next = 0;
			return true;
		}
	}
	s_next = (s_next + i) % n;
	return false;
}

void stealthSeen(s32 by, struct prop *target)
{
	if (g_Vars.bond && target && target == g_Vars.bond->prop) {
		s_prop |= 1 << by;
	}
}

/* a chopper in combat, its line of sight as in chopperCheckTargetInSight */
void stealthChopper(struct chopperobj *chopper, struct prop *target)
{
	struct prop *prop = chopper->base.prop;

	if (s_level >= 0 && g_Vars.bondvisible && g_Vars.bond && target == g_Vars.bond->prop
			&& cdTestLos05(&target->pos, target->rooms, &prop->pos, prop->rooms,
				CDTYPE_OBJS | CDTYPE_DOORS | CDTYPE_PATHBLOCKER | CDTYPE_BG | CDTYPE_AIOPAQUE, GEOFLAG_BLOCK_SHOOT)) {
		s_prop |= 1 << STEALTH_BY_CHOPPER;
	}
}

/* ------------------------------------------------------------ the mission */

#ifdef STEALTH_TESTS
static bool s_testWin;

bool stealthTestWin(void)
{
	return s_testWin;
}
#endif

#ifndef PLATFORM_N64
static s32 s_byBody[512], s_byProp[3], s_spotted;
static const char *s_propNames[] = { "camera", "turret", "chopper" };

static void logSummary(const char *how)
{
	s32 i;

	stealthLog("mission %d difficulty %d %s: %d points, %d.%d s, spotted %d times", s_level, s_diff, how, s_points,
			s_clock / 60, s_clock % 60 / 6, s_spotted);
	for (i = 0; i < 3; i++) {
		if (s_byProp[i]) {
			stealthLog("    ticks lost to %ss: %d", s_propNames[i], s_byProp[i]);
		}
	}
	for (i = 0; i < ARRAYCOUNT(s_byBody); i++) {
		if (s_byBody[i]) {
			stealthLog("    ticks lost to body 0x%02x: %d", i, s_byBody[i]);
		}
	}
}
#endif

void stealthStageLoad(s32 stagenum)
{
	s32 i;

#ifndef PLATFORM_N64
	if (s_level >= 0 && s_started && !s_result) {
		logSummary(s_failed ? "DETECTED" : "left");
	}
	memset(s_byBody, 0, sizeof(s_byBody));
	memset(s_byProp, 0, sizeof(s_byProp));
	s_spotted = 0;
	if (getenv("PD_STEALTH_DIFF")) {
		lvSetDifficulty(atoi(getenv("PD_STEALTH_DIFF")));   /* test */
	}
#endif
#ifdef STEALTH_TESTS
	s_testWin = false;
#endif
	s_level = -1;
	s_started = false;
	s_intro = false;
	s_points = STEALTH_POINTS;
	s_clock = 0;
	s_seenNow = false;
	s_alert = false;
	s_prop = 0;
	s_lastSeer = 0;
	s_next = 0;
	s_failed = false;
	s_failTicks = 0;
	s_fading = false;
	s_ended = false;
	s_result = false;
	s_newBest = false;

	if (g_Vars.mplayerisrunning || g_Vars.normmplayerisrunning || g_Vars.coopplayernum >= 0 || g_Vars.antiplayernum >= 0) {
		return;
	}
	for (i = 0; i < LEVELS; i++) {
		if (g_SoloStages[i].stagenum == (u32)stagenum) {
			s_level = i;
			return;
		}
	}
}

#ifndef PLATFORM_N64
/* chrMoveToPos for Joanna, who has no model in first person */
static bool testWarp(struct coord *pos, RoomNum *rooms)
{
	struct chrdata *chr = g_Vars.bond->prop->chr;
	f32 ground = 0;
	bool ok;

	propSetPerimEnabled(chr->prop, false);
	ok = chrAdjustPosForSpawn(chr->radius, pos, rooms, 0, true, true, false);
	if (ok) {
		ground = cdFindGroundInfoAtCyl(pos, chr->radius, rooms, &chr->floorcol, &chr->floortype, NULL, &chr->floorroom, NULL, NULL);
		ok = ground > -30000;
	}
	if (ok) {
		propDeregisterRooms(chr->prop);
		chr->prop->pos.x = pos->x;
		chr->prop->pos.y = ground + g_Vars.bond->vv_eyeheight;
		chr->prop->pos.z = pos->z;
		roomsCopy(rooms, chr->prop->rooms);
		propRegisterRooms(chr->prop);
		chr->ground = ground;
		chr->manground = ground;
		g_Vars.bond->vv_manground = ground;
		g_Vars.bond->vv_ground = ground;
		g_Vars.bond->bondprevpos = chr->prop->pos;
		g_Vars.bond->bdeltapos.y = 0;
	}
	propSetPerimEnabled(chr->prop, true);
	return ok;
}

/* test (PD_STEALTH_TOUR): stand in front of every camera and turret, guards ignored */
static void tourTick(void)
{
	static s32 last = -1;
	s32 step = s_clock / 50, n = 0, k, i;

	g_Vars.bond->bondhealth = 1;
	if (step == last || step < 1) {
		return;
	}
	last = step;
	k = (step - 1) / 24;
	for (i = 0; i < g_Vars.maxprops; i++) {
		struct prop *p = &g_Vars.props[i];
		struct defaultobj *obj = p->obj;

		if (p->type != PROPTYPE_OBJ || !obj || (obj->type != OBJTYPE_CCTV && obj->type != OBJTYPE_AUTOGUN) || n++ != k) {
			continue;
		}
		{
			s32 a = (step - 1) % 24;
			f32 d = a < 8 ? 450 : a < 16 ? 900 : 200;
			struct coord pos;
			RoomNum rooms[8];
			bool ok;

			pos.x = p->pos.x + cosf(a * 0.785398f) * d;
			pos.y = p->pos.y - 50;
			pos.z = p->pos.z + sinf(a * 0.785398f) * d;
			func0f065e74(&p->pos, p->rooms, &pos, rooms);
			ok = testWarp(&pos, rooms);
			if (a == 0) {
				stealthLog("  tour: %s %d at %d %d %d%s", obj->type == OBJTYPE_CCTV ? "camera" : "turret", k,
						(s32)p->pos.x, (s32)p->pos.y, (s32)p->pos.z, ok ? "" : " (no room)");
			}
		}
		return;
	}
	stealthLog("  tour: done, %d devices", n);
	exit(0);
}
#endif

#ifndef PLATFORM_N64
/* test (PD_STEALTH_FACES=first character): stand in front of every character for 1.5 s */
static void facesTick(void)
{
	static s32 last = -1, seen[3], time;
	s32 step = (time += g_Vars.lvupdate60) / 90, k = step - 1 + atoi(getenv("PD_STEALTH_FACES")), a;
	struct chrdata *chr;

	g_Vars.bond->bondhealth = 1;
	if (step < 1) {
		return;
	}
	if (last == step) {
		seen[0] |= s_alert;
		seen[1] |= s_seenNow;
		seen[2] |= s_seenNow && s_lastSeer == k;
		return;
	}
	if (last >= 1 && k - 1 < chrsGetNumSlots()) {
		chr = &g_ChrSlots[k - 1];
		if (chr->chrnum >= 0 && chr->prop && chr->prop->type == PROPTYPE_CHR) {
			stealthLog("  chr %d body 0x%02x team 0x%02x race %d %s%s: %s", k - 1, chr->bodynum, chr->team, chr->race,
					chr->weapons_held[0] || chr->weapons_held[1] ? "armed" : "unarmed", chrIsDead(chr) ? " dead" : "",
					seen[2] ? "SEEN" : seen[1] ? "by another" : seen[0] ? "alert" : "-");
		}
	}
	last = step;
	seen[0] = seen[1] = seen[2] = 0;
	if (k >= chrsGetNumSlots()) {
		stealthLog("  faces: done");
		exit(0);
	}
	chr = &g_ChrSlots[k];
	if (chr->chrnum < 0 || !chr->prop || chr->prop->type != PROPTYPE_CHR || !chr->model) {
		time += 90;
		return;
	}
	for (a = 0; a < 5; a++) {       /* in front of it, or a little to the side */
		f32 angle = chrGetInverseTheta(chr) + (a + 1) / 2 * (a & 1 ? 0.4f : -0.4f);
		struct coord pos;
		RoomNum rooms[8];

		pos.x = chr->prop->pos.x + sinf(angle) * 250;
		pos.y = chr->prop->pos.y;
		pos.z = chr->prop->pos.z + cosf(angle) * 250;
		func0f065e74(&chr->prop->pos, chr->prop->rooms, &pos, rooms);
		if (testWarp(&pos, rooms)) {
			break;
		}
	}
}
#endif

static void failTick(void)
{
	s_failTicks += g_Vars.lvupdate60;
	if (!s_fading && s_failTicks >= FAIL_HOLD) {
		s_fading = true;
		playerSetFadeColour(0, 0, 0, 0);
		playerSetFadeFrac(FAIL_FADE, 1);
	} else if (s_fading && !s_ended && s_failTicks >= FAIL_HOLD + FAIL_FADE) {
		s_ended = true;
		mainEndStage();
	}
}

void stealthTick(void)
{
	s32 prop = s_prop, ticks, i;
	bool before = s_seenNow, guard;

	s_prop = 0;
#ifndef PLATFORM_N64
	if (g_InCutscene && getenv("PD_STEALTH_SKIP")) {
		g_CutsceneSkipRequested = true;   /* test: no intros */
	}
#endif
	if (s_level < 0 || !g_Vars.bond || !g_Vars.bond->prop || !g_Vars.bond->prop->chr || g_Vars.lvupdate60 <= 0 || g_MainIsEndscreen) {
		return;                 /* no mission, or the game is paused */
	}
	if (g_Vars.bond->isdead) {
		s_seenNow = false;
		s_alert = false;
		return;
	}
	if (s_failed) {
		failTick();
		return;
	}
	/* the game's clock stands still in the intro, cutscenes and the ending */
	ticks = playerGetMissionTime() - s_clock;
	if (g_InCutscene) {
		s_intro = true;
	} else if (!s_intro && playerGetMissionTime() < INTRO_WAIT) {
		s_clock += ticks;       /* Defection runs for a moment before its intro */
		return;
	}
	if (ticks <= 0 || g_InCutscene) {
		s_seenNow = false;
		s_alert = false;
		return;
	}
	s_clock += ticks;
	if (!s_started) {
		s_started = true;
		s_diff = g_MissionConfig.pdmode ? DIFFS - 1 : lvGetDifficulty();
#ifndef PLATFORM_N64
		if (getenv("PD_STEALTH_POINTS")) {
			s_points = atoi(getenv("PD_STEALTH_POINTS"));   /* test: start with fewer */
		}
		stealthLog("mission %d difficulty %d: play starts", s_level, s_diff);
#endif
	}
	guard = guardsSee();
#ifdef STEALTH_TESTS
#ifdef STEALTH_TEST_WIN
	if (s_clock / 60 >= STEALTH_TEST_WIN) {
#else
	if (getenv("PD_STEALTH_WIN") && s_clock / 60 >= atoi(getenv("PD_STEALTH_WIN"))) {
#endif
		s_testWin = true;       /* test: completed after this many seconds */
		mainEndStage();
		return;
	}
#endif
#ifndef PLATFORM_N64
	if (getenv("PD_STEALTH_TOUR")) {
		guard = false;
		tourTick();
	}
	if (getenv("PD_STEALTH_FACES")) {
		facesTick();
	}
#endif
	s_seenNow = guard || prop != 0;
	if (!s_seenNow) {
		return;
	}
#ifndef PLATFORM_N64
	for (i = 0; i < 2 && !(prop & (1 << i)); i++) {
	}
	if (!before) {
		s_spotted++;
		if (guard) {
			stealthLog("    seen at %d.%d s by body 0x%02x, %d points", s_clock / 60, s_clock % 60 / 6, g_ChrSlots[s_lastSeer].bodynum, s_points);
		} else {
			stealthLog("    seen at %d.%d s by a %s, %d points", s_clock / 60, s_clock % 60 / 6, s_propNames[i], s_points);
		}
	}
	if (guard) {
		s_byBody[g_ChrSlots[s_lastSeer].bodynum & 511] += ticks;
	} else {
		s_byProp[i] += ticks;
	}
#else
	(void)before;
	(void)i;
#endif
	s_points -= ticks;
	if (s_points <= 0) {
		s_points = 0;
		s_failed = true;
	}
}

bool stealthDetected(void)
{
	return s_failed;
}

void stealthStageFinished(void)
{
	u32 score;
	s32 secs;

	if (s_level < 0 || !s_started || s_result || s_failed || g_Vars.bond->isdead || g_Vars.bond->aborted || !objectiveIsAllComplete()) {
		return;
	}
	bestLoad();
	secs = playerGetMissionTime() / 60;
	score = ((u32)(s_points + 1) << 14) | (0x3fff - (secs > 0x3ffe ? 0x3ffe : secs));
	s_result = true;
	s_resPoints = s_points;
	s_newBest = !g_CheatsActiveBank0 && !g_CheatsActiveBank1 && score > s_best[s_level][s_diff];
#ifndef PLATFORM_N64
	logSummary("COMPLETED");
#endif
	if (s_newBest) {
		s_best[s_level][s_diff] = score;
		bestSave();
		sndStart(var80095200, SFX_TRAINING_COMPLETE, NULL, -1, -1, -1, -1, -1);
#ifndef PLATFORM_N64
		stealthLog("    new best");
#endif
	}
}

/* ------------------------------------------------------------ on screen */

static void putTime(char *out, s32 secs)
{
	sprintf(out, "%d:%02d", secs / 60, secs % 60);
}

static s32 textWidth(char *text)
{
	s32 w, h;

	textMeasure(&h, &w, text, g_CharsHandelGothicSm, g_FontHandelGothicSm, 0);
	return w;
}

static Gfx *hudText(Gfx *gdl, s32 x, s32 y, char *text, u32 ink)
{
	return textRender(gdl, &x, &y, text, g_CharsHandelGothicSm, g_FontHandelGothicSm, ink, 0x000000c0,
			viGetWidth(), viGetHeight(), 0, 0);
}

static Gfx *hudBar(Gfx *gdl, s32 x1, s32 y1, s32 x2, s32 y2, u32 ink)
{
	gDPPipeSync(gdl++);
	gdl = text0f153a34(gdl, x1 * g_ScaleX, y1, x2 * g_ScaleX, y2, ink);
	gDPPipeSync(gdl++);
	return gdl;
}

Gfx *stealthRender(Gfx *gdl)
{
	static char line[24];
	u32 ink;
	s32 x, y, w;

	if (s_level < 0 || !s_started || g_InCutscene || g_MainIsEndscreen || !g_Vars.bond || lvIsPaused()
			|| g_Vars.bond->pausemode != PAUSEMODE_UNPAUSED || g_Vars.bond->isdead
			|| !g_CharsHandelGothicSm || !g_FontHandelGothicSm) {
		return gdl;
	}
#ifdef PLATFORM_N64
	g_ScaleX = g_ViRes == VIRES_HI ? 2 : 1;   /* hi-res is twice as wide, not as high */
#endif
	x = viGetWidth() / g_ScaleX / 16;
	y = viGetHeight() / 16;
	if (y < viGetViewTop() + 5) {
		y = viGetViewTop() + 5;     /* Wide and Cinema: below the black bar */
	}
	w = viGetWidth() / g_ScaleX / 5;
	ink = s_seenNow || s_failed ? INK_SEEN : s_alert ? INK_ALERT : INK_HIDDEN;

#ifndef PLATFORM_N64
	gSPSetExtraGeometryModeEXT(gdl++, g_HudAlignModeL);
#endif
	gdl = text0f153628(gdl);
	gdl = hudBar(gdl, x - 1, y + 12, x + w + 1, y + 17, 0x000000a0);
	if (s_points > 0) {
		gdl = hudBar(gdl, x, y + 13, x + 1 + s_points * (w - 1) / STEALTH_POINTS, y + 16, ink);
	}
	gdl = text0f153628(gdl);
	sprintf(line, "%d", s_points);
	gdl = hudText(gdl, x, y, line, ink);
	putTime(line, s_clock / 60);
	gdl = hudText(gdl, x, y + 20, line, INK_HIDDEN);
	gdl = text0f153780(gdl);
#ifndef PLATFORM_N64
	gSPClearExtraGeometryModeEXT(gdl++, g_HudAlignModeL);
#endif
	return gdl;
}

/* the medals: one 32x32 trophy (high nibble = shade, low = alpha), tinted */
#define TROPHY 12

static u8 s_trophy[32 * 32] __attribute__((aligned(16))) = {
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03,
		0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1f, 0x6f, 0x6f, 0x6f, 0x6f, 0x6f, 0x6f, 0x6f, 0x6f, 0x6f,
		0x6f, 0x5f, 0x5f, 0x5f, 0x4f, 0x4f, 0x4f, 0x4f, 0x4f, 0x1f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x3f, 0xdf, 0xdf, 0xdf, 0xdf, 0xdf, 0xdf, 0xdf, 0xdf, 0xdf,
		0xdf, 0xbf, 0xbf, 0xaf, 0x9f, 0x9f, 0x9f, 0x9f, 0x9f, 0x2f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x02, 0x0a, 0x4f, 0xdf, 0xdf, 0xdf, 0xdf, 0xdf, 0xdf, 0xdf, 0xdf, 0xdf,
		0xdf, 0xbf, 0xbf, 0xaf, 0x9f, 0x9f, 0x9f, 0x9f, 0x9f, 0x3f, 0x0a, 0x02, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x03, 0x0e, 0x7f, 0xcf, 0xaf, 0xaf, 0xaf, 0xaf, 0xaf, 0xaf, 0xaf, 0xaf, 0xaf,
		0xaf, 0x9f, 0x9f, 0x9f, 0x8f, 0x8f, 0x8f, 0x8f, 0x8f, 0x9f, 0x5f, 0x0e, 0x03, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x01, 0x0d, 0x8f, 0xdf, 0xdf, 0xcf, 0xcf, 0xcf, 0xdf, 0xdf, 0xdf, 0xcf, 0xcf, 0xcf,
		0xcf, 0xbf, 0xbf, 0xaf, 0x9f, 0x9f, 0x9f, 0x9f, 0x9f, 0x9f, 0x9f, 0x6f, 0x0d, 0x01, 0x00, 0x00,
		0x00, 0x00, 0x05, 0x4f, 0xdf, 0xdf, 0xdf, 0x9f, 0x9f, 0xdf, 0xff, 0xff, 0xff, 0xdf, 0xdf, 0xdf,
		0xdf, 0xbf, 0xbf, 0xaf, 0x9f, 0x9f, 0x9f, 0x6f, 0x7f, 0x9f, 0x9f, 0x9f, 0x3f, 0x05, 0x00, 0x00,
		0x00, 0x00, 0x08, 0x9f, 0xdf, 0xdf, 0x5f, 0x0d, 0x2f, 0xdf, 0xff, 0xff, 0xff, 0xdf, 0xdf, 0xdf,
		0xdf, 0xbf, 0xbf, 0xaf, 0x9f, 0x9f, 0x9f, 0x2f, 0x0d, 0x4f, 0x9f, 0x9f, 0x6f, 0x08, 0x00, 0x00,
		0x00, 0x00, 0x08, 0xaf, 0xdf, 0xcf, 0x0f, 0x01, 0x0d, 0xcf, 0xff, 0xff, 0xff, 0xdf, 0xdf, 0xdf,
		0xdf, 0xbf, 0xbf, 0xaf, 0x9f, 0x9f, 0x9f, 0x0d, 0x01, 0x0e, 0x8f, 0x9f, 0x7f, 0x08, 0x00, 0x00,
		0x00, 0x00, 0x08, 0x9f, 0xdf, 0xdf, 0x3f, 0x0b, 0x0b, 0x8f, 0xff, 0xff, 0xff, 0xdf, 0xdf, 0xdf,
		0xdf, 0xbf, 0xbf, 0xaf, 0x9f, 0x9f, 0x6f, 0x0b, 0x0b, 0x2f, 0x9f, 0x9f, 0x7f, 0x08, 0x00, 0x00,
		0x00, 0x00, 0x06, 0x5f, 0xdf, 0xdf, 0xcf, 0x7f, 0x3f, 0x6f, 0xff, 0xff, 0xff, 0xdf, 0xdf, 0xdf,
		0xdf, 0xbf, 0xbf, 0xaf, 0x9f, 0x9f, 0x4f, 0x2f, 0x5f, 0x9f, 0x9f, 0x9f, 0x4f, 0x06, 0x00, 0x00,
		0x00, 0x00, 0x01, 0x0e, 0xaf, 0xdf, 0xdf, 0xdf, 0xdf, 0xdf, 0xff, 0xff, 0xff, 0xdf, 0xdf, 0xdf,
		0xdf, 0xbf, 0xbf, 0xaf, 0x9f, 0x9f, 0x9f, 0x9f, 0x9f, 0x9f, 0x9f, 0x7f, 0x0e, 0x01, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x05, 0x1f, 0x9f, 0xdf, 0xdf, 0xdf, 0xdf, 0xff, 0xff, 0xff, 0xdf, 0xdf, 0xdf,
		0xdf, 0xbf, 0xbf, 0xaf, 0x9f, 0x9f, 0x9f, 0x9f, 0x9f, 0x9f, 0x7f, 0x1f, 0x05, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x04, 0x0d, 0x3f, 0x6f, 0x8f, 0x7f, 0x7f, 0xef, 0xef, 0xdf, 0xdf, 0xdf,
		0xdf, 0xbf, 0xbf, 0xaf, 0x9f, 0x5f, 0x5f, 0x6f, 0x5f, 0x2f, 0x0d, 0x04, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x05, 0x06, 0x06, 0x0e, 0xaf, 0xdf, 0xdf, 0xdf, 0xdf,
		0xdf, 0xbf, 0xbf, 0xaf, 0x8f, 0x0e, 0x06, 0x06, 0x05, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x07, 0x4f, 0xdf, 0xdf, 0xdf, 0xdf,
		0xdf, 0xbf, 0xbf, 0xaf, 0x3f, 0x07, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0d, 0x6f, 0xdf, 0xdf, 0xdf,
		0xdf, 0xbf, 0xbf, 0x5f, 0x0d, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x0b, 0x1f, 0xbf, 0xdf,
		0xdf, 0x9f, 0x1f, 0x0b, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08, 0xaf, 0xdf,
		0xdf, 0x8f, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08, 0xaf, 0xdf,
		0xdf, 0x8f, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x03, 0x03, 0x09, 0xaf, 0xdf,
		0xdf, 0x8f, 0x09, 0x03, 0x03, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08, 0x5f, 0x6f, 0x6f, 0xbf, 0xdf,
		0xdf, 0xaf, 0x5f, 0x5f, 0x3f, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08, 0xaf, 0xdf, 0xdf, 0xdf, 0xdf,
		0xdf, 0xbf, 0xbf, 0xaf, 0x8f, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08, 0x08, 0x0c, 0xaf, 0xdf, 0xdf, 0xdf, 0xdf,
		0xdf, 0xbf, 0xbf, 0xaf, 0x8f, 0x0c, 0x08, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x2f, 0x7f, 0x7f, 0x9f, 0x9f, 0x9f, 0x9f, 0x9f,
		0x9f, 0x9f, 0x9f, 0x8f, 0x8f, 0x6f, 0x6f, 0x2f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x3f, 0xdf, 0xdf, 0xdf, 0xdf, 0xdf, 0xdf, 0xdf,
		0xdf, 0xbf, 0xbf, 0xaf, 0x9f, 0x9f, 0x9f, 0x2f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x3f, 0xdf, 0xdf, 0xdf, 0xdf, 0xdf, 0xdf, 0xdf,
		0xdf, 0xbf, 0xbf, 0xaf, 0x9f, 0x9f, 0x9f, 0x2f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x3f, 0xdf, 0xdf, 0xdf, 0xdf, 0xdf, 0xdf, 0xdf,
		0xdf, 0xbf, 0xbf, 0xaf, 0x9f, 0x9f, 0x9f, 0x2f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1f, 0x3f, 0x3f, 0x3f, 0x3f, 0x3f, 0x3f, 0x3f,
		0x3f, 0x3f, 0x3f, 0x3f, 0x2f, 0x2f, 0x2f, 0x1f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

static Gfx *trophy(Gfx *gdl, s32 x, s32 y, s32 points, u32 alpha)
{
	u32 tint;

	if (points >= STEALTH_POINTS) {
		tint = 0xa8f0ff00;      /* platinum: never seen */
	} else if (points >= GOLD) {
		tint = 0xffd02800;
	} else if (points >= SILVER) {
		tint = 0xd4d4d800;
	} else {
		tint = 0xd8804000;
	}
	gDPPipeSync(gdl++);
	gDPSetTextureLUT(gdl++, G_TT_NONE);     /* the text leaves its palette on */
	gDPSetTextureFilter(gdl++, G_TF_BILERP);
	gDPSetCombineLERP(gdl++, TEXEL0, 0, PRIMITIVE, 0, TEXEL0, 0, PRIMITIVE, 0, TEXEL0, 0, PRIMITIVE, 0, TEXEL0, 0, PRIMITIVE, 0);
	gDPSetPrimColorViaWord(gdl++, 0, 0, tint | alpha);
	gDPLoadTextureBlock(gdl++, osVirtualToPhysical(s_trophy), G_IM_FMT_IA, G_IM_SIZ_8b, 32, 32, 0, G_TX_NOMIRROR | G_TX_CLAMP,
			G_TX_NOMIRROR | G_TX_CLAMP, G_TX_NOMASK, G_TX_NOMASK, G_TX_NOLOD, G_TX_NOLOD);
	gSPTextureRectangle(gdl++, (x << 2) * g_ScaleX, y << 2, ((x + TROPHY) << 2) * g_ScaleX, (y + TROPHY) << 2,
			G_TX_RENDERTILE, 16, 16, 32 * 1024 / TROPHY / g_ScaleX, 32 * 1024 / TROPHY);
	return text0f153628(gdl);       /* back to the text's own setup */
}

MenuItemHandlerResult stealthHandleTimeRow(s32 operation, struct menuitem *item, union handlerdata *data)
{
	return 0;
}

/* not on a completed mission: the title says it, and the page would be too tall */
MenuItemHandlerResult stealthHandleStatusRow(s32 operation, struct menuitem *item, union handlerdata *data)
{
	return operation == MENUOP_CHECKHIDDEN && s_result && !g_CheatsActiveBank0 && !g_CheatsActiveBank1;
}

/* the rows there only are for a completed mission */
static MenuItemHandlerResult resultRow(s32 operation)
{
	return operation == MENUOP_CHECKHIDDEN && !s_result;
}

MenuItemHandlerResult stealthHandleBestTimeRow(s32 operation, struct menuitem *item, union handlerdata *data)
{
	return resultRow(operation);
}

MenuItemHandlerResult stealthHandleScoreRow(s32 operation, struct menuitem *item, union handlerdata *data)
{
	return resultRow(operation);
}

MenuItemHandlerResult stealthHandleBestScoreRow(s32 operation, struct menuitem *item, union handlerdata *data)
{
	return resultRow(operation);
}

MenuItemHandlerResult stealthHandleHeaderRow(s32 operation, struct menuitem *item, union handlerdata *data)
{
	return 0;
}

char *stealthTextBestTime(struct menuitem *item)
{
	return "Best Time:\n";
}

char *stealthTextScore(struct menuitem *item)
{
	return "Stealth:\n";
}

char *stealthTextBestScore(struct menuitem *item)
{
	return "Best Stealth:\n";
}

/* the difficulty page's rows: 0-3, -1 = another item */
static s32 rowDifficulty(struct menuitem *item)
{
	if (item->type == MENUITEMTYPE_SELECTABLE) {
		if (item->handler == menuhandlerSoloDifficulty) {
			return item->param;
		}
		if (item->handler == menuhandlerPdMode) {
			return DIFFS - 1;
		}
	}
	return -1;
}

/* How much wider than its label a row is. End screen: the time, or the trophy
 * and the points ("New best" before them); difficulty page: points, trophy, time. */
s32 stealthRowWidth(struct menuitem *item)
{
	if (item->handler == stealthHandleTimeRow || item->handler == stealthHandleBestTimeRow
			|| item->handler == stealthHandleScoreRow) {
		return 50;
	}
	if (item->handler == stealthHandleBestScoreRow) {
		return s_newBest ? 110 : 50;
	}
	return rowDifficulty(item) >= 0 ? 100 : 0;
}

static Gfx *rowText(Gfx *gdl, struct menurendercontext *context, s32 x, char *text, u32 colour)
{
	s32 y = context->y + 2;

	return textRenderProjected(gdl, &x, &y, text, g_CharsHandelGothicSm, g_FontHandelGothicSm, colour,
			context->width, context->height, 0, 0);
}

static Gfx *rowTrophy(Gfx *gdl, struct menurendercontext *context, s32 x, s32 points, u32 colour)
{
	struct menudfc *dfc = func0f0f1338(context->item);

	if (dfc && dfc->unk04 * 300 < x - context->x) {
		return gdl;             /* the page is still appearing, from the left */
	}
	return trophy(gdl, x, context->y, points, colour & 0xff);
}

/* the trophy and the points, against the right edge */
static Gfx *rowScore(Gfx *gdl, struct menurendercontext *context, s32 right, s32 points, u32 colour)
{
	static char num[8];

	sprintf(num, "%d", points);
	gdl = rowText(gdl, context, right - textWidth(num), num, colour);
	return rowTrophy(gdl, context, right - 28 - TROPHY, points, colour);
}

Gfx *stealthRowRender(Gfx *gdl, struct menurendercontext *context, u32 colour)
{
	static char line[32];
	struct menuitem *item = context->item;
	s32 right = context->x + context->width - 10;
	s32 d = rowDifficulty(item);
	s32 points, secs;

	if (item->handler == stealthHandleHeaderRow) {
		gdl = rowText(gdl, context, right - textWidth("Time"), "Time", colour);
		return rowText(gdl, context, right - 100 + 6, "Stealth", colour);
	}
	if (d >= 0) {
		u32 best;

		if (g_MissionConfig.stageindex >= LEVELS || d >= DIFFS) {
			return gdl;
		}
		bestLoad();
		best = s_best[g_MissionConfig.stageindex][d];
		if (best == 0) {
			return rowText(gdl, context, right - textWidth("--:--"), "--:--", colour);
		}
		points = scorePoints(best);
		sprintf(line, "%d", points);
		gdl = rowText(gdl, context, right - 72 - textWidth(line), line, colour);
		gdl = rowTrophy(gdl, context, right - 68, points, colour);
		putTime(line, scoreSecs(best));
		return rowText(gdl, context, right - textWidth(line), line, colour);
	}
	if (item->handler == stealthHandleTimeRow) {
		formatTime(line, playerGetMissionTime(), TIMEPRECISION_SECONDS);
		return rowText(gdl, context, right - textWidth(line), line, colour);
	}
	if (!s_result) {
		return gdl;
	}
	if (item->handler == stealthHandleScoreRow) {
		return rowScore(gdl, context, right, s_resPoints, colour);
	}
	if (item->handler == stealthHandleBestTimeRow) {
		secs = s_diff < 3 ? g_GameFile.besttimes[s_level][s_diff] : 0;
		if (secs == 0 && s_best[s_level][s_diff] != 0) {    /* the game keeps none for Perfect Dark mode */
			secs = scoreSecs(s_best[s_level][s_diff]);
		}
		if (secs == 0) {
			return rowText(gdl, context, right - textWidth("--:--"), "--:--", colour);
		}
		formatTime(line, secs * 60, TIMEPRECISION_SECONDS);
		return rowText(gdl, context, right - textWidth(line), line, colour);
	}
	if (item->handler == stealthHandleBestScoreRow) {
		if (s_best[s_level][s_diff] == 0) {     /* (cheats on, no score yet) */
			return rowText(gdl, context, right - textWidth("--"), "--", colour);
		}
		gdl = rowScore(gdl, context, right, scorePoints(s_best[s_level][s_diff]), colour);
		if (s_newBest) {
			gdl = rowText(gdl, context, right - 46 - textWidth("New best"), "New best", 0xff403000 | (colour & 0xff));
		}
	}
	return gdl;
}

#ifdef PLATFORM_N64
/* a new agent starts with control style 1.2, the wide screen, no look-ahead and
 * no head roll; the clock is on the stealth counter */
void stealthDefaultSettings(struct gamefile *file)
{
	optionsSetControlMode(4, CONTROLMODE_12);   /* player 1's, as gamefileLoadDefaults has it */
	pakSetBitflag(GAMEFILEFLAG_P1_LOOKAHEAD, file->flags, false);
	pakSetBitflag(GAMEFILEFLAG_P1_HEADROLL, file->flags, false);
	pakSetBitflag(GAMEFILEFLAG_SCREENSIZE_WIDE, file->flags, true);
	pakSetBitflag(GAMEFILEFLAG_SCREENSIZE_CINEMA, file->flags, false);
}
#endif

#endif /* PD_STEALTH */
