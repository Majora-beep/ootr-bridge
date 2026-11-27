#pragma once
// OoT item menu block (docs/ITEMS.md): the reader publishes Link's items (ownership, counts, what is on the RT button)
// for the host's OoT-style item menu, and takes the host's "put this item on RT" requests, which it writes into OoT's
// GameData (the RT item Enum flag). Separate mapping from the main Block so neither side's layout changes.
//
// Reader -> host: everything up to `slots` (seqlock `seq`: odd while being written).
// Host -> reader: `requestValue` then `requestSeq` (+1 per request); the reader answers in ackSeq / ackResult.

#include <atomic>
#include <cstdint>

namespace ootbridge {

inline constexpr const wchar_t* kItemsMappingName = L"Local\\OoTBridge_Items_v1";
inline constexpr std::uint32_t kItemsMagic = 0x4D455449;  // "ITEM"
inline constexpr std::uint32_t kItemsVersion = 1;
inline constexpr std::uint32_t kMaxItemSlots = 32;

struct ItemSlot {              // one cell of the menu grid (tools/item_menu_catalog.json order)
    char value[24];            // the RT item enum value ("Bow", "Longshot", "BottleA"); "" = an empty cell
    char icon[40];             // romfs UI/Tex/Icon name ("Item_Bottle_Fairy"), a sprite in OoTBridgeItemMenu.txt
    char name[40];             // display name, also a label sprite
    std::int32_t count;        // shown on the icon; -1 = none
    std::uint8_t owned;        // Link has it
    std::uint8_t usable;       // owned and usable at Link's current age (OoT greys the rest)
    std::uint8_t ageBlocked;   // 1 = adult can't use it, 2 = child can't
    std::uint8_t pad;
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
    std::uint32_t reserved;
};
static_assert(sizeof(ItemsBlock) == 56 + 32 * 112 + 40);  // slots at +56, requestSeq at +3640

}  // namespace ootbridge
