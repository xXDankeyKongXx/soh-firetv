// Host test for equip_rows.h (no game code), from soh/:
//   gcc -std=c11 -I src/overlays/misc/ovl_kaleido_scope dank_assets/tests/equip_rows_test.c -o /tmp/ert && /tmp/ert
#include "equip_rows.h"

#include <stdio.h>

static int sFailed = 0;
#define CHECK(c)                                               \
    do {                                                       \
        if (!(c)) {                                            \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            sFailed++;                                         \
        }                                                      \
    } while (0)

// inventory.equipment bits: row r, inventory index i -> bit r * 4 + i (shields are row 1)
#define OWN(row, value) (1 << ((row) * 4 + (value) - 1))
#define SHIELDS 1
#define SWORDS 0

static int Entries(unsigned owned, int row, int* v) {
    return EquipRows_Entries(owned, row, v);
}

int main(void) {
    int v[EQUIP_ROWS_MAX_ENTRIES];

    // Without the Hero's Shield the shield row is vanilla: Deku, Hylian, Mirror, owned or not.
    CHECK(Entries(0, SHIELDS, v) == 3 && v[0] == 1 && v[1] == 2 && v[2] == 3);
    CHECK(Entries(OWN(SHIELDS, 1) | OWN(SHIELDS, 2) | OWN(SHIELDS, 3), SHIELDS, v) == 3 && v[2] == 3);

    // Three acquired with the Hero's Shield: it takes the Mirror Shield's empty slot, no scrolling.
    unsigned dhh = OWN(SHIELDS, 1) | OWN(SHIELDS, 2) | OWN(SHIELDS, 4);
    CHECK(Entries(dhh, SHIELDS, v) == 3 && v[0] == 1 && v[1] == 2 && v[2] == 4);
    CHECK(EquipRows_MaxScroll(dhh, SHIELDS) == 0);
    CHECK(EquipRows_ValueAt(dhh, SHIELDS, 0, 3) == 4);
    CHECK(EquipRows_ColumnOf(dhh, SHIELDS, 0, 4) == 3);
    CHECK(EquipRows_ColumnOf(dhh, SHIELDS, 0, 3) == 0); // the Mirror Shield isn't in the row

    // Only the Hero's Shield: the empty slots before it stay where they were.
    CHECK(Entries(OWN(SHIELDS, 4), SHIELDS, v) == 3 && v[0] == 1 && v[1] == 2 && v[2] == 4);

    // All four acquired: the row scrolls by one.
    unsigned all = dhh | OWN(SHIELDS, 3);
    CHECK(Entries(all, SHIELDS, v) == 4);
    CHECK(EquipRows_MaxScroll(all, SHIELDS) == 1);
    CHECK(EquipRows_ValueAt(all, SHIELDS, 0, 1) == 1 && EquipRows_ValueAt(all, SHIELDS, 0, 3) == 3);
    CHECK(EquipRows_ValueAt(all, SHIELDS, 1, 1) == 2 && EquipRows_ValueAt(all, SHIELDS, 1, 3) == 4);
    CHECK(EquipRows_ColumnOf(all, SHIELDS, 0, 4) == 0 && EquipRows_ColumnOf(all, SHIELDS, 1, 4) == 3);
    CHECK(EquipRows_ColumnOf(all, SHIELDS, 1, 1) == 0 && EquipRows_ColumnOf(all, SHIELDS, 1, 2) == 1);

    // A scroll the row no longer has is ignored; the upgrade column and no value have no entry.
    CHECK(EquipRows_ValueAt(dhh, SHIELDS, 1, 1) == 1);
    CHECK(EquipRows_ValueAt(all, SHIELDS, 0, 0) == 0);
    CHECK(EquipRows_ColumnOf(all, SHIELDS, 0, 0) == 0);

    // Rows without extra items are untouched (the sword row's fourth bit is the broken Giant's Knife).
    CHECK(Entries(0xF, SWORDS, v) == 3 && v[0] == 1 && v[1] == 2 && v[2] == 3);
    CHECK(EquipRows_MaxScroll(0xFFFF, SWORDS) == 0 && EquipRows_MaxScroll(0xFFFF, 2) == 0);

    printf(sFailed ? "%d failed\n" : "all passed\n", sFailed);
    return sFailed != 0;
}
