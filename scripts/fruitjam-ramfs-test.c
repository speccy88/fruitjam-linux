/* SPDX-License-Identifier: MIT */
/* On-board regression for the no-MMU scratch budget and real shared mappings.
 * Run with a private, empty directory on one bounded scratch mount. */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/statvfs.h>
#include <unistd.h>

static void check(int ok, const char *what)
{
	if (!ok) {
		perror(what);
		exit(1);
	}
}

static struct statvfs space(void)
{
	struct statvfs s;
	check(statvfs(".", &s) == 0, "statvfs");
	return s;
}

int main(int argc, char **argv)
{
	char name[] = "mapping-XXXXXX";
	check(argc == 2 && chdir(argv[1]) == 0, "scratch directory");
	struct statvfs before = space();
	check(before.f_blocks && before.f_blocks <= 64 && before.f_bavail >= 4,
	      "expected a bounded scratch mount");
	size_t page = before.f_bsize;
	int fd = mkstemp(name);
	check(fd >= 0, "mkstemp");
	check(ftruncate(fd, page * 2) == 0, "expand for MAP_SHARED");
	char *map = mmap(NULL, page * 2, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	check(map != MAP_FAILED, "mmap");
	map[page] = 'Q';
	char byte;
	check(pread(fd, &byte, 1, page) == 1 && byte == 'Q', "shared readback");
	check(space().f_bavail + 3 == before.f_bavail, "data and inode accounting");
	check(ftruncate(fd, page * (before.f_blocks + 1)) < 0 && errno == ENOSPC,
	      "oversized ftruncate");
	check(pwrite(fd, "!", 1, page * before.f_blocks) < 0 && errno == ENOSPC,
	      "sparse write");
	check(map[page] == 'Q' && space().f_bavail + 3 == before.f_bavail,
	      "failed growth preserved data and budget");
	check(unlink(name) == 0 && close(fd) == 0, "unlink open mapping");
	check(map[page] == 'Q' && space().f_bavail + 3 == before.f_bavail,
	      "unlinked mapping retained its charge");
	check(munmap(map, page * 2) == 0, "munmap");
	check(space().f_bavail == before.f_bavail, "reclaimed final reference");

	unsigned count = 0;
	for (; count <= before.f_blocks; count++) {
		char path[24];
		snprintf(path, sizeof(path), "empty-%u", count);
		fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
		if (fd < 0) {
			check(errno == ENOSPC, "inode capacity");
			break;
		}
		check(close(fd) == 0, "close");
	}
	check(count == before.f_bavail && !space().f_bavail, "bounded empty files");
	while (count) {
		char path[24];
		snprintf(path, sizeof(path), "empty-%u", --count);
		check(unlink(path) == 0, "cleanup");
	}
	check(space().f_bavail == before.f_bavail, "reclaimed inode budget");
	puts("shared mmap, sparse writes, truncate, unlink and inode capacity passed");
	return 0;
}
