# Nema 0.1
- 4 MiB RAM disk with 4 KiB blocks, behind `disk_read` / `disk_write`.
- Format: superblock and backup (checksummed), free-block bitmap, 1024-entry table, empty root.
- Mount: formats only a completely blank disk, repairs one bad superblock, leaves damaged disks untouched.
- Shell command `nema` shows the status. Tests: `make nema-test`.
