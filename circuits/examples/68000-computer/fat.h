/* A FAT16 file system on the CompactFlash card, in its root folder only. The card holds one volume from its first
   sector, with no partition table, as a large floppy disk would. */
#ifndef FAT_H
#define FAT_H

#include "hardware.h"

static u8 sector[512];       /* the sector of the folder or of a file */
static u8 fat_sector[512];   /* the sector of the table now in memory */
static u32 fat_cached = ~0UL;
static int mounted;
static u32 fat_start, fat_sectors, root_start, root_sectors, data_start, clusters;
static u16 per_cluster;

static u16 get16(const u8 *p) { return p[0] | p[1] << 8; }
static u32 get32(const u8 *p) { return get16(p) | (u32)get16(p + 2) << 16; }
static void set16(u8 *p, u16 v) { p[0] = v, p[1] = v >> 8; }
static void set32(u8 *p, u32 v) { set16(p, v), set16(p + 2, v >> 16); }

/* ---- the card, in LBA mode, a sector at a time */
static int cf_wait(void) {
    u32 start = ticks;
    while (CF(7) & 0x80)
        if (ticks - start > 2 * TICKS_PER_SECOND)
            return 0;
    return !(CF(7) & 1);
}

static int cf_command(u32 lba, u8 command) {
    if (!cf_wait())
        return 0;
    CF(2) = 1;
    CF(3) = lba;
    CF(4) = lba >> 8;
    CF(5) = lba >> 16;
    CF(6) = 0xe0 | ((lba >> 24) & 15);
    CF(7) = command;
    if (!cf_wait())
        return 0;
    while (!(CF(7) & 8))
        ;
    return 1;
}

static int cf_read(u32 lba, u8 *buf) {
    if (!cf_command(lba, 0x20))
        return 0;
    for (int i = 0; i < 512; i += 2) {
        u16 w = CF_DATA;
        buf[i] = w >> 8, buf[i + 1] = w;
    }
    return 1;
}

static int cf_write(u32 lba, const u8 *buf) {
    if (!cf_command(lba, 0x30))
        return 0;
    for (int i = 0; i < 512; i += 2)
        CF_DATA = buf[i] << 8 | buf[i + 1];
    return cf_wait();
}

/* The sectors of the card, from IDENTIFY DEVICE. */
static u32 cf_size(void) {
    if (!cf_wait())
        return 0;
    CF(6) = 0xe0;
    CF(7) = 0xec;
    if (!cf_wait())
        return 0;
    u32 size = 0;
    for (int i = 0; i < 256; i++) {
        u16 w = CF_DATA; /* the words of IDENTIFY are little-endian too: the wiring swaps them */
        w = w >> 8 | w << 8;
        if (i == 60)
            size = w;
        if (i == 61)
            size |= (u32)w << 16;
    }
    return size;
}

/* ---- the volume */
static int mount(void) {
    mounted = 0;
    fat_cached = ~0UL;
    if (!cf_read(0, sector) || get16(sector + 510) != 0xaa55 || get16(sector + 11) != 512)
        return 0;
    per_cluster = sector[13];
    fat_start = get16(sector + 14);
    fat_sectors = get16(sector + 22);
    root_start = fat_start + fat_sectors * sector[16];
    root_sectors = get16(sector + 17) / 16;
    data_start = root_start + root_sectors;
    u32 total = get16(sector + 19) ? get16(sector + 19) : get32(sector + 32);
    clusters = (total - data_start) / per_cluster;
    mounted = per_cluster && clusters >= 4085;
    return mounted;
}

static int format(void) {
    u32 total = cf_size();
    if (total < 8192)
        return 0;
    u16 spc = 1;
    while ((total / spc) > 65000)
        spc <<= 1;
    u32 fats = ((total / spc) * 2 + 511) / 512;
    memset(sector, 0, 512);
    sector[0] = 0xeb, sector[1] = 0x3c, sector[2] = 0x90;
    memcpy(sector + 3, "THESEUS ", 8);
    set16(sector + 11, 512);
    sector[13] = spc;
    set16(sector + 14, 1);      /* reserved sectors: this one */
    sector[16] = 2;             /* tables */
    set16(sector + 17, 512);    /* folder entries */
    if (total < 65536)
        set16(sector + 19, total);
    else
        set32(sector + 32, total);
    sector[21] = 0xf8;
    set16(sector + 22, fats);
    set16(sector + 24, 32);
    set16(sector + 26, 64);
    sector[36] = 0x80;
    sector[38] = 0x29;
    set32(sector + 39, ticks);
    memcpy(sector + 43, "NO NAME    FAT16   ", 19);
    set16(sector + 510, 0xaa55);
    if (!cf_write(0, sector))
        return 0;
    memset(sector, 0, 512);
    for (u32 s = 1; s < 1 + 2 * fats + 32; s++)
        if (!cf_write(s, sector))
            return 0;
    sector[0] = 0xf8, sector[1] = 0xff, sector[2] = 0xff, sector[3] = 0xff; /* clusters 0 and 1 */
    if (!cf_write(1, sector) || !cf_write(1 + fats, sector))
        return 0;
    return mount();
}

/* ---- the table */
static u16 fat_get(u16 cluster) {
    u32 s = fat_start + cluster / 256;
    if (s != fat_cached) {
        cf_read(s, fat_sector);
        fat_cached = s;
    }
    return get16(fat_sector + (cluster % 256) * 2);
}

static void fat_set(u16 cluster, u16 v) {
    fat_get(cluster);
    set16(fat_sector + (cluster % 256) * 2, v);
    cf_write(fat_cached, fat_sector);
    cf_write(fat_cached + fat_sectors, fat_sector);
}

static u16 fat_free(void) {
    for (u32 c = 2; c < clusters + 2; c++)
        if (fat_get(c) == 0)
            return c;
    return 0;
}

static u32 cluster_sector(u16 c) { return data_start + (u32)(c - 2) * per_cluster; }

/* ---- the root folder */
/* NAME.EXT as the folder writes it: eleven characters, padded with spaces. BAS when there is no extension. */
static int short_name(const char *name, u8 *out) {
    memset(out, ' ', 11);
    int i = 0, n = 0;
    while (name[i] && name[i] != '.' && n < 8) {
        char c = name[i++];
        out[n++] = c >= 'a' && c <= 'z' ? c - 32 : c;
    }
    while (name[i] && name[i] != '.')
        i++;
    if (!n)
        return 0;
    if (name[i] == '.') {
        i++;
        for (n = 8; name[i] && n < 11; i++)
            out[n++] = name[i] >= 'a' && name[i] <= 'z' ? name[i] - 32 : name[i];
    } else
        memcpy(out + 8, "BAS", 3);
    return 1;
}

/* The entry of `name`, or with `name` 0 the first free one: its sector, kept in `sector`, and its offset. */
static int find_entry(const u8 *name, u32 *where, int *offset) {
    for (u32 s = root_start; s < root_start + root_sectors; s++) {
        if (!cf_read(s, sector))
            return 0;
        for (int i = 0; i < 512; i += 32) {
            u8 first = sector[i];
            if (name ? (first != 0 && first != 0xe5 && !(sector[i + 11] & 0x18) && !memcmp(sector + i, name, 11))
                     : (first == 0 || first == 0xe5)) {
                *where = s, *offset = i;
                return 1;
            }
            if (name && first == 0)
                return 0;
        }
    }
    return 0;
}

static void list_files(void) {
    int count = 0;
    for (u32 s = root_start; s < root_start + root_sectors; s++) {
        if (!cf_read(s, sector))
            return;
        for (int i = 0; i < 512; i += 32) {
            if (sector[i] == 0) {
                s = root_start + root_sectors;
                break;
            }
            if (sector[i] == 0xe5 || (sector[i + 11] & 0x18))
                continue;
            for (int k = 0; k < 8; k++)
                if (sector[i + k] != ' ')
                    putch(sector[i + k]);
            putch('.');
            for (int k = 8; k < 11; k++)
                if (sector[i + k] != ' ')
                    putch(sector[i + k]);
            puts_("  ");
            put_number(get32(sector + i + 28));
            puts_("\r\n");
            count++;
        }
    }
    put_number(count);
    puts_(" file(s)\r\n");
}

static int delete_file(const char *name) {
    u8 n[11];
    u32 where;
    int at;
    if (!short_name(name, n) || !find_entry(n, &where, &at))
        return 0;
    u16 c = get16(sector + at + 26);
    sector[at] = 0xe5;
    cf_write(where, sector);
    while (c >= 2 && c < 0xfff8) {
        u16 next = fat_get(c);
        fat_set(c, 0);
        c = next;
    }
    return 1;
}

static int save_file(const char *name, const u8 *data, u32 length) {
    u8 n[11];
    u32 where;
    int at;
    if (!short_name(name, n))
        return 0;
    delete_file(name);
    u16 first = 0, last = 0;
    for (u32 done = 0; done < length;) {
        u16 c = fat_free();
        if (!c)
            return 0;
        fat_set(c, 0xffff);
        if (last)
            fat_set(last, c);
        else
            first = c;
        last = c;
        for (u16 k = 0; k < per_cluster && done < length; k++, done += 512) {
            memset(sector, 0, 512);
            memcpy(sector, data + done, length - done < 512 ? length - done : 512);
            if (!cf_write(cluster_sector(c) + k, sector))
                return 0;
        }
    }
    if (!find_entry(0, &where, &at))
        return 0;
    memset(sector + at, 0, 32);
    memcpy(sector + at, n, 11);
    sector[at + 11] = 0x20;
    set16(sector + at + 26, first);
    set32(sector + at + 28, length);
    return cf_write(where, sector);
}

/* Reads `name` into `data`, at most `room` bytes. -1 when it is not there. */
static long load_file(const char *name, u8 *data, u32 room) {
    u8 n[11];
    u32 where;
    int at;
    if (!short_name(name, n) || !find_entry(n, &where, &at))
        return -1;
    u32 length = get32(sector + at + 28);
    u16 c = get16(sector + at + 26);
    if (length > room)
        return -1;
    for (u32 done = 0; done < length && c >= 2 && c < 0xfff8; c = fat_get(c))
        for (u16 k = 0; k < per_cluster && done < length; k++, done += 512) {
            if (!cf_read(cluster_sector(c) + k, sector))
                return -1;
            memcpy(data + done, sector, length - done < 512 ? length - done : 512);
        }
    return length;
}

#endif
