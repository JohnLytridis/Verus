/* multiboot.h - Multiboot2 tag constants (Multiboot2 spec) + tag walker API.
 *
 * There is no MB1-style struct: GRUB hands over EAX=0x36D76289, EBX = pointer
 * to an MB2 information structure made of 8-byte-aligned tags.  Walk tags by
 * `size`; skip anything unknown. */
#ifndef MULTIBOOT_H
#define MULTIBOOT_H

#include <stdint.h>

#define MB2_MAGIC 0x36D76289u

/* Tag types we care about.  Everything else is skipped via `size`. */
#define MB2_TAG_END        0u
#define MB2_TAG_CMDLINE    1u
#define MB2_TAG_BOOTLOAD   2u
#define MB2_TAG_MODULE     3u
#define MB2_TAG_MEMINFO    4u
#define MB2_TAG_BOOTDEV    5u
#define MB2_TAG_MMAP       6u
#define MB2_TAG_FRAMEBUFFER 8u
#define MB2_TAG_ACPI_OLD   14u
#define MB2_TAG_LOADBASE   21u

/* Common tag header: type u32, size u32 (size includes the header).
 * Every tag starts at an 8-byte-aligned address. */
typedef struct {
    uint32_t type;
    uint32_t size;
} mb2_tag_t;

/* Type 6 (mmap): entry_size u32 (=24), entry_version u32 (=0), then
 * entry_size-sized entries.  Entry layout: u64 addr, u64 len, u32 type,
 * u32 reserved.  Do NOT assume 20-byte entries -- use entry_size. */
typedef struct {
    uint32_t entry_size;
    uint32_t entry_version;
    /* followed by entries */
} __attribute__((packed)) mb2_mmap_tag_t;

#define MB2_MMAP_AVAIL 1u
#define MB2_MMAP_RESERVED 2u
#define MB2_MMAP_ACPI_RECLAIM 3u
#define MB2_MMAP_ACPI_NVS 4u
#define MB2_MMAP_BAD 5u

/* Type 4 (basic meminfo): sizes in KiB. */
typedef struct {
    uint32_t type;
    uint32_t size;
    uint32_t mem_lower;
    uint32_t mem_upper;
} __attribute__((packed)) mb2_meminfo_tag_t;

/* Type 8 (framebuffer): 32-byte tag. */
typedef struct {
    uint32_t type;
    uint32_t size;
    uint64_t addr;
    uint32_t pitch;
    uint32_t width;
    uint32_t height;
    uint8_t  bpp;
    uint8_t  fb_type;   /* 1 = EGA-compatible, 2 = CGA, 3 = VGA */
    uint16_t pad;
} __attribute__((packed)) mb2_fb_tag_t;

/* Parsed state, filled by mb2_parse(). */
typedef struct {
    uint64_t total_size;
    uint32_t mem_lower_kib;
    uint32_t mem_upper_kib;
    int      has_meminfo;
    uint64_t mmap_addr;          /* pointer to the mmap tag, 0 if absent */
    uint32_t mmap_entry_size;
    uint32_t mmap_count;
    int      has_mmap;
    uint64_t fb_addr;            /* 0 if absent */
    uint32_t fb_pitch, fb_width, fb_height;
    uint8_t  fb_bpp, fb_type;
    int      has_fb;
    uint64_t cmdline_addr;       /* 0 if absent */
    uint32_t cmdline_len;        /* includes NUL */
    int      has_cmdline;
} mb2_info_t;

/* Parse the MB2 info structure at `mbi` into `out`.  Returns 0 on success,
 * -1 if the pointer/total_size look wrong. */
int mb2_parse(uint64_t mbi, mb2_info_t *out);

/* Convenience getters (valid after a successful mb2_parse). */
uint64_t mb2_mmap_entry_addr(const mb2_info_t *mb2, uint32_t i);
uint64_t mb2_mmap_entry_len(const mb2_info_t *mb2, uint32_t i);
uint32_t mb2_mmap_entry_type(const mb2_info_t *mb2, uint32_t i);

/* ---- Legacy MB1 structs, kept only so pmm.c/fb.c/mem.c still build until
 * T2 rewrites them.  Delete after T2. ---- */
#define MULTIBOOT_BOOTLOADER_MAGIC 0x2BADB002u

#define MB_INFO_MEMORY       (1u << 0)
#define MB_INFO_BOOTDEV      (1u << 1)
#define MB_INFO_CMDLINE      (1u << 2)
#define MB_INFO_MODS         (1u << 3)
#define MB_INFO_AOUT_SYMS    (1u << 4)
#define MB_INFO_ELF_SHDR     (1u << 5)
#define MB_INFO_MMAP         (1u << 6)
#define MB_INFO_DRIVES       (1u << 7)
#define MB_INFO_CONFIG       (1u << 8)
#define MB_INFO_LOADER_NAME  (1u << 9)
#define MB_INFO_APM          (1u << 10)
#define MB_INFO_VBE          (1u << 11)
#define MB_INFO_FRAMEBUFFER  (1u << 12)

#define MB_MEM_AVAILABLE 1u
#define MB_MEM_RESERVED  2u
#define MB_MEM_ACPI_RECLAIMABLE 3u
#define MB_MEM_ACPI_NVS  4u
#define MB_MEM_BAD       5u

typedef struct {
    uint32_t flags, mem_lower, mem_upper, boot_device, cmdline;
    uint32_t mods_count, mods_addr, syms[4];
    uint32_t mmap_length, mmap_addr, drives_length, drives_addr;
    uint32_t config_table, boot_loader_name, apm_table;
    uint32_t vbe_control_info, vbe_mode_info;
    uint16_t vbe_mode, vbe_iface_seg, vbe_iface_off, vbe_iface_len;
    uint64_t fb_addr;
    uint32_t fb_pitch, fb_width, fb_height;
    uint8_t  fb_bpp, fb_type;
} __attribute__((packed)) multiboot_info_t;

typedef struct {
    uint32_t size;
    uint64_t base, len;
    uint32_t type;
} __attribute__((packed)) multiboot_mmap_entry_t;

typedef struct {
    uint32_t mod_start, mod_end, string, reserved;
} __attribute__((packed)) multiboot_module_t;

#endif