/* multiboot.c - native Multiboot2 tag walker.
 *
 * GRUB hands us EAX=MB2_MAGIC, EBX=pointer to the info structure.  There is
 * no fixed struct layout: the body is a sequence of 8-byte-aligned tags,
 * each starting with {u32 type, u32 size}.  We walk by `size` and skip
 * anything we don't understand. */
#include "multiboot.h"
#include <stddef.h>
#include <stdint.h>

#define ALIGN8(x) (((x) + 7) & ~7ULL)

/* Header of the whole structure: total_size u32, reserved u32, then tags. */
int mb2_parse(uint64_t mbi, mb2_info_t *out)
{
    const uint8_t *base = (const uint8_t *)(uintptr_t)mbi;

    *out = (mb2_info_t){0};

    if (mbi == 0)
        return -1;

    uint32_t total = *(const uint32_t *)base;
    if (total < 8)
        return -1;
    out->total_size = total;

    uint64_t off = 8;
    while (off + 8 <= total) {
        const mb2_tag_t *t = (const mb2_tag_t *)(base + off);
        uint32_t type = t->type;
        uint32_t size = t->size;

        if (size < 8 || off + size > total)
            break;
        if (type == MB2_TAG_END)
            break;

        switch (type) {
        case MB2_TAG_CMDLINE: {
            const char *s = (const char *)(base + off + 8);
            uint32_t len = 0;
            while (off + 8 + len < total && s[len] != '\0' && len < 4096)
                len++;
            out->cmdline_addr = mbi + off + 8;
            out->cmdline_len = len + 1;
            out->has_cmdline = 1;
            break;
        }
        case MB2_TAG_MEMINFO: {
            const mb2_meminfo_tag_t *m = (const mb2_meminfo_tag_t *)t;
            out->mem_lower_kib = m->mem_lower;
            out->mem_upper_kib = m->mem_upper;
            out->has_meminfo = 1;
            break;
        }
        case MB2_TAG_MMAP: {
            /* entry_size/version live after the {type,size} tag header */
            const mb2_mmap_tag_t *mm = (const mb2_mmap_tag_t *)((const uint8_t *)t + 8);
            uint32_t esz = mm->entry_size;
            uint64_t body = off + 8;      /* tag header */
            uint32_t n = 0;
            if (esz >= 24) {
                uint64_t ebody = body + 8;  /* entry_size + version */
                while (ebody + esz <= off + size) {
                    const uint8_t *e = base + ebody;
                    uint64_t addr = *(const uint64_t *)e;
                    uint64_t len = *(const uint64_t *)(e + 8);
                    if (addr == 0 && len == 0)
                        break;
                    n++;
                    ebody += esz;
                }
            }
            out->mmap_addr = mbi + off;
            out->mmap_entry_size = esz;
            out->mmap_count = n;
            out->has_mmap = (esz >= 24 && n > 0);
            break;
        }
        case MB2_TAG_FRAMEBUFFER: {
            const mb2_fb_tag_t *f = (const mb2_fb_tag_t *)t;
            out->fb_addr = f->addr;
            out->fb_pitch = f->pitch;
            out->fb_width = f->width;
            out->fb_height = f->height;
            out->fb_bpp = f->bpp;
            out->fb_type = f->fb_type;
            out->has_fb = 1;
            break;
        }
        default:
            break; /* unknown tag: skip via size */
        }

        off = ALIGN8(off + size);
        if (off >= total)
            break;
    }

    return 0;
}

/* The mmap tag body starts 8 bytes in (entry_size + version).  Entries are
 * entry_size bytes apart.  Entry: u64 addr, u64 len, u32 type, u32 reserved. */
static uint64_t mmap_entry(const mb2_info_t *mb2, uint32_t i)
{
    const uint8_t *tag = (const uint8_t *)(uintptr_t)mb2->mmap_addr;
    uint64_t body = (uint64_t)(uintptr_t)tag + 8 + 8; /* tag hdr + hdr fields */
    return body + (uint64_t)i * mb2->mmap_entry_size;
}

uint64_t mb2_mmap_entry_addr(const mb2_info_t *mb2, uint32_t i)
{
    return *(const uint64_t *)(uintptr_t)mmap_entry(mb2, i);
}

uint64_t mb2_mmap_entry_len(const mb2_info_t *mb2, uint32_t i)
{
    return *(const uint64_t *)(uintptr_t)(mmap_entry(mb2, i) + 8);
}

uint32_t mb2_mmap_entry_type(const mb2_info_t *mb2, uint32_t i)
{
    return *(const uint32_t *)(uintptr_t)(mmap_entry(mb2, i) + 16);
}