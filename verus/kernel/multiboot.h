/* multiboot.h - Multiboot 1 information structures (Multiboot spec 0.6.96, section 3.3) */
#ifndef MULTIBOOT_H
#define MULTIBOOT_H

#include <stdint.h>

#define MULTIBOOT_BOOTLOADER_MAGIC 0x2BADB002u

/* multiboot_info_t.flags */
#define MB_INFO_MEMORY       (1u << 0)    /* mem_lower / mem_upper valid        */
#define MB_INFO_BOOTDEV      (1u << 1)
#define MB_INFO_CMDLINE      (1u << 2)
#define MB_INFO_MODS         (1u << 3)    /* mods_count / mods_addr valid       */
#define MB_INFO_AOUT_SYMS    (1u << 4)
#define MB_INFO_ELF_SHDR     (1u << 5)    /* syms[] describe the ELF section hdr table */
#define MB_INFO_MMAP         (1u << 6)    /* mmap_length / mmap_addr valid      */
#define MB_INFO_DRIVES       (1u << 7)
#define MB_INFO_CONFIG       (1u << 8)
#define MB_INFO_LOADER_NAME  (1u << 9)
#define MB_INFO_APM          (1u << 10)
#define MB_INFO_VBE          (1u << 11)
#define MB_INFO_FRAMEBUFFER  (1u << 12)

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

/* One memory-map entry.  `size` does NOT include itself, so the next entry
 * starts at (address + size + 4). */
typedef struct {
    uint32_t size;
    uint64_t base, len;
    uint32_t type;                         /* MB_MEM_* */
} __attribute__((packed)) multiboot_mmap_entry_t;

#define MB_MEM_AVAILABLE 1u
#define MB_MEM_RESERVED  2u
#define MB_MEM_ACPI_RECLAIMABLE 3u
#define MB_MEM_ACPI_NVS  4u
#define MB_MEM_BAD       5u

typedef struct {
    uint32_t mod_start, mod_end, string, reserved;
} __attribute__((packed)) multiboot_module_t;

#endif
