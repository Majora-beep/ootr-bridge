# Navi's hints

> **Just want to add your own hints or comments?** Start with the step-by-step [player guide](NAVI_GUIDE.md).
> This page is the full reference.

Press **D-pad right** while following and Navi darts in front of Link, calls out with her remake voice ("Hey!",
"Listen!") and gives a hint for where Link is, in the remake's talk window with her name tag. Press again while it types
to show the page at once (or turn to the next page). Once the last page is shown, a press closes the window (it also
fades out by itself), and the press after that gives her next hint for the same place. She works through them from the
most specific to the most general and then starts over.

When Link walks into a place with an unread hint marked `"alert"`, Navi calls out once, pulses green, and the remake's
HUD Navi icon (glowing, rays turning, with a ▸ for the D-pad) shows at the bottom right until you press the button,
like OoT's C-up Navi. Her hint window carries the same icon where a speaker's name tag goes
(`textures\oot\hud\navi_icon.dds`, `tools/make_navi_icon.py`).

## The quest you're tracking

Her first hint is the quest you track in the journal (`NaviQuestHints=1`). This works for any quest, mods' too, because
the text comes from the quest's own shown objective, and she tells you which way its quest marker is:

> Listen, Link! For "Bleak Falls Barrow": Retrieve the Dragonstone. It's in Bleak Falls Barrow, south-west of here,
> about 1.3 kilometers away!

- The quest is the one marked active in the journal whose objective showed up last. Each of its shown objectives is
  one hint (press again for the next).
- Indoors, or when the marker is inside somewhere, she names the place ("It's in Dragonsreach.") or points at that
  place's door on the world map.
- **In a dungeon** (a location with `LocTypeDungeon`), the dungeon's own hints come first (its puzzles), then the quest.
  In a fight, combat hints come first.
- The hint files' own hints for that quest (`"quest": ...`) come right after it.
- The wording is the `"questLog"` object at the top of `00_General.json` (a later file can override any of its keys).

Code: `bridge/skyrim-adapter/src/navi_hints.inl`. Settings: `[Navi]` in `OoTBridgeSkyrim.ini`. Voice clips:
`tools/make_navi_sounds.py` (from your romfs, into `mod/sound/oot/navi`). Lint: `tools/check_navi_hints.py`.

## Her little comments

Like in the remake, Navi now and then says a short line in her speech balloon (the remake's `BalloonWindowNavi` with
its glowing edge) floating just above her, tail pointing at her, when something happens: a fight starts, you Z-target
a dragon or a troll, an enemy falls, your hearts run low, you walk into a city, inn, crypt or Dwemer ruin, night falls,
it starts raining, you level up, you stand around for two minutes, you jump in the water. The balloon takes no
button, nothing pauses, and it fades out after a few seconds. Only while following, and never over a menu, the
dialogue window or her hint window.

They're data too: a `"comments"` list in any hint file (`05_Comments.json` has 48). Each needs an `"event"`:

| Event | When | Extra keys |
|---|---|---|
| `enterLocation` | Link walks into a location (once per location and comment each session) | give it a `location` / `keyword` |
| `combat` | a fight starts | |
| `lockOn` | Z-targeting picks a new target | `targetKeyword`, `targetRace`, `targetHostile` |
| `kill` | the last Z-targeted enemy dies | the same |
| `lowHealth` | health drops under a quarter | |
| `night` / `dawn` | 20:00 / 06:00 pass while outdoors | |
| `weather` | the weather turns | `weather`: `rain`, `snow`, `cloudy`, `clear` |
| `levelUp` | a new level | |
| `idle` | Link stands still | `idleSeconds` (default 120) |
| `swim` | Link starts swimming | |

Plus `chance` (0-1), `cooldown` (seconds, default 300), `voice` (default `SE_Navi_Emote00`, a soft chime) and every
condition a hint can have. When several fit, the most specific wins. INI `[Navi]`: `NaviComments`, `NaviCommentGap`
(seconds between any two, default 20), `NaviCommentScale`, `NaviCommentFill`. Art: `tools/make_navi_balloon.py` ->
`textures\oot\hud\navi_balloon.dds`. Code: `src/navi_comments.inl`.

## Where the hints live

Every `*.json` file in `Data\SKSE\Plugins\OoTBridgeNaviHints\` is loaded, in file-name order. A file is re-read when it
changes, so an edit shows on the next press without restarting Skyrim. The base set:

| File | What |
|---|---|
| `05_Comments.json` | Her little comments (see above) |
| `00_General.json` | Tips she can give anywhere, situation hints (combat, night, child Link), and hints **by location keyword** |
| `10_Skyrim.json` | Holds, cities and towns, rooms inside them, notable dungeons |
| `15_SkyrimQuests.json` | Stage-by-stage hints for the main quest, the Companions, the College, the Thieves Guild and the Dark Brotherhood (147 hints, 54 quests) |
| `20_Dawnguard.json` | Dawnguard places and quests (never shown without Dawnguard.esm) |
| `30_Dragonborn.json` | Solstheim (never shown without Dragonborn.esm) |
| `40_RelicsOfHyrule.json` | Relics of Hyrule: its temples, grottos, Lorule and the Ruptured Towers, its Blocks of Time, the vanilla dungeons where it hides relics (from its "Relic Locations" books), comments for its places and creatures. Skipped whole without `RelicsofHyruleDragonborn.esp` (`"requires"`) |
| `_Template.json.example` | A commented template for your own file |

**Location mods:** location keywords (`LocTypeDungeon`, `LocTypeDraugrCrypt`, `LocTypeCity`, ...) come from
Skyrim.esm and mods reuse them for their own places. So a new mod's crypt, town or inn already gets the general hints
for its kind. To give a mod's places their own hints, add a file such as `50_MyMod.json`, either yourself or shipped
with the mod. Nothing else needs to change.

**A file for a mod:** a top-level `"requires": "TheMod.esp"` (or a list) skips the whole file when that plugin isn't loaded. Use it when the file also names vanilla places (`Skyrim.esm|0x...`) that should only get these hints with the mod.

**Overriding without editing:** a hint with the same `"id"` as an earlier one replaces it, so a file that sorts later
wins. `{"id": "general.night", "disable": true}` removes a hint.

## Format

JSON, with `//` and `/* */` comments allowed:

```json
{
  "hints": [
    {
      "id": "town.riverwood",
      "location": "Skyrim.esm|0x013163",
      "alert": true,
      "voice": "Attention",
      "text": [
        "Riverwood! It's a quiet little village.",
        "See that old barrow up on the mountain? That's Bleak Falls Barrow..."
      ]
    }
  ]
}
```

### Naming a form

`location`, `cell`, `worldspace` and `quest` take any of these:

- `"Plugin.esp|0x123456"` is the plugin and the form ID as xEdit shows it. The load-order byte is ignored, and light
  plugins (ESL/ESPFE) work. This is the reliable choice. If the plugin isn't loaded, the hint never shows.
- An **editor ID**: `"WhiterunLocation"`. Skyrim keeps editor IDs only for some form types (cells, worldspaces,
  keywords, quests). Locations need powerofthree's Tweaks for this.
- The **in-game name**: `"Riverwood"`. This depends on the game's language. Names can also repeat: "Whiterun" is both
  the hold and the city, and then either of them matches.

### Where (all the ones given must match; a list means any of them)

| Key | Matches |
|---|---|
| `location` | The player's current location **or any location it sits inside** (Dragonsreach is inside Whiterun, which is inside Whiterun Hold). A closer match counts as more specific. |
| `keyword` | A keyword (editor ID) on the current location or a parent, e.g. `LocTypeDungeon`, `LocTypeInn` |
| `cell` | The player's cell (interior cells especially) |
| `worldspace` | The worldspace, e.g. `Tamriel`, `DLC2SolstheimWorld` |
| `interior` | `true` indoors, `false` outdoors |

A hint with none of these applies everywhere.

### When

| Key | Value |
|---|---|
| `quest` | A quest that must be running, written as a string. With `minStage` / `maxStage` the hint holds only for those stages of the running quest (its current stage, as the journal shows it); add `"completed": true` to match a finished quest instead. Or an object `{"id": ..., "running": true/false, "completed": true/false, "minStage": n, "maxStage": n}`. Or a list of these, all of which must hold. |
| `age` | `"child"` or `"adult"` (OoT Link's age) |
| `time` | `"day"` (06:00 to 20:00) or `"night"` |
| `combat` | `true` while the player is in combat (these hints go first), `false` otherwise |
| `minLevel`, `maxLevel` | The player's level |

### Other keys

| Key | |
|---|---|
| `id` | A unique name. It is used for overriding and for alerts, and is logged on each press. |
| `text` | One string or a list. Each entry is one hint (one press). `{player}`, `{location}` and `{hold}` are filled in. `\n` breaks a line. Each page holds 3 lines, about 140 letters, and longer text turns pages by itself. |
| `voice` | Only used when `NaviHintVoice` in the INI is empty (by default every request says "Hey!" or "Listen!"). Her clip group: `Attention`, `TalkToLink`, `TalkPositive`, `Think`, `Notice`, `Discover`, `Greeting`, `QuestionS`, `EncourageS`, `SurpriseS`, `Happy`, `Ease`, `TalkEnd`. Or an exact clip (`Think02`), or `none`. The default is `Attention`. |
| `alert` | `true`: she calls out when Link walks in while the hint is unread |
| `priority` | Added to the hint's score. The base set gives hold-wide hints `-450` so the town, dungeon or quest comes first. |

### Which hint comes first

Each fitting hint gets a score. The highest score is shown first, and later presses walk down the list:

| Match | Score |
|---|---|
| `cell` | 1000 |
| `location`, the current one | 800, minus 60 per level up the chain (at least 300) |
| `combat: true` | +400 |
| `keyword` | 250, minus 25 per level up (at least 120) |
| `quest` only | 200 (+150 when combined with a place; +50 more with a stage range) |
| `worldspace` | 100 |
| `interior` | 20 |
| Other conditions | +20 each, and +10 per extra place condition |

Then `priority` is added. Ties keep file order.

## Finding a place's ID

Set `NaviHintDebug=1` in `[Navi]` and press D-pad right somewhere. `OoTBridgeSkyrim.log` then gets a line like:

```
navi hints: here: location "Bleak Falls Barrow" Skyrim.esm|0x018EE9 [LocTypeDungeon,LocTypeDraugrCrypt,LocTypeClearable]
  < location "Falkreath" Skyrim.esm|0x01676F [LocTypeHold,LocTypeHoldMinor] < location "Tamriel" Skyrim.esm|0x0130FF;
  cell "<cell name>" <cell editor ID> Skyrim.esm|0x......; worldspace ...; interior
```

(It is one line in the log, wrapped here.)

`NaviHintDebug=2` shows the same text in Navi's window. Each press also logs which hint was picked, its score and its
file.

## Checking a file

```
python -I tools/check_navi_hints.py --skyrim-data "<Skyrim Special Edition>\Data" [--plugin-dir "<a mod's folder>"]
```

This checks the JSON, flags unknown keys (typos) and missing voices, and makes sure every `Plugin|0x...` names a real
location, quest, cell or worldspace in that plugin.

## Known limits

- D-pad right also reaches OoT, because the controller drives OoT while following. If the remake uses D-pad right for
  something, that happens too. `NaviHintButton` can move the hint to another button, or set `NaviHintKey` for a
  keyboard key.
- Names are matched in the game's language. Use `Plugin|0x...` refs for hints that should work in any language.
- `quest` checks the quest's state and current stage, not single objectives.
- Stage hints for the DLCs (Dawnguard, Dragonborn) aren't written yet; their files hold whole-quest hints.

## Writing stage hints

A quest's stages are in xEdit (the quest's Stages tab: each stage with a journal entry is a good start for a hint).
Make each hint cover from one journal stage up to just before the next one, e.g. for Bleak Falls Barrow:

```json
{ "id": "mq103.farengar", "quest": { "id": "Skyrim.esm|0x0D0800", "maxStage": 49 },  "text": "..." },
{ "id": "mq103.stone",    "quest": { "id": "Skyrim.esm|0x0D0800", "minStage": 50, "maxStage": 189 }, "text": "..." }
```


## Her light

Navi is drawn the way the remake draws her: a glowing fuzzy body in her colour, see-through wings glowing in their own
colours, her effect's inner and outer glow (the remake's noise textures, slowly churning) and a shadowless point light
that lights Link and the world round her, flickering on the remake's own curve (red over an enemy), and a fairy dust trail (`NaviDust`). `[LockOn]` in OoTBridgeSkyrim.ini: `NaviLight` (0 = no light), `NaviLightRadius` (Skyrim units, 70 = 1 m),
`NaviLightStrength`, `NaviGlow` (x the glow layers' brightness), `NaviPulse` (x her breathing flicker, 0 = steady).
Indoors she is dimmer and smaller: `NaviIndoorGlow`, `NaviIndoorLight`, `NaviIndoorRadius`, `NaviIndoorSize` (multipliers in interior cells).
The colours are `NaviColorIdle`, `NaviColorEnemy`, `NaviColorOther` and `NaviColorTalk`.
