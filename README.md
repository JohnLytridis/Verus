[README.md](https://github.com/user-attachments/files/36872513/README.md)
# VERUS — Nema branch

A 64-bit (x86-64) kernel mainly written in C and Assembly. This branch is where **Nema**, the Verus filesystem, is being developed.

> **Work in progress:** Nema lives on a 4 MiB RAM disk, so all files are lost on reboot.

## Nema Features

- Create, read, write, append, delete and list files
- Names up to 63 bytes, case-sensitive, with spaces using quotes
- Copy-on-write saves: old contents stay until the new ones are saved
- Backup superblock and a check at boot
- Automated tests

## Commands

| Command | What it does |
| --- | --- |
| `ls` | List files and their sizes |
| `touch <file>` | Create an empty file |
| `cat <file>` | Show a file |
| `write <file> <text>` | Replace a file's contents |
| `append <file> <text>` | Add a line to a file |
| `rm <file>` | Delete a file |
| `nema` | Show filesystem status |

## Nema Versions

- 0.1 — Format and mount
- 0.2 — Files in the root folder

## Next

- Folders
- `mv`, `cp` and `df`
- Saving to a real disk

## Testing

You need `x86_64-elf-gcc`, `x86_64-elf-binutils`, `grub-mkrescue`, `xorriso` and QEMU.

```bash
cd verus
make run
```

To use another VM, run `make iso` and boot `verus.iso`.

To run the Nema tests:

```bash
cd verus
make nema-test
```

## License

Verus is licensed under [PolyForm Noncommercial 1.0.0](LICENSE).
Releases published under GPL 2.0 remain available under GPL 2.0.
The fonts have their own licenses (OFL-1.1 and GUST): see `verus/LICENSES/` and `verus/FONTS.md`.
