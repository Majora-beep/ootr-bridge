#pragma once
// OoT item menu block (docs/ITEMS.md): the reader publishes Link's items (ownership, counts, what is on the RT button)
// for the host's OoT-style item menu, and takes the host's "put this item on RT" requests, which it writes into OoT's
// GameData (the RT item Enum flag). Separate mapping from the main Block so neither side's layout changes.
//
// Reader -> host: everything up to `slots` (seqlock `seq`: odd while being written).
// Host -> reader: `requestValue` then `requestSeq` (+1 per request); the reader answers in ackSeq / ackResult.

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace ootbridge {

inline constexpr const wchar_t* kItemsMappingName = L"Local\\OoTBridge_Items_v1";
inline constexpr std::uint32_t kItemsMagic = 0x4D455449;  // "ITEM"
inline constexpr std::uint32_t kItemsVersion = 1;  // the song lock fields (2026-11-28) were appended, not versioned:
                                                   // older hosts map less and never see them; a host built with them
                                                   // checks the mapping's length (an older reader's block ends before)
inline constexpr std::uint32_t kMaxItemSlots = 32;

struct ItemSlot {              // one cell of the menu grid (tools/item_menu_catalog.json order)
    char value[24];            // the RT item enum value ("Bow", "Longshot", "BottleA"); "" = an empty cell
    char icon[40];             // romfs UI/Tex/Icon name ("Item_Bottle_Fairy"), a sprite in OoTBridgeItemMenu.txt
    char name[40];             // display name, also a label sprite
    std::int32_t count;        // shown on the icon; -1 = none
    std::uint8_t owned;        // Link has it
    std::uint8_t usable;       // owned and usable at Link's current age (OoT greys the rest)
    std::uint8_t ageBlocked;   // 1 = adult can't use it, 2 = child can't
    std::uint8_t capacity;     // ammo cells: the bag's capacity (the largest owned); 0 = unknown / none / not ammo
                               // (was padding: older readers leave it 0; 2026-11-29, enemy drops skip full bags)
};
static_assert(sizeof(ItemSlot) == 112);

struct ItemsBlock {
    std::uint32_t magic;
    std::uint32_t version;
    std::atomic<std::uint32_t> seq;    // seqlock over the reader part
    std::uint32_t slotCount;           // cells in the grid (columns x rows)
    std::uint64_t tick;                // +1 per publish (~4 per second while OoT runs)
    char rtValue[24];                  // the item on RT now ("" unknown)
    std::uint8_t adult;                // Link's age now
    std::uint8_t columns;              // grid width
    std::uint8_t valid;                // 1 = the reader found OoT's tables and the data is live
    std::uint8_t songsLo, songsHi;     // learned ocarina songs, bit = Ocarina_00.msbt order (0 Zelda's Lullaby ...
    std::uint8_t songsValid;           // ... 11 Prelude of Light: IsGet.Item_Melody_*); 1 = songsLo/Hi are known
    std::uint8_t boots;                // OoT Link's boots: 0 his own (Kokiri), 1 Iron Boots, 2 Hover Boots ...
    std::uint8_t bootsValid;           // ... (PlayerStatus.IsActiveBoot + .EquipBoot); 1 = boots is known
    ItemSlot slots[kMaxItemSlots];
    // host -> reader
    std::atomic<std::uint32_t> requestSeq;
    char requestValue[24];
    std::atomic<std::uint32_t> ackSeq;  // reader: the last requestSeq handled
    std::int32_t ackResult;             // 1 done (verified by read-back), 0 refused, -1 write failed
    std::uint32_t reserved;             // count requests ("add <stock> <delta>"): the new count
    // appended 2026-11-28, reader -> host: the song lock (tools/make_song_lock.py, Longshot mod "OoTBridge Song Lock"). While the host
    // follows, the reader holds a GameData flag on that turns OoT's song effects (warps, Sun's Song, Storms, Epona,
    // Saria, Pierre) and Farore's Wind off; OoT Link still plays the song on OoT's own ocarina, and the reader passes
    // it on here so the host does its effect.
    std::uint8_t songLock;              // 1 = the flag is on in OoT now
    std::uint8_t ootSongSeq;            // +1 each time OoT played a song under the lock
    std::uint8_t ootSong;               // that song, Ocarina_00.msbt order (0 Zelda's Lullaby .. 11 Prelude of Light,
                                        // 12 Scarecrow's Song); written before ootSongSeq
    std::uint8_t songLockValid;         // 1 = the reader found the lock's flags (songLock / ootSong mean something)
    // appended 2026-11-28, reader -> host: unlimited resources, the boots d-pad down puts on, OoT's shortcut slots
    std::uint8_t unlimited;             // 1 = the reader keeps OoT's ammo, magic and life full (host flag kUnlimited)
    std::uint8_t shortcutsValid;        // 1 = equipBoot / shortcut1 / shortcut2 are known
    std::uint8_t equipBoot;             // the boots d-pad down puts on (PlayerStatus.EquipBoot): 0 none, 1 Iron, 2 Hover
    std::uint8_t ocarina;               // OoT's ocarina (d-pad left): 0 none, 1 Fairy Ocarina, 2 Ocarina of Time
    char shortcut1[24];                 // OoT's two item shortcut slots (RT item enum values, "Empty" = none; GameData
    char shortcut2[24];                 // Enum #65 / #125). Not d-pad buttons; which button uses them isn't known
    // appended 2026-11-29, reader -> host: Link's tunic (PlayerStatus.EquipArmor, IsGet.Armor_Adult_Goron / _Zora).
    // Host -> reader request "tunic <Normal|Goron|Zora>" puts it on in OoT too (refused for child Link / not owned).
    std::uint8_t tunicsValid;           // 1 = tunic / tunicsOwned are known
    std::uint8_t tunic;                 // 0 Kokiri, 1 Goron, 2 Zora; always 0 for child Link (the reader keeps OoT's
                                        // child in the Kokiri tunic and gives the adult his tunic back)
    std::uint8_t tunicsOwned;           // bit 0 Goron Tunic found, bit 1 Zora Tunic (the Kokiri tunic always)
    std::uint8_t tunicPad[5];
    // appended 2026-12-01, reader -> host: d-pad up's head armor, the remake's mask system. PlayerStatus.EquipHeadArmor
    // (String64) names what OoT's d-pad up puts on - "Armor_GlassTruth" (the Lens of Truth) or "Armor_Child_Mask_<kind>"
    // - and PlayerStatus.IsActiveHeadArmor is set while it is on. Host -> reader request "head <GlassTruth|Mask_<kind>>"
    // puts it on d-pad up (written once it is off, as the boots; masks: owned, child Link only, as in OoT).
    std::uint8_t headValid;             // 1 = headArmor / headActive / masksOwned are known
    std::uint8_t headArmor;             // what d-pad up puts on: 0 nothing, 1 the Lens of Truth, 2 + k the mask kMaskKinds[k]
    std::uint8_t headActive;            // 1 = it is on now (PlayerStatus.IsActiveHeadArmor)
    std::uint8_t headPad;
    std::uint16_t masksOwned;           // bit k = IsGet.Armor_Child_Mask_<kMaskKinds[k]>
    std::uint8_t headPad2[2];
};
// The remake's masks (Armor_Child_Mask_<kind>: romfs Model/, UI/Tex/Icon); Amiibo0 is its Link mask, Amiibo1 Zelda's.
inline constexpr int kMaskCount = 10;
inline constexpr const char* kMaskKinds[kMaskCount] = {"Keaton", "Skull", "Spooky", "Bunny", "Goron",
                                                       "Zora",   "Gerudo", "Truth", "Amiibo0", "Amiibo1"};
static_assert(sizeof(ItemsBlock) == 56 + 32 * 112 + 112);  // slots at +56, requestSeq at +3640, songLock at +3680
static_assert(offsetof(ItemsBlock, songLock) == 3680);
static_assert(offsetof(ItemsBlock, shortcut1) == 3688);
static_assert(offsetof(ItemsBlock, tunicsValid) == 3736);
static_assert(offsetof(ItemsBlock, headValid) == 3744);

}  // namespace ootbridge
