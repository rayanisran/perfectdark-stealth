# Perfect Dark Stealth

Finish any mission, on any difficulty, without being seen.

1. You start with **1000 points**.
2. Every 1/60 second an enemy sees you costs **1 point**. Several enemies at once cost the same as one.
3. At **0** the mission fails.

The counter's colour:

- **White**: nobody has noticed you.
- **Yellow**: you're out of sight, but an enemy is still looking for you.
- **Red**: someone sees you, and you're losing points.

Cameras and autoguns count. Unarmed people, your allies and guards fooled by a disguise don't.

Your best score and time for each mission and difficulty are on the difficulty page. All missions are open from the start, the special ones too.

| Trophy | Points left |
|---|---|
| Platinum | 1000 |
| Gold | 800 |
| Silver | 500 |
| Bronze | any |

## Build on Linux

You need your own Perfect Dark US V1.1 ROM (.z64).

```
bash stealth/linux.sh path/to/your-rom.z64
```

That makes both versions:

- **N64**: `Perfect Dark Stealth.z64`, ready for a flash cart. It needs the Expansion Pak. Scores are saved in its 16K EEPROM.
- **PC**: start it with `bash stealth/play.sh`.

Add `n64` or `pc` at the end to build only one. If something is missing, it tells you what to install.
