# Adding your own Navi hints and comments

A step-by-step guide for players. No programming needed: Navi's hints and comments are plain text files you can
edit in Notepad. (The full reference with every option is [NAVI.md](NAVI.md).)

- A **hint** is what Navi says when you press **D-pad right**. It shows in her text window and can depend on where
  you are, which quest you're on, the time of day, and more.
- A **comment** is a short line she says by herself in a little speech balloon when something happens (a fight, a
  dragon, a new place, rain...). Comments never stop the game.

---

## 1. Find the folder

The files live in `SKSE\Plugins\OoTBridgeNaviHints\` inside the OoT Bridge mod:

- **Mod Organizer 2:** right-click the OoT Bridge mod > *Open in Explorer*, then go to `SKSE\Plugins\OoTBridgeNaviHints\`.
- **Vortex / manual install:** `<Skyrim Special Edition>\Data\SKSE\Plugins\OoTBridgeNaviHints\`.

You'll see the files that come with the mod:

| File | What's in it |
|---|---|
| `00_General.json` | Tips Navi can give anywhere, and hints for kinds of places (any dungeon, any inn...) |
| `05_Comments.json` | Her little comments |
| `10_Skyrim.json` | Hints for Skyrim's holds, cities and dungeons |
| `15_SkyrimQuests.json` | Hints for Skyrim's quests, step by step |
| `20_Dawnguard.json`, `30_Dragonborn.json` | The DLCs |
| `_Template.json.example` | A template to copy |

Every file ending in `.json` in this folder is loaded, in name order.

## 2. Make your own file

**Don't edit the files that come with the mod.** An update would overwrite your changes. Make your own file instead:

1. In that folder, make a new text file and name it `90_MyHints.json`. Any name works, as long as it ends in `.json`.
   Starting it with a number higher than the mod's own files (90, 95...) lets yours win if you change one of theirs.
   (In Explorer, turn on *View > File name extensions* so it doesn't become `90_MyHints.json.txt`.)
2. Open it in Notepad (or Notepad++ / VS Code, which colour the text and show mistakes).
3. Paste this in and save:

```json
{
  "hints": [
    {
      "id": "my.first",
      "text": "Hey, Link! This is my very own hint!"
    }
  ],
  "comments": [
  ]
}
```

4. In game, while following, press **D-pad right** a few times. Navi will say your hint among her others.
   You don't need to restart Skyrim: the files are read again whenever they change, so just save and press again.

## 3. The few rules of the file

The file is JSON. It's strict about punctuation, so if Navi stops saying your hints, check these first:

- Text goes in **double quotes**: `"text": "Hello!"`. A quote inside the text is written `\"`.
- Entries in a list are separated by **commas**, and there's **no comma after the last one**.
- Every `{` needs its `}` and every `[` needs its `]`.
- Lines starting with `//` are notes for yourself. Navi ignores them.
- Save the file as **UTF-8** (Notepad's default).

If a file has a mistake, Navi skips the whole file, and the SKSE log says where (see [step 11](#11-if-something-doesnt-work)).

## 4. A hint for one place

Add a `"location"` with the place's in-game name:

```json
{ "id": "my.riverwood", "location": "Riverwood", "text": "Riverwood! I wonder if Alvor has work for us." }
```

A location also counts everything **inside** it. A hint for `"Whiterun"` also shows inside Dragonsreach and the
Bannered Mare. When several hints fit, the most specific comes first (Dragonsreach's own hint before Whiterun's).

**Several lines:** give `"text"` a list. Each press of D-pad right gives the next one:

```json
{ "id": "my.whiterun", "location": "Whiterun",
  "text": ["First thing she says.", "Press again for this one.", "And then this one."] }
```

**Names that repeat, other languages, mod places:** some names are used twice ("Whiterun" is both the city and the
hold), and names change with the game's language. The sure way is the place's ID, written `"Plugin.esp|0x123456"`
(see the next step to find it):

```json
{ "id": "my.bleakfalls", "location": "Skyrim.esm|0x018EE9", "text": "Bleak Falls Barrow, by its ID." }
```

## 5. Find a place's name and ID

1. Open `OoTBridgeSkyrim.ini` (in `SKSE\Plugins\` of the OoT Bridge mod), find `NaviHintDebug=0` under `[Navi]`, and
   change it to `NaviHintDebug=2`. Save, then start Skyrim (the INI is read at startup).
2. Go to the place and press **D-pad right**. Instead of a hint, Navi tells you where you are, for example:

   `location "Bleak Falls Barrow" Skyrim.esm|0x018EE9 [LocTypeDungeon,LocTypeDraugrCrypt] < location "Falkreath" ...`

   You get the place's name, its ID (`Skyrim.esm|0x018EE9`), its kind (`LocTypeDungeon`...) and the bigger places
   it sits in (`< ...`).
3. The same line goes into the SKSE log, so you can copy it from there:
   `Documents\My Games\Skyrim Special Edition\SKSE\OoTBridgeSkyrim.log` (search for `navi hints: here`).
4. Set `NaviHintDebug` back to `0` when you're done (`1` only writes the log line and keeps her normal hints).

This works for places added by other mods too. Their ID starts with their own plugin name, e.g.
`"Beyond Skyrim - Bruma.esm|0x00ABCD"`. Load order doesn't matter.

## 6. A hint for every place of a kind

Use `"keyword"` with a place's kind. It works for **every** place of that kind, including ones added by other mods,
because mods use the same kinds:

```json
{ "id": "my.anyinn", "keyword": "LocTypeInn", "text": "Let's rest here. A good night's sleep helps!" }
```

Common kinds: `LocTypeCity`, `LocTypeTown`, `LocTypeSettlement`, `LocTypeInn`, `LocTypeStore`, `LocTypeTemple`,
`LocTypeCastle`, `LocTypePlayerHouse`, `LocTypeFarm`, `LocTypeMine`, `LocTypeDungeon`, `LocTypeDraugrCrypt`,
`LocTypeDwarvenAutomatons`, `LocTypeFalmerHive`, `LocTypeVampireLair`, `LocTypeWarlockLair`, `LocTypeBanditCamp`,
`LocTypeForswornCamp`, `LocTypeHagravenNest`, `LocTypeDragonLair`, `LocTypeDragonPriestLair`, `LocTypeGiantCamp`,
`LocTypeAnimalDen`, `LocTypeOrcStronghold`, `LocTypeMilitaryFort`, `LocTypeShipwreck`, `LocTypeJail`.
[Step 5](#5-find-a-places-name-and-id) shows a place's kinds in square brackets.

## 7. More conditions

Add any of these to a hint (or a comment). All the ones you add must be true:

| Add | It shows only... |
|---|---|
| `"time": "night"` or `"day"` | at night (20:00 to 06:00) or by day |
| `"age": "child"` or `"adult"` | while OoT Link is a child / an adult |
| `"interior": true` or `false` | indoors / outdoors |
| `"combat": true` | during a fight (these hints come first) |
| `"minLevel": 10`, `"maxLevel": 20` | at those character levels |
| `"cell": "..."` | in one exact room or cell (more exact than a location) |
| `"priority": 100` | higher = earlier in her list; negative = later |

Lists mean "any of these": `"location": ["Riverwood", "Whiterun"]`.

```json
{ "id": "my.whiterun.night", "location": "Whiterun", "time": "night",
  "text": "Whiterun is so quiet at night... Most shops are closed." }
```

## 8. Hints for a quest

**While a quest is running:** give it the quest's ID (or its editor ID):

```json
{ "id": "my.bleakfalls.quest", "quest": "Skyrim.esm|0x0D0800",
  "text": "The Dragonstone is waiting in Bleak Falls Barrow!" }
```

**For one step of a quest:** add `minStage` / `maxStage`. The hint only shows while the quest's current stage is
in that range:

```json
{ "id": "my.mq103.go",   "quest": { "id": "Skyrim.esm|0x0D0800", "minStage": 50, "maxStage": 79 },  "text": "Go get it!" },
{ "id": "my.mq103.back", "quest": { "id": "Skyrim.esm|0x0D0800", "minStage": 80, "maxStage": 189 }, "text": "Bring it back!" }
```

**Finding a quest's ID and stages:** open the plugin in [xEdit](https://www.nexusmods.com/skyrimspecialedition/mods/164)
(SSEEdit), find the quest under *Quest*, and look at its FormID and its *Stages*. The stages that write a journal
entry are the best places to start a new hint. Make each hint run from one of them up to just before the next.
(The FormID's first two digits are the load order. Leave them out: `0x010D0800` in xEdit is `Skyrim.esm|0x0D0800`.)

You can also add `"completed": true` for a hint after a quest is finished, or `"running": false` for while it isn't running (before it starts or after it ends).

The quest you **track** in your journal also gets an automatic hint (its objective and which way its marker is),
so you only need these for extra advice.

## 9. Your own comments

Comments go in the `"comments"` list. Each needs an `"event"`, what makes Navi say it:

| Event | When |
|---|---|
| `enterLocation` | Link walks into a place (once per place each session; give it a `location` or `keyword`) |
| `combat` | a fight starts |
| `lockOn` | you Z-target someone new |
| `kill` | the enemy you Z-targeted dies |
| `lowHealth` | your health drops under a quarter |
| `night` / `dawn` | night falls / the sun comes up, while outdoors |
| `weather` | the weather turns: add `"weather": "rain"`, `"snow"`, `"cloudy"` or `"clear"` |
| `levelUp` | you level up |
| `idle` | Link stands still for a while (`"idleSeconds": 60`, default 120) |
| `swim` | Link starts swimming |

```json
"comments": [
  { "id": "my.c.markarth", "event": "enterLocation", "location": "Markarth", "text": "Whoa, the whole city is stone!" },
  { "id": "my.c.storm", "event": "weather", "weather": "rain", "text": ["Rain again?", "I'm getting soaked!"] },
  { "id": "my.c.wolf", "event": "lockOn", "targetRace": "WolfRace", "text": "A wolf! Watch out for its pack!" }
]
```

With a list of texts she picks one at random. Comments can use every condition from [step 7](#7-more-conditions)
too, plus these:

| Add | What it does |
|---|---|
| `"chance": 0.5` | says it only half the time (0 to 1) |
| `"cooldown": 600` | at least this many seconds before she says this one again (default 300) |
| `"targetRace": "TrollRace"` | `lockOn` / `kill`: only for this race (its editor ID, from xEdit's *Race* list) |
| `"targetKeyword": "ActorTypeDragon"` | `lockOn` / `kill`: only for creatures with this keyword (`ActorTypeUndead`, `ActorTypeDwarven`, `Vampire`...) |
| `"targetHostile": true` | `lockOn` / `kill`: only enemies (`false`: only friendly people) |

Keep comments short (one line). The balloon is small and fades after a few seconds. She waits at least 20 seconds
between two comments (`NaviCommentGap` in the INI).

## 10. Change or remove one of Navi's own

Every hint and comment has an `"id"`. If your file has one with the **same id**, yours replaces it (your file has to
sort after theirs, which is why it starts with `90_`). To silence one completely:

```json
{ "id": "c.idle", "disable": true }
```

Put it in `"hints"` for a hint or `"comments"` for a comment. The ids are in the mod's own files.

**Her voice:** add `"voice"` to pick what she says first:
`Attention` (Hey! / Listen!), `TalkToLink`, `TalkPositive`, `Think`, `Notice`, `Discover`, `Greeting`, `QuestionS`,
`EncourageS`, `SurpriseS`, `Happy`, `Ease`, `TalkEnd`, `SE_Navi_Emote00` (a soft chime), or `"none"`.
Hints always start with "Hey!" or "Listen!" unless `NaviHintVoice` in the INI is emptied. Comments use their own voice.

**Fill-ins:** `{player}` becomes your character's name, `{location}` the current place, `{hold}` the hold.

## 11. If something doesn't work

Open `Documents\My Games\Skyrim Special Edition\SKSE\OoTBridgeSkyrim.log` and search for `navi hints`:

| The log says | What to do |
|---|---|
| `90_MyHints.json: 3 hints, 1 comments` | Loaded fine. |
| `... not loaded: JSON error near line 12` | A punctuation mistake around that line ([step 3](#3-the-few-rules-of-the-file)). Often a missing or extra comma. |
| `unknown key "locaton"` | A typo in an option's name. |
| `has no text (skipped)` | The entry has no `"text"`. |
| `comment "..." has no "event"` | A comment needs an `"event"`. |
| `(N refs to plugins not loaded)` | An ID names a plugin you don't have, so those hints never show. That's fine for DLC files. |

**Still no hint?** Check that you're following (D-pad right only works while following) and that nothing else
matches better. Press D-pad right a few more times, since she goes through all fitting hints in order. With
`NaviHintDebug=1` the log names each hint she picks and the file it came from. Check the place name with
[step 5](#5-find-a-places-name-and-id).

**Checking a file before playing** (optional, needs Python): `tools/check_navi_hints.py` in the bridge's source
checks every file for mistakes, and with `--skyrim-data "<Skyrim>\Data"` it also checks that every ID really is a
place or quest in that plugin.

## 12. Hints for your own mod

If you make a location or quest mod, ship a file with it. Put it in your mod at
`SKSE\Plugins\OoTBridgeNaviHints\YourModName.json`. Mod managers merge the folders, so it sits beside the bridge's
files, and Navi gives your hints whenever your mod is installed. Use `"YourMod.esp|0x......"` IDs so they work in
any load order. Without the OoT Bridge, the file simply does nothing.
