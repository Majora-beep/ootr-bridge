# OoT items: where Longshot keeps them (for the Skyrim-side item menu)

Measured 2026-11-25 on Longshot v3.0.0 (source 87cb36aa), adult saves, through the control pipe (HOS_CONTROL_MEM=rw).
The tables sat at the same guest addresses across a Longshot restart and two different saves, but the reader finds
them by their record tags at runtime anyway.

## GameData: the remake's save flags

`romfs/GameData/GameDataList.Product.110.byml.zs` (zstd with `Pack/ZsDic.pack.zs`; big-endian BYML v7, readable by
oead after patching byte 3 to 4; `tools/gamedata_names.py: load_list()`) lists every flag by type: Bool 11292, Int
1259, Enum 130, IntArray 156, String64 54, Struct 874, ... Each entry has `Hash` = murmur3_x86_32(name, seed 0)
(checked against enum value names), `DefaultValue`, `ResetTypeValue`, `SaveFileIndex`; names are not stored.
`tools/gamedata_names.py` recovers names by hashing every string in the romfs (3518 Bool, 183 Int, 14 Enum names
found); item flags follow fixed patterns, so they are hashed directly:

- `IsGet.<actor>` (Bool): Link owns it.
- `PouchData.<actor>.StockNum` (Int): count (ammo, or 1 for a tool).
- `HavePlayedGetEvent.<actor>` (Bool): the item-get scene has played.

`<actor>` = the item's actor name, the same as its icon file in `romfs/UI/Tex/Icon` (Item_Bomb, Weapon_Range_Bow,
Item_Hookshot, Armor_GlassTruth, Item_Arrow_Normal, Pouch_Range_BowAndArrow_Fire, ...).

**In memory each type is one table of records in exactly the list's order** (index in the list = index of the record).
Records start with an 8-byte type tag (a guest pointer, high half zero):

| Type | Tag | Count | First record (seen) | Record size | Value |
|---|---|---|---|---|---|
| Bool | 0x84c40658 | 11292 | 0x108bdcb418 | 24 | byte at +0x16 (copy +0x17) |
| Int | 0x84c40718 | 1259 | 0x108be20ac8 | 40 | s32 at +0x1C (copy +0x20) |
| Enum | 0x84c40898 | 130 | tag at 0x108be44638 | varies (0x38+) | relative to the tag: default hash +0x18, value hash +0x1C, copy +0x20, number of choices +0x28 |

Enum values are murmur3 hashes of the value names (`RawValues`): Bow 0x53711589, Hammer 0x051677d4, Empty 0xbe69de49.
Writing an Enum: write both +0x1C and +0x20.

## Item slots (Enums using the 55-value item list: Empty, DekuStick, DekuNut, Bomb, Boomerang, SlingShot, Hookshot,
Longshot, Hammer, GlassTruth, Bombchu, DinFire, FaroreWind, NayruLove, MagicBean, BottleA..D, FishingRod, Lure, masks,
HeavyBoot, HoverBoot, Bow, trade items, SheikahWarp, FireArrow, IceArrow, LightArrow, ScrubBusinessSeed, BottleE,
Amiibo, SinkLure, NormalLure)

| Enum index | Hash | Saved | Tag at (seen) | Value seen | Meaning |
|---|---|---|---|---|---|
| 59 | 3157446180 | yes | 0x108be45320 | Bow / Hammer | **RT item**. Verified both ways: OoT's menu changes it, and writing it switches the item (Hammer written -> HUD showed the hammer and RT swung it; Bow written back, arrows intact). A runtime copy at 0x107ee740fc follows by itself. |
| 65 | 2684524599 | yes | 0x108be45470 | FaroreWind / Boomerang | an item shortcut slot; not a d-pad button (the d-pad: left ocarina, right Navi, down boots); its button isn't known |
| 125 | 1810784301 | yes | 0x108be46188 | Empty | the other item shortcut slot (not a d-pad button) |
| 68, 74 | 1995988589, 807369653 | no | | Empty, BottleA | runtime only (menu state?) |

Bottle contents: the 13-value enums right after the RT record (60..64: GreenPotion, Fairy, RedPotion, Empty, Empty).

## Counts and other Ints (indices into the Int list = record index)

| Name | Index | Seen |
|---|---|---|
| PouchData.Item_Arrow_Normal.StockNum | 1006 | 39 (firing one arrow: -1) |
| PouchData.Item_Bomb.StockNum | 1007 | 20 |
| PouchData.Item_Bombchu.StockNum | 1011 | 15 |
| PouchData.Item_DekuSeed.StockNum | 1020 | 17 |
| PouchData.Item_DekuNut.StockNum | 1019 | 11 |
| PouchData.Item_DekuStick.StockNum | 1021 | 10 |
| PouchData.Item_Hammer / Hookshot / Longshot / Weapon_Range_Bow .StockNum | 1029 / 1030 / 1031 / 1077 | 1 |
| PouchData.Item_Token_Gold.StockNum | 1065 | 38 |

Rupees 0x108be2a118, life 0x108be2a140, max life 0x108be2a168 (quarter hearts) are Int records too (names not
recovered).

## Item screen (pipe input, Switch button names)

`Plus` opens it on the Items tab with the cursor on the RT item; d-pad moves; Switch `A` selects (the screen's
"Select (B)" prompt is Xbox-labelled), Switch `B` closes. `Minus` opens the map tab (Back on an Xbox pad). Adult Link
can't select child items (Deku Sticks, slingshot, boomerang: greyed).

## Tools

- tools/gamedata_names.py: flag names from romfs strings; `load_list()`.
- tools/oot_enum_find.py: find memory holding an enum value hash that follows item switches (`mm3()`).
- tools/oot_equip_diff.py: raw full-memory diff (superseded by the hash search).

## The item menu (built 2026-11-25)

- Reader `ItemWatch` (tools/ootbridge_reader.py): finds the Bool / Int / Enum tables by tag, publishes the grid of
  tools/item_menu_catalog.json to `Local\OoTBridge_Items_v1` (bridge/protocol/include/ootbridge/items.h) ~4x a second,
  and handles "put X on RT" requests: X must be in the grid, owned and usable at Link's age, and the target record
  must carry the Enum tag and 55 choices; both value fields are written, then read back. Tested live: Hammer -> done,
  DekuStick (adult) -> refused, Bow -> done.
- Plugin `src/item_menu.inl`: hold Back (MenuButton) for ItemMenuHoldMs (350) while following -> a 6x4 grid drawn
  through hearts_hud.inl's overlay hook; d-pad / left stick move, A puts the item on RT (closes, like OoT's menu),
  B or Back closes. While it is up the pad drives only the grid (Skyrim refuses it, kWantsPad holds OoT). A tap of
  Back is still Skyrim's menu. INI [ItemMenu] ItemMenu=1, ItemMenuHoldMs=350.
- Sprites: tools/make_item_menu.py (icons from romfs UI/Tex/Icon via bntxdump; labels in Segoe UI Bold) ->
  textures/oot/items/icons.dds, text.dds, SKSE/Plugins/OoTBridgeItemMenu.txt. Layout preview with live data:
  tools/preview_item_menu.py -> work/items/menu_preview.png.
- Not yet: the d-pad shortcut slots (enums 65, 125), masks and trade items, the Skyrim effects of the other tools
  (hookshot, bombs, hammer...), pausing Skyrim while the grid is up.

## The bow (built 2026-11-25)

- OoT's bow on RT (measured, 60 fps): held RT draws, the arrow leaves ~0.07 s after RT is let go, never earlier than
  ~0.5 s after the press. Each shot takes 1 from PouchData.Item_Arrow_Normal.StockNum (Int #1006).
- Plugin `src/item_tools.inl`: Bow / FireArrow / IceArrow / LightArrow on RT + RT while following -> a Skyrim bow is
  equipped (in hand / last used / strongest) with fitting arrows, drawn on RT (BowDrawSpeed), released when RT is up
  (ActionRightRelease 0x13454). The melee weapon comes back on the sword button or after BowRestoreSeconds.
  INI [Bow] OoTBow, BowButton (0xA), BowDrawSpeed (2), BowRestoreSeconds (4).
- Reader: while the host follows, OoT's arrow count is written back after each shot (Skyrim's arrows are the ones
  used). Tested live (23 -> 22 -> 23).

## Tool models (offline, built 2026-11-26; not yet loaded in Skyrim)

`python -I tools/export_item_nifs.py` (romfs -> extracted/ -> bfres2dae -> NIF; `--no-export` reuses the DAEs) writes
rigid, unskinned Skyrim SE NIFs (BSTriShape + BSLightingShaderProperty, diffuse + normal DDS) to
mod/meshes/oot/items, textures to mod/textures/oot/items, the attach table mod/SKSE/Plugins/OoTBridgeItemModels.json
and previews (each piece in its joint frame, and pieces on Link's bind pose) to work/items/models.

| Item | Model (romfs Model/) | Joint | Evidence (romfs Pack/Actor) |
|---|---|---|---|
| Megaton Hammer | Item_Hammer | Weapon_L | Player_Adult EquipmentUserParam WeaponEquippedBoneName; Weapon_Hammer is a Weapon_Lsword_Base weapon |
| Hookshot | Item_Hookshot_Body (Body + HookShot hook) | Weapon_L | HookshotParam BowEquippedBoneName; ShotStartPosOfsFromEquippedBone (-0.3,0,0) = model FirePos |
| Longshot | same bfres (Body + LongHook barrel + LongHook hook) | Weapon_L | ModelInfo FmdbName Item_Hookshot_Body; bone-vis anim Weapon_Pose_Hook_Long |
| Bomb | Obj_Bomb | Weapon_R, lifted | PlayerLifterParam BindBoneName; hands on LocatorContainerParam ForAdult points |
| Bombchu | Item_Bombchu | Weapon_R, lifted | HandIK Player_Delay_Lift_Bombchu LocatorRootBone |
| Iron / Hover Boots | Armor_Adult_HeavyBoot / HoverBoot | Leg_2, Ankle, Toe (L/R) | skinned to Link's leg bones; SameBoneModelBindParam RotTrans; hides G_Boots |

- Sizes are the remake's own: the hammer is 1.78 m (handle +Z from the grip, head 0.66 m wide at z 0.75-1.45; its
  attack shape in Phive/ShapeParam/Item_Hammer_AtkPlayer reaches z 1.42), hookshot 0.55 m and longshot 0.71 m along
  -X, bomb 0.45 m ball (0.69 m with fuse), bombchu 0.72 m long.
- Bomb and bombchu NIF origins are the midpoint of the game's two adult hand points; the game keeps the object
  upright between the hands, so a fixed Weapon_R transform is only an approximation.
- Boots are cut into rigid pieces by skin weight (each triangle to the piece with most weight); the hover boots'
  animated wings (Wing_L/R) and the iron boots' rings are frozen at bind pose. Hookshot chain and emissive maps
  (hookshot _Emc, bomb/bombchu _Emm) are left out.

## The song lock (built 2026-11-28)

OoT's own ocarina while following: the Longshot mod "OoTBridge Song Lock" (tools/make_song_lock.py) patches
Dm_SY_Ocarina.bfevfl and WarpEvent.bfevfl so that while the Bool `DreamWorld_Scrub_Dream_SoldItem03` (#570) is on, a
song only plays (no warp, Sun's Song, Storms, Epona, Saria, Pierre) and writes its number + 1 to the Int
`Lostwood_HitTargetOfDekuScrub_NumOfConsecutiveHit` (#862), and Farore's Wind is refused. Both flags are unsaved and
reset on every scene change. The reader holds the Bool on while the host follows and passes the song on in items.h
(`songLock`, `ootSongSeq`, `ootSong`, `songLockValid`, appended at +3680); the Skyrim plugin does the song's effect
(src/ocarina.inl PollOoTSong, INI [Ocarina]). Din's Fire and Nayru's Love have no event flow and still play in OoT.

PlayerStatus Ints (2026-11-28): #962 CurrentRupee, #963 Life, #964 MaxLife (quarter hearts), #965 MP, #967 MPMax
(the remake's magic is OoT units x 10: 480 = double magic). The reader keeps owned ammo, MP and Life full while the host
follows with host flag kUnlimited (ItemWatch._unlimited).
