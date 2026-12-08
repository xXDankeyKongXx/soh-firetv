#ifndef EQUIP_ROWS_H
#define EQUIP_ROWS_H

// dank-oot-mod: the Equipment Subscreen's sword / shield / tunic / boots rows with more than three items.
// A row shows three item slots. Its entries are the equip values in order (1..3 the vanilla items, then the
// row's extras: the Hero's Shield is the shield row's value 4). Un-acquired entries past three are dropped,
// last first, so an extra takes the place of a vanilla item Link doesn't have; with more than three acquired
// the row scrolls left and right. No game headers: dank_assets/tests/equip_rows_test.c runs it on the host.
//
// `owned` is inventory.equipment: row r's equip value v is owned when bit r * 4 + v - 1 is set.

#define EQUIP_ROWS_MAX_ENTRIES 4

// Extra items past the three vanilla ones, per row (sword, shield, tunic, boots).
static inline int EquipRows_ExtraCount(int row) {
    return (row == 1) ? 1 : 0;
}

static inline int EquipRows_Owned(unsigned owned, int row, int value) {
    return (owned >> (row * 4 + value - 1)) & 1;
}

// Fills `values` with the row's entries and returns how many there are (3 or more).
static inline int EquipRows_Entries(unsigned owned, int row, int* values) {
    int n = 0;
    for (int v = 1; v <= 3 + EquipRows_ExtraCount(row); v++) {
        values[n++] = v;
    }
    while (n > 3) {
        int drop = -1;
        for (int i = n - 1; i >= 0; i--) {
            if (!EquipRows_Owned(owned, row, values[i])) {
                drop = i;
                break;
            }
        }
        if (drop < 0) {
            break;
        }
        for (int i = drop; i < n - 1; i++) {
            values[i] = values[i + 1];
        }
        n--;
    }
    return n;
}

static inline int EquipRows_MaxScroll(unsigned owned, int row) {
    int values[EQUIP_ROWS_MAX_ENTRIES];
    return EquipRows_Entries(owned, row, values) - 3;
}

static inline int EquipRows_ClampScroll(unsigned owned, int row, int scroll) {
    int max = EquipRows_MaxScroll(owned, row);
    return (scroll < 0) ? 0 : (scroll > max) ? max : scroll;
}

// The equip value shown in item column x (1..3), or 0.
static inline int EquipRows_ValueAt(unsigned owned, int row, int scroll, int x) {
    int values[EQUIP_ROWS_MAX_ENTRIES];
    int n = EquipRows_Entries(owned, row, values);
    int i = x - 1 + EquipRows_ClampScroll(owned, row, scroll);

    if ((x < 1) || (x > 3) || (i >= n)) {
        return 0;
    }
    return values[i];
}

// The item column (1..3) showing an equip value, or 0 when it is scrolled out of view or not in the row.
static inline int EquipRows_ColumnOf(unsigned owned, int row, int scroll, int value) {
    for (int x = 1; x <= 3; x++) {
        if ((value != 0) && (EquipRows_ValueAt(owned, row, scroll, x) == value)) {
            return x;
        }
    }
    return 0;
}

#endif
