# Toybox on the Fruit Jam Hosted profile

The November 29, 2026 cross-build compared three installed BusyBox-based standalone utilities with Toybox 0.8.15. The aim was to find savings that also help an 8 MiB no-MMU machine run programs over SSH.

| Command | Installed file | Toybox file | Installed launch mapping | Toybox launch mapping | Contiguous block, installed / Toybox |
| --- | ---: | ---: | ---: | ---: | ---: |
| `cat` | 79,888 B | 47,528 B | 92 KiB | 68 KiB | 128 / 128 KiB |
| `ls` | 82,388 B | 80,996 B | 96 KiB | 104 KiB | 128 / 128 KiB |
| `ifconfig` | 85,372 B | 91,860 B | 100 KiB | 112 KiB | 128 / 128 KiB |
| All three in one Toybox executable | 247,648 B total | 117,420 B | 92–100 KiB per command | 136 KiB for each command | 128 / 256 KiB |

File sizes are bytes in the rootfs before filesystem compression. The mapping estimate uses the 6.15 bFLT loader calculation, a 4 KiB stack, and 256 bytes for arguments, environment, and pointer tables. All tested files carried bFLT flags `0x3`. The next power of two above the page-aligned mapping is the buddy allocator's initial contiguous block requirement. Heap growth, dynamic I/O buffers, and kernel-side allocations are additional.

The combined build saves 130,228 file bytes and doubles the minimum block class. The individual `cat` saves 32,360 file bytes. It still needs a 128 KiB block and introduces a second libc configuration for a command already available as a shell applet. The hosted image keeps the BusyBox utilities. Enabling interface status and removing an unused shell from the standalone BusyBox `ifconfig` reduced it by 20,908 bytes. On the board it reports the C6 MAC, DHCP address and packet counters. The three Toybox commands passed host Linux checks for copying a file, listing it, and reading the loopback configuration.

## Reproduction

1. Use the saved image's `rootfs.tar` for the installed `bin/cat`, `bin/ls`, and `sbin/ifconfig`. Use the Fruit Jam Buildroot RV32/uClibc compiler and Toybox tag `0.8.15`, commit `a57b091d05ec366dcd4dd737784c03761cb6a4b1`.
2. Stock Toybox unconditionally includes `wctype.h`. The existing toolchain disables `UCLIBC_HAS_WCHAR`. In a separate sysroot, rebuild uClibc 1.0.52 with its existing target configuration plus `UCLIBC_HAS_WCHAR=y`. Keep locale and pthread support disabled. In Toybox `lib/portability.c`, use its existing random-device fallback for uClibc, which has `sys/random.h` but lacks `getentropy()`. In `main.c`, compile the UTF-8 locale-override block only when `LC_CTYPE_MASK` is defined.
3. Start each candidate from `make allnoconfig`. Enable `TOYBOX_FORCE_NOMMU`, disable `TOYBOX_FORK`, enable only `CAT`, `LS`, or `IFCONFIG`, and disable the `TOYBOX` multiplexer. For the combined case, enable the three commands and the multiplexer. Run `scripts/make.sh` with the relocated sysroot, `CROSS_COMPILE` pointing to the Buildroot compiler prefix, `NOSTRIP=1`, `CFLAGS="-Os -g0 -fPIC -D_LARGEFILE_SOURCE -D_LARGEFILE64_SOURCE -D_FILE_OFFSET_BITS=64"`, and `LDFLAGS="-Wl,-elf2flt=-r -static"`. Use `flthdr -s 4096` on each result.
4. Read the big-endian bFLT header. On this kernel the launch mapping for these RAM-linked executables is `PAGE_ALIGN(data_end + max(bss_end - data_end + stack_size + 256, 4 * reloc_count))`, with 4096-byte pages. Compare the required block class with `/proc/buddyinfo` at the time a process is started.

[Toybox releases and source](https://landley.net/toybox/) · [Toybox standalone and cross-build instructions](https://landley.net/toybox/faq.html) · [Linux 6.15 bFLT loader](https://github.com/torvalds/linux/blob/v6.15/fs/binfmt_flat.c)
