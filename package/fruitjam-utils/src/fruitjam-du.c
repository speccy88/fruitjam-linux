// SPDX-License-Identifier: MIT
/*
 * Tiny recursive disk-usage helper for the Fruit Jam no-MMU image.
 */

#define _DEFAULT_SOURCE

#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "fruitjam-walk.h"

struct options {
	int summarize;
	int all;
	int bytes;
	int json;
};

struct walk_result {
	unsigned long long blocks_512;
	unsigned long long bytes;
};

static void usage(FILE *out)
{
	fprintf(out, "usage: fruitjam-du [-s] [-a] [-b] [json] [PATH...]\n");
}

static unsigned long long stat_blocks_512(const struct stat *st)
{
	unsigned long long size = (unsigned long long)st->st_size;

	if (st->st_blocks > 0)
		return (unsigned long long)st->st_blocks;
	return (size + 511ULL) / 512ULL;
}

static unsigned long long units_from_blocks(unsigned long long blocks_512,
					    int bytes)
{
	if (bytes)
		return blocks_512 * 512ULL;
	return (blocks_512 + 1ULL) / 2ULL;
}

static void json_string(const char *s)
{
	putchar('"');
	for (; s && *s; s++) {
		unsigned char c = (unsigned char)*s;

		if (c == '\\')
			fputs("\\\\", stdout);
		else if (c == '"')
			fputs("\\\"", stdout);
		else if (c == '\n')
			fputs("\\n", stdout);
		else if (c == '\r')
			fputs("\\r", stdout);
		else if (c == '\t')
			fputs("\\t", stdout);
		else if (c < 0x20)
			printf("\\u%04x", c);
		else
			putchar(c);
	}
	putchar('"');
}

static void print_entry(const char *path, const struct walk_result *res,
			const struct options *opts, int *first_json)
{
	unsigned long long value = units_from_blocks(res->blocks_512, opts->bytes);

	if (opts->json) {
		if (!*first_json)
			putchar(',');
		printf("{\"path\":");
		json_string(path);
		printf(",\"%s\":%llu", opts->bytes ? "bytes" : "kb", value);
		if (!opts->bytes)
			printf(",\"bytes\":%llu", res->bytes);
		printf("}");
		*first_json = 0;
	} else {
		printf("%llu\t%s\n", value, path);
	}
}

struct du_walk {
	const struct options *opts;
	int first_json;
	struct walk_result level[FJ_LEVELS];
};

static int count_entry(const char *path, const struct stat *st, unsigned depth, void *arg)
{
	struct du_walk *walk = arg;
	struct walk_result *total = &walk->level[depth];
	total->blocks_512 += stat_blocks_512(st);
	total->bytes += (unsigned long long)st->st_size;
	if (!depth || (!walk->opts->summarize && (walk->opts->all || S_ISDIR(st->st_mode))))
		print_entry(path, total, walk->opts, &walk->first_json);
	if (depth) {
		walk->level[depth - 1].blocks_512 += total->blocks_512;
		walk->level[depth - 1].bytes += total->bytes;
	}
	memset(total, 0, sizeof(*total));
	return 0;
}

int main(int argc, char **argv)
{
	struct options opts = { 0, 0, 0, 0 };
	int i;
	int paths = 0;
	static struct du_walk walk;
	walk.opts = &opts;
	walk.first_json = 1;
	int errors = 0;

	for (i = 1; i < argc; i++) {
		const char *arg = argv[i];

		if (!strcmp(arg, "-h") || !strcmp(arg, "--help")) {
			usage(stdout);
			return 0;
		}
		if (!strcmp(arg, "-s")) {
			opts.summarize = 1;
			continue;
		}
		if (!strcmp(arg, "-a")) {
			opts.all = 1;
			continue;
		}
		if (!strcmp(arg, "-b")) {
			opts.bytes = 1;
			continue;
		}
		if (!strcmp(arg, "json")) {
			opts.json = 1;
			continue;
		}
		break;
	}

	if (opts.json)
		printf("{\"unit\":\"%s\",\"entries\":[",
		       opts.bytes ? "bytes" : "kB");

	for (; i < argc; i++) {
		paths++;
		errors |= fj_walk(argv[i], 1, 0, count_entry, &walk);
	}
	if (!paths)
		errors |= fj_walk(".", 1, 0, count_entry, &walk);

	if (opts.json)
		printf("],\"ok\":%s}\n", errors ? "false" : "true");
	return errors ? 1 : 0;
}
