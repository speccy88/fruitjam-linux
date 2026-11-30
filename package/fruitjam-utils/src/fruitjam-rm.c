// SPDX-License-Identifier: MIT
/*
 * Tiny rm for the Fruit Jam no-MMU image.
 *
 * BusyBox-derived standalone applet builds can fail as "applet not found" when
 * argv[0] and the generated applet table disagree. Keep rm as a direct helper
 * because shell examples and interactive cleanup need it to be boring.
 */

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "fruitjam-walk.h"

static int opt_force;
static int opt_recursive;

static void usage(void)
{
	fprintf(stderr, "usage: rm [-f] [-r|-R] FILE...\n");
}

static int remove_entry(const char *path, const struct stat *st, unsigned depth, void *arg)
{
	(void)depth;
	(void)arg;
	if (S_ISDIR(st->st_mode) && !opt_recursive) {
		fprintf(stderr, "rm: cannot remove '%s': is a directory\n", path);
		return 1;
	}
	if ((S_ISDIR(st->st_mode) ? rmdir(path) : unlink(path)) == 0 ||
	    (opt_force && errno == ENOENT))
		return 0;
	perror(path);
	return 1;
}

static int parse_options(const char *arg)
{
	size_t i;

	if (!strcmp(arg, "--"))
		return 1;
	if (arg[0] != '-' || !arg[1])
		return 0;
	for (i = 1; arg[i]; i++) {
		if (arg[i] == 'f')
			opt_force = 1;
		else if (arg[i] == 'r' || arg[i] == 'R')
			opt_recursive = 1;
		else {
			fprintf(stderr, "rm: bad option -- %c\n", arg[i]);
			return -1;
		}
	}
	return 1;
}

static int remove_operand(const char *arg)
{
	char path[FJ_PATH_SIZE];
	size_t len = strlen(arg);
	int trailing_slash = len && arg[len - 1] == '/';
	while (len > 1 && arg[len - 1] == '/')
		len--;
	if (len >= sizeof(path)) {
		fprintf(stderr, "rm: path too long: %s\n", arg);
		return 1;
	}
	memcpy(path, arg, len);
	path[len] = '\0';
	const char *base = strrchr(path, '/');
	base = base ? base + 1 : path;
	if (!strcmp(path, "/") || !strcmp(base, ".") || !strcmp(base, "..")) {
		fprintf(stderr, "rm: refusing to remove '%s'\n", arg);
		return 1;
	}
	struct stat st;
	if (trailing_slash && lstat(path, &st) == 0 && !S_ISDIR(st.st_mode)) {
		fprintf(stderr, "rm: not a directory: %s\n", arg);
		return 1;
	}
	return fj_walk(path, opt_recursive, opt_force, remove_entry, NULL);
}

int main(int argc, char **argv)
{
	int i;
	int first_path;
	int ret = 0;

	for (i = 1; i < argc; i++) {
		int parsed = parse_options(argv[i]);

		if (parsed < 0) {
			usage();
			return 1;
		}
		if (!parsed)
			break;
		if (!strcmp(argv[i], "--")) {
			i++;
			break;
		}
	}
	first_path = i;
	if (first_path >= argc) {
		if (!opt_force) {
			usage();
			return 1;
		}
		return 0;
	}

	for (i = first_path; i < argc; i++) {
		if (remove_operand(argv[i]))
			ret = 1;
	}
	return ret;
}
