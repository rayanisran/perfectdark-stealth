"""Puts Stealth's calls into the game's source (src/game/*.c).

The PC port and the original decompilation (the N64 ROM) have the same code
around every place, so one script serves both trees.

    python stealth/hooks.py TREE [--n64]
"""
import re
import sys
from pathlib import Path

ON, OFF = "#ifdef PD_STEALTH\n", "#endif\n"


def after(anchor, code):
    return anchor, lambda m: m.group(0) + ON + code + OFF


def before(anchor, code):
    return anchor, lambda m: ON + code + OFF + m.group(0)


def without(anchor):
    return anchor, lambda m: "#ifndef PD_STEALTH\n" + m.group(0) + OFF


def instead(anchor, code):
    return anchor, lambda m: ON + code + "#else\n" + m.group(0) + OFF


def line(text):
    return r"^" + re.escape(text) + r"[^\n]*\n"


def func(signature):
    """the opening of a function, up to its first statement's blank line"""
    return r"^" + re.escape(signature) + r"\n\{\n"


def item(kind, param, flags, *rest):
    """a menu item, as the sources lay it out"""
    return r"^\t\{\n\t\tMENUITEMTYPE_" + kind + r",\n\t\t" + param + r",\n\t\t" + flags + r",\n" + "".join(
        r"\t\t" + r + r"[^\n]*\n" for r in rest) + r"\t\},\n"


def row(kind, param, flags, left, handler):
    return (f"\t{{\n\t\tMENUITEMTYPE_{kind},\n\t\t{param},\n\t\t{flags},\n\t\t{left},\n\t\t0,\n\t\t{handler},\n\t}},\n")


INCLUDE = after(line('#include "types.h"'), '#include "game/stealth.h"\n')

HOOKS = {
    "lv.c": [
        INCLUDE,
        before(line("	setupLoadFiles(stagenum);"), "\tstealthStageLoad(stagenum);\n"),
        after(r"^\tlvCheckPauseStateChanged\(\);\n", "\tstealthTick();\n"),
        after(r"^\tgDPSetScissor\(gdl\+\+, G_SC_NON_INTERLACE, 0, 0, viGetWidth\(\), viGetHeight\(\)\);\n"
              r"(?=\n#if(?:n?def PLATFORM_N64| VERSION < VERSION_NTSC_1_0)\n)", "\tgdl = stealthRender(gdl);\n"),
    ],
    "propobj.c": [
        INCLUDE,
        after(line("		obj->flags |= OBJFLAG_CAMERA_BONDINVIEW;"), "\t\tstealthSeen(STEALTH_BY_CAMERA, playerprop);\n"),
        after(line("					obj->flags |= OBJFLAG_AUTOGUN_SEENTARGET;"), "\t\t\t\t\tstealthSeen(STEALTH_BY_TURRET, target);\n"),
        before(line("	if ((chopper->targetvisible && dist < 2000000.0f) || chopper->path == NULL) {"),
               "\tstealthChopper(chopper, targetprop);\n"),
    ],
    "objectives.c": [
        INCLUDE,
        before(r"(?<=^bool objectiveIsAllComplete\(void\)\n\{\n\ts32 i;\n\n)",
               "\tif (stealthDetected()) {\n\t\treturn false;   /* the points ran out */\n\t}\n"
               "#ifdef STEALTH_TESTS\n\tif (stealthTestWin()) {\n\t\treturn true;\n\t}\n#endif\n"),
    ],
    "endscreen.c": [
        INCLUDE,
        before(r"^\tif \(objectiveIsAllComplete\(\) == false\) \{\n(?=\t\treturn langGet\(L_OPTIONS_293\))",
               "\tif (stealthDetected()) {\n\t\treturn \"Detected\\n\";\n\t}\n"),
        instead(r"(?<=\t\t\(uintptr_t\)&endscreenMenuTextMissionStatus,\n)\t\tNULL,\n", "\t\tstealthHandleStatusRow,\n"),
        # Mission Time and Best Time, then the two stealth scores in Target Time's place
        instead(item("LABEL", "0", "MENUITEMFLAG_LABEL_CUSTOMCOLOUR", "L_OPTIONS_280,",
                     r"\(uintptr_t\)&endscreenMenuTextMissionTime,", "endscreenHandleCheatInfo,"),
                row("LABEL", 0, "MENUITEMFLAG_LABEL_HASRIGHTTEXT", "L_OPTIONS_280", "stealthHandleTimeRow")
                + row("LABEL", 0, "MENUITEMFLAG_LABEL_HASRIGHTTEXT", "(uintptr_t)&stealthTextBestTime", "stealthHandleBestTimeRow")),
        instead(item("LABEL", "1", "MENUITEMFLAG_LABEL_CUSTOMCOLOUR", "L_MPWEAPONS_242,",
                     r"\(uintptr_t\)&endscreenMenuTextTargetTime,", "endscreenHandleCheatInfo,"),
                row("LABEL", 0, "MENUITEMFLAG_LABEL_HASRIGHTTEXT", "(uintptr_t)&stealthTextScore", "stealthHandleScoreRow")
                + row("LABEL", 0, "MENUITEMFLAG_LABEL_HASRIGHTTEXT", "(uintptr_t)&stealthTextBestScore", "stealthHandleBestScoreRow")),
        # no "New Cheat Available" rows, and the shots are always all there
        after(r"^\tif \(operation == MENUOP_CHECKHIDDEN\) \{\n(?=\t\tif \(item->param == 1\) \{ // target time)",
              "\t\treturn item->param == 2 || item->param == 3 || item->param == 5;\n"),
        before(line("		// Push the endscreen"), "\t\tstealthStageFinished();\n\n"),
    ],
    "mainmenu.c": [
        INCLUDE,
        # every mission and difficulty is open
        before(r"(?<=^bool isStageDifficultyUnlocked\(s32 stageindex, s32 difficulty\)\n\{\n\ts32 s;\n\ts32 d;\n\n)",
               "\tif (true) {\n\t\treturn true;   /* everything is open */\n\t}\n"),
        before(r"(?<=^s32 getNumUnlockedSpecialStages\(void\)\n\{\n\ts32 count = 0;\n\ts32 offsetforduel = 1;\n\ts32 i;\n\n)",
               "\tif (true) {\n\t\treturn g_MissionConfig.iscoop || g_MissionConfig.isanti ? 3 : 4;\n\t}\n"),
        before(r"^\tif \(next > value\) \{\n", "\tnext = 3;\n"),
        without(r"^\t\t\tif \(!stageiscomplete\) \{\n\t\t\t\tbreak;\n\t\t\t\}\n"),
        without(r"^\tcase MENUOP_CHECKHIDDEN:\n\t\tif \(g_GameFile\.besttimes\[SOLOSTAGEINDEX_SKEDARRUINS\]\[DIFF_PA\] == 0\) \{\n"
                r"\t\t\treturn true;\n\t\t\}\n"),
        # the difficulty page: points, trophy and time
        instead(item("LABEL", "0", r"MENUITEMFLAG_00000002 \| MENUITEMFLAG_LESSLEFTPADDING", "L_OPTIONS_249,", "L_OPTIONS_250,", "NULL,")
                + r"(?=\t\{\n\t\tMENUITEMTYPE_SELECTABLE,\n\t\t0,\n\t\t0,\n\t\tL_OPTIONS_251,[^\n]*\n\t\t\(uintptr_t\)&soloMenuTextBestTime)",
                row("LABEL", 0, "MENUITEMFLAG_00000002 | MENUITEMFLAG_LESSLEFTPADDING | MENUITEMFLAG_LABEL_HASRIGHTTEXT",
                    "L_OPTIONS_249", "stealthHandleHeaderRow")),
        *[instead(item("SELECTABLE", str(d), "0", f"L_OPTIONS_25{d + 1},", r"\(uintptr_t\)&soloMenuTextBestTime,", "menuhandlerSoloDifficulty,"),
                  row("SELECTABLE", d, "MENUITEMFLAG_LABEL_HASRIGHTTEXT", f"L_OPTIONS_25{d + 1}", "menuhandlerSoloDifficulty"))
          for d in range(3)],
    ],
    "menu.c": [
        INCLUDE,
        before(r"^\t\tif \(item->flags & MENUITEMFLAG_BIGFONT\) \{\n\t\t\t[^\n]*\d+;\n", "\t\t*width += stealthRowWidth(item);\n\n"),
    ],
    "menuitem.c": [
        INCLUDE,
        before(r"^\tgdl = text0f153780\(gdl\);\n(?=\n\tif \(menudfc\) \{\n\t\tif \(context->width \+ 200 < menudfc->unk04 \* 300"
               r"(?:(?!^\}).*\n)+?^\tif \(context->item->flags & MENUITEMFLAG_LIST_CUSTOMRENDER\))", "\tgdl = stealthRowRender(gdl, context, colour1);\n"),
        before(r"^\treturn text0f153780\(gdl\);\n(?=\}\n\n(?:[^\n]*\n)??bool menuitemSelectableTick)", "\tgdl = stealthRowRender(gdl, context, rightcolour);\n"),
    ],
}
N64 = {
    "gamefile.c": [
        INCLUDE,
        before(r"^\tgamefileApplyOptions\(file\);\n(?=\}\n)", "\tstealthDefaultSettings(file);\n\n"),
    ],
}


def main():
    tree, n64 = Path(sys.argv[1]), "--n64" in sys.argv
    for name, hooks in {**HOOKS, **(N64 if n64 else {})}.items():
        path = tree / "src/game" / name
        raw = path.read_bytes()
        crlf = b"\r\n" in raw
        src = raw.decode("utf-8", "surrogateescape").replace("\r\n", "\n")
        if "PD_STEALTH" in src:
            sys.exit(f"{path}: already hooked")
        for anchor, put in hooks:
            src, n = re.subn(anchor, put, src, flags=re.M)
            if n != 1:
                sys.exit(f"{path}: {n} places match {anchor!r}, want 1")
        path.write_bytes(src.replace("\n", "\r\n" if crlf else "\n").encode("utf-8", "surrogateescape"))
    print("hooks in place")


main()
