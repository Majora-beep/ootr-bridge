"""The Zelda music for Skyrim (user, 2026-11-30: "feel free to use actual music tracks from OOT"; then the Breath of the
Wild and Tears of the Kingdom soundtracks they downloaded, "try and place the tracks appropriately"). Used by
tools/make_oot_audio.py, which writes the music types into OoTBridgeAudio.esp.

Sources (each optional except the remake; a track whose source is missing is left out of its pools):
  oot   the remake's own BGM: <game>/romfs/Sound/Resource/Stream/BGM_*.bwav, put together the way the remake plays
        them (its BGM graph, romfs/Sound/Bgm/bgm.Product.111.byml.zs: segments placed at their node's Duration so
        each one's tail overlaps the next, layered stems mixed, loops repeated, a fade at the end)
  botw  a folder of Breath of the Wild soundtrack files (.m4a / .opus / .mp3 / .flac / .wav), ootr_paths.json key
        "music_botw" (or --botw); tracks found by title ("Field - Day" matches "Field - Day (... OST) (...).opus")
  totk  the same for Tears of the Kingdom, key "music_totk" (or --totk)
Decoding the downloads needs ffmpeg: ootr_paths.json "ffmpeg", else ffmpeg on PATH, else MediaHuman Audio
Converter's copy. Encoding to xWMA (Skyrim's own music format) uses the Creation Kit's Tools\\Audio\\xwmaencode.exe
(ootr_paths.json "xwmaencode" to point elsewhere); without it the tracks ship as 16-bit WAV.

Every track is brought to the same loudness (-20 dBFS RMS over its loud parts, peaks kept under -0.5 dBFS), so the
remake's quiet stems, the soundtrack rips and Skyrim's own music sit together.
out: mod/music/oot/<track>.xwm (game-derived / the user's downloads: never committed), a manifest that skips tracks
     already built from the same recipe.
"""
from __future__ import annotations

import hashlib
import importlib.util
import json
import os
import random
import re
import shutil
import struct
import subprocess
import sys
import wave
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import oot_banc  # noqa: E402
import zstandard as zstd  # noqa: E402

_spec = importlib.util.spec_from_file_location("voices", ROOT / "tools" / "make_link_voices.py")
V = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(V)
_pspec = importlib.util.spec_from_file_location("ootr_paths", ROOT / "tools" / "ootr_paths.py")
P = importlib.util.module_from_spec(_pspec)
_pspec.loader.exec_module(P)

RATE = 48000
OUT = ROOT / "mod" / "music" / "oot"
CACHE = ROOT / "extracted" / "music"  # decoded PCM and the WAVs handed to the encoder (game-derived, ignored)
ANAM_DIR = "Data\\Music\\oot\\"  # Skyrim.esm names its music .wav and ships .xwm: the engine takes either
RECIPE_VERSION = 5
TARGET_RMS_DB = -20.0
# a looping piece is played this long, then faded (240 s made the remake's short loops repeat 4-6 times in a row:
# user, 2026-12-01, "overworld tracks seem repetitive")
LOOP_SECONDS = 150.0
FADE_SECONDS = 8.0

# ---------------------------------------------------------------------------------------------- the tracks
# name -> source. The remake's: ("loop", key) intro + loop body repeated; ("intro_loop", intro, key);
# ("seq", bgm, [keys]) segments chained as the remake's graph times them; ("field",) Hyrule Field's chain;
# ("graph", bgm) the remake's BGM graph played (layered dungeon pieces); ("once", key) a jingle as it is.
# The downloads: ("botw", title) / ("totk", title).
TRACKS: dict[str, tuple] = {
    # --- the remake (Ocarina of Time) ---
    "oot_field": ("field",),
    "oot_kokiri_day": ("seq", "BGM_KokiriForest", ["BGM_Kokiri_Daytime_Intro"] +
                       ["BGM_Kokiri_Daytime_01", "BGM_Kokiri_Daytime_02", "BGM_Kokiri_Daytime_03", "BGM_Kokiri_Daytime_04"] * 4),
    "oot_kokiri_night": ("seq", "BGM_KokiriForest", ["BGM_Kokiri_Night_Intro"] + ["BGM_Kokiri_Night_01", "BGM_Kokiri_Night_02"] * 6),
    "oot_kakariko_day": ("seq", "BGM_KakarikoVillage_Child",
                         [f"BGM_KakarikoVillage_Child_Daytime_0{i}" for i in (1, 2, 3, 4)] * 6),
    "oot_kakariko_night": ("seq", "BGM_KakarikoVillage_Child",
                           [f"BGM_KakarikoVillage_Child_Night_0{i}" for i in (1, 2, 3)] * 8),
    "oot_market_day": ("seq", "BGM_Market", ["BGM_Market_DayTime_Intro"] +
                       ["BGM_Market_DayTime_01", "BGM_Market_DayTime_02", "BGM_Market_DayTime_03"] * 5),
    "oot_market_evening": ("seq", "BGM_Market", ["BGM_Market_Evening_Intro"] +
                           [f"BGM_Market_Evening_0{i}" for i in (1, 2, 3, 4, 5)] * 4),
    "oot_gerudo_day": ("seq", "BGM_GerudoFortress", ["BGM_GerudoFortress_Daytime_Intro"] +
                       [f"BGM_GerudoFortress_Daytime_0{i}" for i in (1, 2, 3)] * 5),
    "oot_gerudo_night": ("seq", "BGM_GerudoFortress", ["BGM_GerudoFortress_Night_Intro"] +
                         [f"BGM_GerudoFortress_Night_0{i}" for i in (1, 2, 3)] * 5),
    "oot_lon_lon": ("loop", "BGM_LonLonRanch"),
    "oot_sacred_meadow": ("loop", "BGM_SacredForestMeadow"),
    "oot_goron_city": ("loop", "BGM_GoronCity"),
    "oot_zora_domain": ("loop", "BGM_ZoraDomain"),
    "oot_zora_frozen": ("loop", "BGM_ZoraDomain_Frozen"),
    "oot_hyrule_garden": ("loop", "BGM_HyruleGarden"),
    "oot_zelda_garden": ("loop", "BGM_ZeldaGarden"),
    "oot_temple_of_time": ("loop", "BGM_ShrineOfTime_Child"),
    "oot_house": ("loop", "BGM_House"),
    "oot_shop": ("loop", "BGM_Shop_Market"),
    "oot_windmill": ("loop", "BGM_WindmillHouse_Child"),  # the Song of Storms
    "oot_potion_shop": ("loop", "BGM_Drugstore"),
    "oot_fairy_fountain": ("loop", "BGM_GreatFairyFountain"),
    "oot_epona": ("loop", "BGM_Horse_MainLoop"),
    "oot_battle": ("loop", "BGM_EnemyBattle"),
    "oot_mini_boss": ("loop", "BGM_MiddleBoss"),
    "oot_boss": ("loop", "BGM_DungeonBoss"),
    "oot_ganondorf": ("loop", "BGM_DungeonBoss_Ganondorf"),
    "oot_forest_temple": ("loop", "BGM_ForestTemple"),
    "oot_water_temple": ("loop", "BGM_WaterTemple"),
    "oot_shadow_temple": ("loop", "BGM_ShadowTemple"),
    "oot_bottom_well": ("loop", "BGM_BottomOfTheWell"),
    "oot_ganon_castle": ("loop", "BGM_InsideGanonCastle"),
    "oot_spirit_temple": ("intro_loop", "BGM_SpiritTemple_Intro", "BGM_SpiritTemple_Loop"),
    "oot_jabu": ("intro_loop", "BGM_InsideJabuJabuBelly_Intro", "BGM_InsideJabuJabuBelly_Main"),
    "oot_dungeon": ("graph", "BGM_Dungeon"),  # Dodongo's Cavern and the other caves: the layered dungeon piece
    "oot_deku_tree": ("graph", "BGM_InsideTheDekuTree"),
    "oot_ice_cavern": ("graph", "BGM_IceCavern"),
    "oot_fire_temple": ("graph", "BGM_FireTemple"),
    "oot_heart_get": ("once", "BGM_HeartGet"),
    "oot_item_get": ("once", "BGM_ItemGet_Large"),
    "oot_medal_get": ("once", "BGM_MedalGet"),
    "oot_spirit_stone": ("once", "BGM_SpiritStoneGet"),
    "oot_game_over": ("once", "BGM_GameOver"),
    "oot_secret": ("once", "BGM_ReadRiddle"),
    # --- Breath of the Wild ---
    "botw_field_day": ("botw", "Field - Day"),
    "botw_field_night": ("botw", "Field - Night"),
    "botw_maze_forest": ("botw", "Maze Forest"),
    "botw_seaside": ("botw", "Seaside"),
    "botw_lurelin": ("botw", "Lurelin Village"),
    "botw_zora_night": ("botw", "Zora's Domain - Night"),
    "botw_mount_hylia": ("botw", "Mount Hylia"),
    "botw_death_mountain": ("botw", "Death Mountain"),
    "botw_goron_night": ("botw", "Goron City - Night"),
    "botw_gerudo_canyon": ("botw", "Gerudo Canyon"),
    "botw_gerudo_night": ("botw", "Gerudo Town - Night"),
    "botw_riding_day": ("botw", "Riding - Day"),
    "botw_riding_night": ("botw", "Riding - Night"),
    "botw_hateno": ("botw", "Hateno Village"),
    "botw_kakariko_night": ("botw", "Kakariko Village - Night"),
    "botw_tarrey": ("botw", "Tarrey Town"),
    "botw_rito_night": ("botw", "Rito Village - Night"),
    "botw_stables": ("botw", "Stables"),
    "botw_kilton": ("botw", "Kilton's Shop"),
    "botw_house": ("botw", "House Theme"),
    "botw_temple_of_time": ("botw", "Temple Of Time"),
    "botw_impa": ("botw", "Impa's Theme"),
    "botw_castle_interior": ("botw", "Hyrule Castle Interior"),
    "botw_shrine": ("botw", "Shrine"),
    "botw_cave": ("botw", "Cave Theme"),
    "botw_colosseum": ("botw", "Colosseum Ruins"),
    "botw_naboris": ("botw", "Vah Naboris Shrine A"),
    "botw_rudania": ("botw", "Vah Rudania Shrine A"),
    "botw_medoh": ("botw", "Vah Medoh Shrine A"),
    "botw_ruta": ("botw", "Vah Ruta Shrine A"),
    "botw_yiga": ("botw", "Yiga Clan Base"),
    "botw_field_battle": ("botw", "Field Battle"),
    "botw_shrine_battle": ("botw", "Shrine Battle"),
    "botw_hinox": ("botw", "Hinox Battle"),
    "botw_talus": ("botw", "Talus Battle"),
    "botw_guardian": ("botw", "Stationary Guardian Battle"),
    "botw_fairy_fountain": ("botw", "Great Fairy Fountain"),
    "botw_master_sword": ("botw", "Get Master Sword"),
    "botw_castle_town": ("botw", "Hyrule Castle Town"),  # the ruined town's piano
    "botw_lon_lon": ("botw", "Lon Lon Ranch"),           # the ruined ranch's piano
    "botw_deku_tree": ("botw", "The Great Deku Tree"),
    "botw_sheikah_tower": ("botw", "Sheikah Tower"),
    "botw_zora_day": ("botw", "Zora's Domain - Day"),
    # --- Tears of the Kingdom ---
    "totk_field_day": ("totk", "Field (Day)"),
    "totk_field_night": ("totk", "Field (Night)"),
    "totk_field_cold": ("totk", "Field (Freezing Cold)"),
    "totk_depths": ("totk", "Field (Depths)"),
    "totk_korok_day": ("totk", "Korok Forest (Day)"),
    "totk_korok_night": ("totk", "Korok Forest (Night)"),
    "totk_lurelin_day": ("totk", "Lurelin Village (Day)"),
    "totk_lurelin_night": ("totk", "Lurelin Village (Night)"),
    "totk_zora_night": ("totk", "Zora's Domain (Night)"),
    "totk_goron_night": ("totk", "Goron City (Night)"),
    "totk_gerudo_night": ("totk", "Gerudo Town (Night)"),
    "totk_ruins": ("totk", "Ruins"),
    "totk_riding_day": ("totk", "Riding (Day)"),
    "totk_riding_night": ("totk", "Riding (Night)"),
    "totk_hateno_day": ("totk", "Hateno Village (Day)"),
    "totk_hateno_night": ("totk", "Hateno Village (Night)"),
    "totk_kakariko_day": ("totk", "Kakariko Village (Day)"),
    "totk_kakariko_night": ("totk", "Kakariko Village (Night)"),
    "totk_rito_day": ("totk", "Rito Village (Day)"),
    "totk_stable": ("totk", "Stable"),
    "totk_stable_trotters": ("totk", "Stable (With Stable Trotters)"),
    "totk_house": ("totk", "House"),
    "totk_bistro": ("totk", "Bedrock Bistro"),
    "totk_temple_of_time": ("totk", "Temple of Time"),
    "totk_shrine": ("totk", "Shrine (Full)"),
    "totk_forgotten_temple": ("totk", "Forgotten Temple"),
    "totk_cave_day": ("totk", "Cave (Day)"),
    "totk_cave_night": ("totk", "Cave (Night)"),
    "totk_mine": ("totk", "Abandoned Mine"),
    "totk_spirit_temple": ("totk", "Spirit Temple"),
    "totk_labyrinth": ("totk", "Lomei Labyrinth (Ground)"),
    "totk_water_temple": ("totk", "Water Temple ~ The Great Wellspring of Hyrule (Full)"),
    "totk_yiga": ("totk", "Yiga Clan Hideout"),
    "totk_gloom": ("totk", "Gloom's Approach"),
    "totk_field_battle": ("totk", "Field Battle"),
    "totk_field_battle_fierce": ("totk", "Field Battle (Fierce)"),
    "totk_temple_battle": ("totk", "Battle (Temple)"),
    "totk_gleeok": ("totk", "Gleeok Battle (Full)"),  # the three-headed dragon: Skyrim's dragons
    "totk_boss_bokoblin": ("totk", "Boss Bokoblin Battle (Field)"),
    "totk_hinox": ("totk", "Hinox Battle"),
    "totk_fairy_fountain": ("totk", "Fairy Fountain"),
    "totk_heart_container": ("totk", "A Heart Container Appears"),
    "totk_field_heat": ("totk", "Field (Intense Heat)"),
    "totk_sky_high": ("totk", "Field (Sky) ~ High Altitude"),
    "totk_sky_low": ("totk", "Field (Sky) ~ Low Altitude"),
    "totk_light_dragon": ("totk", "Light Dragon"),
    "totk_lookout": ("totk", "Lookout Landing (Full)"),
    "totk_gerudo_ruins": ("totk", "Gerudo Ruins"),
    "totk_skyview": ("totk", "Skyview Tower"),
    "totk_dragonhead": ("totk", "Dragonhead Island"),
    "totk_shrine_cave": ("totk", "Outside a Shrine (Cave)"),
    "totk_shrine_mountain": ("totk", "Outside a Shrine (Mountain)"),
    "totk_shrine_rocky": ("totk", "Outside a Shrine (Rocky Area)"),
    "totk_shrine_ruins": ("totk", "Outside a Shrine (Ruins)"),
    "totk_shrine_wasteland": ("totk", "Outside a Shrine (Wasteland)"),
    "totk_shrine_waterfront": ("totk", "Outside a Shrine (Waterfront)"),
}

# ---------------------------------------------------------------------------------------------- where they play
# Skyrim.esm music type (editor id) -> its new track list. "name@day" / "name@night": the track only plays then
# (GetCurrentTime 6-19 / 19-6); "name@normal" / "name@boss": the condition Skyrim's own combat tracks use to tell
# ordinary fights from bosses and dragons (copied from MUSCombat01 / MUSCombatBoss01). "SILENCE": Skyrim's own 30 s
# quiet spacer, as its exploration lists have (the wilds aren't wall-to-wall music, in Skyrim or in BotW).
SIL = "SILENCE"


def _spaced(tracks: list[str], every: int = 2) -> list[str]:
    """A quiet spacer after every `every` tracks: the wilds aren't wall-to-wall music, in Skyrim or in BotW."""
    out = []
    for i, x in enumerate(tracks, 1):
        out.append(x)
        if i % every == 0:
            out.append(SIL)
    return out if out[-1] == SIL else out + [SIL]


_BATTLE = ["botw_field_battle@normal", "totk_field_battle@normal", "oot_battle@normal", "totk_field_battle_fierce@normal",
           "botw_shrine_battle@normal", "totk_temple_battle@normal"]
_BOSS = ["totk_gleeok@boss", "botw_hinox@boss", "oot_boss@boss", "botw_talus@boss", "totk_boss_bokoblin@boss",
         "oot_ganondorf@boss", "botw_guardian@boss", "totk_hinox@boss", "oot_mini_boss@boss"]
# The wilds, by region (2026-12-01: "overworld tracks seem repetitive"): each region's own Zelda places make up most
# of its list, the field themes only two of them, so the regions sound apart; no tag = day and night. 9-12 tracks
# a region (it was 6-8, half of them the same field themes everywhere), a quiet spacer after every two.
MUSIC_MAP: dict[str, list[str]] = {
    "MUSExploreForestPine": _spaced(["totk_korok_day@day", "botw_deku_tree", "botw_field_day@day", "oot_kokiri_day@day",
                                     "botw_maze_forest", "totk_shrine_ruins", "oot_sacred_meadow@day", "botw_lon_lon@day",
                                     "botw_field_night@night", "totk_korok_night@night", "oot_kokiri_night@night",
                                     "totk_light_dragon@night"]),
    "MUSExploreForestFall": _spaced(["botw_lon_lon@day", "totk_korok_day@day", "botw_deku_tree", "oot_kokiri_day@day",
                                     "totk_field_day@day", "totk_shrine_ruins", "oot_sacred_meadow@day",
                                     "botw_castle_town@day", "totk_korok_night@night", "botw_kakariko_night@night",
                                     "oot_kokiri_night@night", "totk_field_night@night"]),
    "MUSExploreCoast": _spaced(["botw_seaside", "totk_shrine_waterfront", "botw_zora_day@day", "totk_lurelin_day@day",
                                "oot_zora_domain@day", "botw_lurelin@day", "totk_field_day@day", "botw_zora_night@night",
                                "totk_lurelin_night@night", "totk_zora_night@night", "botw_field_night@night"]),
    "MUSExploreMarsh": _spaced(["totk_ruins", "botw_maze_forest", "totk_shrine_waterfront", "botw_castle_town@day",
                                "totk_shrine_cave", "botw_field_day@day", "totk_depths@night", "botw_kakariko_night@night",
                                "totk_field_night@night"]),
    "MUSExploreMountain": _spaced(["botw_mount_hylia", "totk_shrine_mountain", "botw_sheikah_tower", "totk_dragonhead",
                                   "totk_sky_high@day", "oot_goron_city@day", "botw_death_mountain@day", "totk_skyview@day",
                                   "botw_field_day@day", "botw_goron_night@night", "totk_goron_night@night",
                                   "totk_light_dragon@night", "totk_field_night@night"]),
    "MUSExploreReach": _spaced(["botw_gerudo_canyon", "totk_gerudo_ruins", "totk_shrine_rocky", "oot_gerudo_day@day",
                                "totk_field_heat@day", "totk_shrine_wasteland", "oot_field@day", "oot_gerudo_night@night",
                                "botw_gerudo_night@night", "totk_gerudo_night@night", "botw_field_night@night"]),
    "MUSExploreSnow": _spaced(["totk_field_cold", "botw_mount_hylia", "totk_shrine_mountain", "oot_zora_frozen",
                               "totk_sky_high@day", "totk_dragonhead", "botw_field_day@day", "botw_rito_night@night",
                               "botw_field_night@night", "totk_light_dragon@night"]),
    "MUSExploreTundra": _spaced(["botw_field_day@day", "botw_riding_day@day", "botw_lon_lon", "totk_skyview@day",
                                 "totk_field_day@day", "totk_shrine_rocky", "botw_castle_town@day", "totk_sky_low@day",
                                 "oot_field@day", "oot_lon_lon@day", "totk_riding_day@day", "oot_epona@day",
                                 "botw_field_night@night", "totk_field_night@night", "botw_riding_night@night",
                                 "totk_riding_night@night"]),
    # towns: villages by day, their night themes after dark
    "MUSTownTest": ["botw_hateno@day", "totk_kakariko_day@day", "oot_kakariko_day@day", "totk_hateno_day@day",
                    "oot_market_day@day", "botw_tarrey@day", "totk_rito_day@day", "totk_lookout@day",
                    "botw_kakariko_night@night", "totk_kakariko_night@night", "oot_kakariko_night@night",
                    "totk_hateno_night@night", "oot_market_evening@night", "botw_rito_night@night"],
    # inns and taverns: the stables, shops, the Song of Storms windmill
    "MUSTavern": ["botw_stables", "oot_windmill", "totk_stable_trotters", "oot_shop", "botw_kilton", "totk_stable"],
    "MUSTavernB": ["botw_house", "oot_potion_shop", "totk_house", "oot_house", "totk_bistro", "oot_windmill"],
    # palaces and keeps
    "MUSCastle": ["botw_temple_of_time", "oot_zelda_garden", "totk_temple_of_time", "oot_hyrule_garden",
                  "oot_temple_of_time", "botw_impa"],
    # dungeons, by kind
    "MUSDungeon": ["botw_shrine", "oot_dungeon", "totk_shrine", "oot_forest_temple", "botw_medoh", "oot_deku_tree",
                   "totk_forgotten_temple", "oot_spirit_temple"],
    "MUSDungeonCave": ["botw_cave", "oot_dungeon", "totk_cave_day", "oot_bottom_well", "totk_mine", "oot_jabu",
                       "totk_cave_night", "oot_deku_tree"],
    "MUSDungeonFort": ["botw_naboris", "oot_fire_temple", "totk_ruins", "oot_spirit_temple", "botw_colosseum",
                       "totk_labyrinth", "botw_rudania", "oot_ganon_castle", "totk_spirit_temple"],
    "MUSDungeonIce": ["oot_ice_cavern", "botw_ruta", "oot_water_temple", "totk_water_temple"],
    "MUSDread": ["oot_shadow_temple", "botw_yiga", "oot_bottom_well", "totk_yiga", "totk_depths", "totk_gloom",
                 "botw_castle_interior"],
    # fights: field battles, bosses and dragons on Skyrim's own boss condition
    "MUSCombat": _BATTLE + _BOSS,
    "MUSCombatBoss": _BOSS,
    "MUSCombatCivilWar": _BATTLE,
    # moments: the secret chime for a place found, the Heart Container / medal / item fanfares for rewards and level
    # ups, the Spiritual Stone for a Word of Power, Game Over
    "MUSDiscoveryGeneric": ["oot_secret"],
    "MUSDiscoveryDungeon": ["oot_secret"],
    "MUSDiscoveryTown": ["oot_secret"],
    "MUSDiscoveryCity": ["oot_secret"],
    "MUSReward": ["oot_medal_get", "oot_item_get", "totk_heart_container"],
    "MUSDungeonCleared": ["totk_heart_container", "oot_heart_get", "oot_medal_get"],
    "MUSSpecialSuccess": ["oot_heart_get"],
    "MUSSpecialWordOfPower": ["oot_spirit_stone", "botw_master_sword"],
    "MUSSpecialDeath": ["oot_game_over"],
    # menus: the skills sky gets a Great Fairy, the main menu OoT's file select (the Fairy Fountain)
    "MUSSkillsMenu": ["totk_fairy_fountain", "botw_fairy_fountain"],
    "MUSSpecialIntro": ["oot_fairy_fountain"],
}


# ---------------------------------------------------------------------------------------------- the remake's BGM
def _stream() -> Path:
    return V.STREAM


def read_bwav(key: str) -> tuple[np.ndarray, int | None]:
    """The stream's PCM as float32 [n, 2] at 48 kHz, and its loop start (None: no loop). Cached as .npy."""
    CACHE.mkdir(parents=True, exist_ok=True)
    npy, meta = CACHE / f"{key}.npy", CACHE / f"{key}.json"
    if npy.exists() and meta.exists():
        return np.load(npy).astype(np.float32) / 32768.0, json.loads(meta.read_text())["loop"]
    d = (_stream() / f"{key}.bwav").read_bytes()
    _pre, channels = struct.unpack_from("<HH", d, 0x0C)
    chans, loop, rate = [], None, RATE
    for c in range(channels):
        o = 0x10 + c * 0x4C
        codec, _pan, rate, samples, _ps = struct.unpack_from("<HHIII", d, o)
        coefs = list(struct.unpack_from("<16h", d, o + 0x10))
        start = struct.unpack_from("<I", d, o + 0x30)[0]
        _looping, loop_end, loop_start = struct.unpack_from("<III", d, o + 0x38)
        _s, h1, h2 = struct.unpack_from("<Hhh", d, o + 0x44)
        if loop_end != 0xFFFFFFFF and loop_start < samples:
            loop = int(loop_start)
        chans.append(V.decode_dsp(d, start, samples, coefs, h1, h2) if codec == 1 else
                     np.frombuffer(d, "<i2", samples, start).copy())
    if rate != RATE:
        raise ValueError(f"{key}: {rate} Hz")
    n = min(len(c) for c in chans)
    pcm = np.stack([chans[0][:n], chans[min(1, len(chans) - 1)][:n]], axis=1)
    np.save(npy, pcm)
    meta.write_text(json.dumps({"loop": loop}))
    return pcm.astype(np.float32) / 32768.0, loop


_GRAPHS: dict | None = None


def graphs() -> dict:
    """The remake's BGM table (big-endian BYML v7): bgm name -> {"Node": [...], "BgmDefaultTempo": ...}."""
    global _GRAPHS
    if _GRAPHS is not None:
        return _GRAPHS
    d = zstd.ZstdDecompressor(dict_data=oot_banc._dict_for("x.zs")).decompress(
        (oot_banc.ROMFS / "Sound" / "Bgm" / "bgm.Product.111.byml.zs").read_bytes(), max_output_size=64 << 20)
    u32 = lambda o: struct.unpack_from(">I", d, o)[0]  # noqa: E731

    def strtab(o):
        n = u32(o) & 0xFFFFFF
        offs = struct.unpack_from(f">{n + 1}I", d, o + 4)
        return [d[o + offs[k]:o + offs[k + 1]].split(b"\0", 1)[0].decode() for k in range(n)]

    kt, st, root = struct.unpack_from(">III", d, 4)
    keys, strs = strtab(kt), strtab(st)

    def value(t, raw):
        if t == 0xA0:
            return strs[raw]
        if t in (0xC0, 0xC1):
            return node(t, raw)
        if t == 0xD0:
            return bool(raw)
        if t == 0xD1:
            return struct.unpack(">i", struct.pack(">I", raw))[0]
        if t == 0xD2:
            return struct.unpack(">f", struct.pack(">I", raw))[0]
        if t == 0xD3:
            return raw
        return None

    def node(t, o):
        n = u32(o) & 0xFFFFFF
        if t == 0xC0:
            types = d[o + 4:o + 4 + n]
            vo = o + 4 + ((n + 3) & ~3)
            return [value(types[i], u32(vo + 4 * i)) for i in range(n)]
        return {keys[u32(o + 4 + 8 * i) >> 8]: value(d[o + 4 + 8 * i + 3], u32(o + 8 + 8 * i)) for i in range(n)}

    _GRAPHS = node(d[root], root)["BGM"]
    return _GRAPHS


def _seconds(v: dict | None, tempo: float) -> float:
    if not v:
        return 0.0
    return float(v.get("Value", 0.0)) * (60.0 / tempo if v.get("Type") == "Beat" else 1.0)


def _durations(bgm: str) -> dict[str, float | None]:
    """key -> how long its node holds before the next one starts (None: the asset's own length)."""
    g = graphs()[bgm]
    tempo = float(g.get("BgmDefaultTempo") or 120.0)
    out: dict[str, float | None] = {}
    for n in g["Node"]:
        if n.get("Type") == "Asset" and n.get("Key") not in out:
            out[n["Key"]] = None if n.get("IsDurationAuto", True) else _seconds(n.get("Duration"), tempo)
    return out


def _mix(buf: np.ndarray, at: float, pcm: np.ndarray, gain: float = 1.0) -> None:
    i = int(at * RATE)
    if i >= len(buf):
        return
    n = min(len(pcm), len(buf) - i)
    buf[i:i + n] += pcm[:n] * gain


def render_seq(bgm: str, keys: list[str], target: float | None = None) -> np.ndarray:
    dur = _durations(bgm)
    clips = {k: read_bwav(k)[0] for k in set(keys)}
    total = 0.0
    for k in keys:
        total += dur.get(k) or len(clips[k]) / RATE
    buf = np.zeros((int((total + 30) * RATE), 2), np.float32)
    t = 0.0
    for k in keys:
        if target and t >= target:
            break
        _mix(buf, t, clips[k])
        t += dur.get(k) or len(clips[k]) / RATE
    end = t + 4.0  # the last segment's tail
    return buf[:int(min(end, target or end) * RATE)]


def render_field(seed: int = 7) -> np.ndarray:
    """Hyrule Field by day as the remake chains it: RA0, RA1, RA2, then RA3-RA10 in a random order, RA11, and again."""
    rnd = random.Random(seed)
    keys = ["BGM_SEQ_FIELDRA0"]
    while len(keys) < 40:
        mid = [f"BGM_SEQ_FIELDRA{i}" for i in range(3, 11)]
        rnd.shuffle(mid)
        keys += ["BGM_SEQ_FIELDRA1", "BGM_SEQ_FIELDRA2"] + mid + ["BGM_SEQ_FIELDRA11"]
    return render_seq("BGM_HyruleField", keys, LOOP_SECONDS)


def render_loop(key: str, intro: str | None = None) -> np.ndarray:
    pcm, ls = read_bwav(key)
    parts = [read_bwav(intro)[0]] if intro else []
    body = pcm[ls or 0:]
    parts.append(pcm)
    n = sum(len(p) for p in parts)
    while n < LOOP_SECONDS * RATE:
        parts.append(body)
        n += len(body)
    return np.concatenate(parts)[:int(LOOP_SECONDS * RATE)]


def render_graph(bgm: str, seed: int = 11) -> np.ndarray:
    """The remake's BGM graph played for LOOP_SECONDS: Fork starts every branch, Random picks one, Wait waits, an
    Asset plays and hands over after its Duration (or its length), Switch / property nodes take their unconditional
    way (the first conditional one if none)."""
    g = graphs()[bgm]
    tempo = float(g.get("BgmDefaultTempo") or 120.0)
    nodes = {n["Name"]: n for n in g["Node"]}
    rnd = random.Random(seed)
    buf = np.zeros((int((LOOP_SECONDS + 60) * RATE), 2), np.float32)
    start = next(n for n in g["Node"] if n["Type"] == "Start")
    queue = [(0.0, start["Name"])]
    steps = 0

    def pick(n):
        tr = n.get("Transition") or []
        if not tr:
            return []
        plain = [x for x in tr if "ConditionBin" not in x]
        return [(plain or tr)[0]["DestinationNode"]]

    while queue and steps < 20000:
        steps += 1
        queue.sort()
        t, name = queue.pop(0)
        if t >= LOOP_SECONDS:
            continue
        n = nodes[name]
        typ = n["Type"]
        if typ == "Fork":
            queue += [(t, x["DestinationNode"]) for x in n.get("Transition") or []]
        elif typ == "Random":
            tr = n.get("Transition") or []
            if tr:
                queue.append((t, rnd.choice(tr)["DestinationNode"]))
        elif typ == "Wait":
            if not n.get("IsInfinity"):
                queue += [(t + max(_seconds(n.get("WaitTime"), tempo), 0.05), d) for d in pick(n)]
        elif typ == "Asset":
            pcm, ls = read_bwav(n["Key"])
            gain = float(n.get("NodeVolume") or 1.0)
            # a bed that never hands over: endless, or a looping stream with nowhere to go (the remake's player keeps
            # a looping stream going until the BGM stops - the dungeon pad, the Ice Cavern's base)
            if n.get("IsDurationInfinity") or (ls is not None and not n.get("Transition")):
                _mix(buf, t, pcm, gain)
                body = pcm[ls or 0:]
                tt = t + len(pcm) / RATE
                while tt < LOOP_SECONDS and len(body):
                    _mix(buf, tt, body, gain)
                    tt += len(body) / RATE
                continue
            _mix(buf, t, pcm, gain)
            adv = len(pcm) / RATE if n.get("IsDurationAuto", True) else _seconds(n.get("Duration"), tempo)
            queue += [(t + max(adv, 0.05), d) for d in pick(n)]
        else:  # Start, Switch, WriteProperty, IncrementProperty
            queue += [(t + 0.0001, d) for d in pick(n)]
    return buf[:int(LOOP_SECONDS * RATE)]


# ---------------------------------------------------------------------------------------------- the downloads
def _title(stem: str) -> str:
    return re.sub(r" \(The Legend of Zelda; Breath of the Wild OST\).*| - Tears of the Kingdom OST.*| \[Low SFX.*| — The "
                  r"Legend.*| \(\d+kbit_[A-Za-z]+\)$", "", stem).strip()


def source_dirs(cfg: dict) -> dict[str, Path | None]:
    out = {}
    for k in ("botw", "totk"):
        p = cfg.get(f"music_{k}")
        out[k] = Path(p) if p and Path(p).is_dir() else None
    return out


def find_download(folder: Path, title: str) -> Path | None:
    for f in sorted(folder.iterdir()):
        if f.suffix.lower() in (".m4a", ".opus", ".mp3", ".flac", ".wav", ".ogg") and _title(f.stem) == title:
            return f
    return None


def ffmpeg_path(cfg: dict) -> str | None:
    for p in (cfg.get("ffmpeg"), shutil.which("ffmpeg"), r"C:\Program Files\MediaHuman\Audio Converter\ffmpeg.exe"):
        if p and Path(p).is_file():
            return str(p)
    return None


def decode(ffmpeg: str, f: Path) -> np.ndarray:
    r = subprocess.run([ffmpeg, "-v", "error", "-i", str(f), "-vn", "-ac", "2", "-ar", str(RATE), "-f", "s16le", "-"],
                       capture_output=True, check=True)
    return np.frombuffer(r.stdout, "<i2").reshape(-1, 2).astype(np.float32) / 32768.0


# ---------------------------------------------------------------------------------------------- one track
def level(pcm: np.ndarray) -> np.ndarray:
    """-20 dBFS RMS over the loud parts (blocks within 30 dB of the loudest), peaks under -0.5 dBFS."""
    mono = pcm.mean(axis=1)
    blk = RATE // 10
    n = len(mono) // blk
    if n == 0:
        return pcm
    rms = np.sqrt((mono[:n * blk].reshape(n, blk) ** 2).mean(axis=1) + 1e-12)
    loud = rms[rms > rms.max() * 10 ** (-30 / 20)]
    cur = float(np.sqrt((loud ** 2).mean()))
    gain = 10 ** (TARGET_RMS_DB / 20) / max(cur, 1e-6)
    peak = float(np.abs(pcm).max()) or 1.0
    gain = min(gain, 10 ** (-0.5 / 20) / peak)
    return pcm * gain


def fade_out(pcm: np.ndarray, secs: float = FADE_SECONDS) -> np.ndarray:
    n = min(len(pcm), int(secs * RATE))
    pcm = pcm.copy()
    pcm[-n:] *= np.linspace(1.0, 0.0, n, dtype=np.float32)[:, None] ** 1.5
    return pcm


def recipe_hash(name: str, spec: tuple, src: str = "") -> str:
    return hashlib.sha1(json.dumps([RECIPE_VERSION, name, spec, src, TARGET_RMS_DB, LOOP_SECONDS]).encode()).hexdigest()


def render(name: str, spec: tuple, ffmpeg: str | None, dirs: dict) -> np.ndarray:
    kind = spec[0]
    if kind == "field":
        return fade_out(render_field())
    if kind == "loop":
        return fade_out(render_loop(spec[1]))
    if kind == "intro_loop":
        return fade_out(render_loop(spec[2], intro=spec[1]))
    if kind == "seq":
        return fade_out(render_seq(spec[1], spec[2], LOOP_SECONDS))
    if kind == "graph":
        return fade_out(render_graph(spec[1]))
    if kind == "once":
        return read_bwav(spec[1])[0]
    f = find_download(dirs[kind], spec[1])
    return decode(ffmpeg, f)


def build_one(job: tuple) -> tuple[str, str, float]:
    name, spec, ffmpeg, dirs, encoder, h = job
    pcm = level(render(name, spec, ffmpeg, dirs))
    CACHE.mkdir(parents=True, exist_ok=True)
    wav = CACHE / f"{name}.wav"
    with wave.open(str(wav), "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(np.clip(pcm * 32768.0, -32768, 32767).astype("<i2").tobytes())
    OUT.mkdir(parents=True, exist_ok=True)
    for old in (OUT / f"{name}.xwm", OUT / f"{name}.wav"):
        old.unlink(missing_ok=True)
    if encoder:
        subprocess.run([encoder, "-b", "192000", str(wav), str(OUT / f"{name}.xwm")], capture_output=True, check=True)
        wav.unlink()
        ext = "xwm"
    else:
        shutil.move(str(wav), OUT / f"{name}.wav")
        ext = "wav"
    return name, ext, len(pcm) / RATE


def available(cfg: dict) -> tuple[dict[str, tuple], list[str]]:
    """The tracks whose source is there (name -> spec), and notes on the ones left out."""
    dirs = source_dirs(cfg)
    ok, notes = {}, []
    used = {e.split("@")[0] for entries in MUSIC_MAP.values() for e in entries if e != SIL}
    for name in sorted(used - TRACKS.keys()):
        notes.append(f"{name}: in MUSIC_MAP but not in TRACKS")
    for name, spec in TRACKS.items():
        if name not in used:
            continue
        if spec[0] in ("botw", "totk"):
            if not dirs[spec[0]]:
                notes.append(f"{name}: no {spec[0]} folder (ootr_paths.json music_{spec[0]})")
                continue
            if not find_download(dirs[spec[0]], spec[1]):
                notes.append(f"{name}: {spec[1]!r} not in {dirs[spec[0]]}")
                continue
        ok[name] = spec
    return ok, notes


def build_all(cfg: dict, only: set[str] | None = None, jobs: int = 0, force: bool = False) -> tuple[dict[str, str], list[str]]:
    """Builds what's missing or changed. Returns {track: extension} for every track ready, and notes."""
    tracks, notes = available(cfg)
    dirs = source_dirs(cfg)
    ffmpeg = ffmpeg_path(cfg)
    if any(s[0] in ("botw", "totk") for s in tracks.values()) and not ffmpeg:
        notes.append("no ffmpeg (ootr_paths.json \"ffmpeg\", PATH or MediaHuman Audio Converter): the downloads are left out")
        tracks = {k: s for k, s in tracks.items() if s[0] not in ("botw", "totk")}
    enc = cfg.get("xwmaencode") or str(P.skyrim_data().parent / "Tools" / "Audio" / "xwmaencode.exe")
    encoder = enc if Path(enc).is_file() else None
    if not encoder:
        notes.append(f"no xwmaencode.exe at {enc}: the music ships as WAV (large)")
    manifest_p = OUT / ".manifest.json"
    manifest = json.loads(manifest_p.read_text()) if manifest_p.exists() else {}
    todo = []
    for name, spec in tracks.items():
        src = str(find_download(dirs[spec[0]], spec[1])) if spec[0] in ("botw", "totk") else ""
        h = recipe_hash(name, spec, src)
        have = manifest.get(name)
        done = have and have["hash"] == h and (OUT / f"{name}.{have['ext']}").exists()
        if (only is None or name in only) and (force or not done):
            todo.append((name, spec, ffmpeg, dirs, encoder, h))
    if todo:
        print(f"music: building {len(todo)} of {len(tracks)} tracks ({'xWMA 192 kbps' if encoder else 'WAV'})", flush=True)
        with ProcessPoolExecutor(max_workers=jobs or max(1, (os.cpu_count() or 2) - 1)) as ex:
            for (name, spec, *_rest, h), (n, ext, secs) in zip(todo, ex.map(build_one, todo)):
                manifest[n] = {"hash": h, "ext": ext, "seconds": round(secs, 1)}
                print(f"  {n}.{ext}: {secs:.0f} s", flush=True)
                manifest_p.write_text(json.dumps(manifest, indent=1))
    ready = {n: manifest[n]["ext"] for n in tracks if n in manifest and (OUT / f"{n}.{manifest[n]['ext']}").exists()}
    # tracks no longer in the list
    for f in OUT.glob("*.*"):
        if f.suffix in (".xwm", ".wav") and f.stem not in tracks:
            f.unlink()
    return ready, notes
