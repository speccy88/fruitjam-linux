/* SPDX-License-Identifier: MIT */
/* Linux postorder directory walk for small no-MMU processes. Directory streams
 * from libc can allocate a full FAT cluster per level. Use bounded getdents64
 * batches and keep parent state off the bFLT stack. Never follow symlinks. */
#ifndef FRUITJAM_WALK_H
#define FRUITJAM_WALK_H

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#ifdef __linux__
struct fj_dirent64 {
	uint64_t ino;
	int64_t off;
	unsigned short reclen;
	unsigned char type;
	char name[];
};
#endif

struct fj_walk_frame {
	struct fj_walk_frame *parent;
	struct stat st;
	size_t pathlen;
#ifdef __linux__
	int fd, pos, end;
	union {
		uint64_t align;
		char data[512];
	} buf;
#else
	DIR *dir;
#endif
};

static int open_frame(struct fj_walk_frame *frame, const char *path)
{
	int fd = open(path, O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
	if (fd < 0)
		return -1;
#ifdef __linux__
	frame->fd = fd;
#else
	frame->dir = fdopendir(fd);
	if (!frame->dir) {
		close(fd);
		return -1;
	}
#endif
	return 0;
}

/* Return NULL with errno zero at end of directory. */
static const char *next_name(struct fj_walk_frame *frame)
{
	errno = 0;
#ifdef __linux__
	if (frame->pos == frame->end) {
		do {
			frame->end = syscall(SYS_getdents64, frame->fd, frame->buf.data,
					     sizeof(frame->buf.data));
		} while (frame->end < 0 && errno == EINTR);
		if (frame->end <= 0) {
			if (!frame->end)
				errno = 0;
			return NULL;
		}
		frame->pos = 0;
	}
	struct fj_dirent64 *entry = (void *)(frame->buf.data + frame->pos);
	frame->pos += entry->reclen;
	return entry->name;
#else
	struct dirent *entry = readdir(frame->dir);
	return entry ? entry->d_name : NULL;
#endif
}

static void close_frame(struct fj_walk_frame *frame)
{
#ifdef __linux__
	close(frame->fd);
#else
	closedir(frame->dir);
#endif
}

/* Enough levels for any path fitting this helper's pathname buffer. */
#define FJ_PATH_SIZE 512
#define FJ_LEVELS (FJ_PATH_SIZE / 2 + 2)
typedef int (*fj_visit)(const char *, const struct stat *, unsigned, void *);

static int fj_walk(const char *root, int recurse, int missing_ok, fj_visit visit, void *arg)
{
	char path[FJ_PATH_SIZE];
	struct fj_walk_frame *frame = NULL;
	unsigned depth = 0;
	int errors = 0;

	if (strlen(root) >= sizeof(path)) {
		fprintf(stderr, "%s: path too long\n", root);
		return 1;
	}
	strcpy(path, root);
	for (;;) {
		struct stat st;
		if (lstat(path, &st) < 0) {
			if (!missing_ok || errno != ENOENT) {
				perror(path);
				errors = 1;
			}
		} else if (!recurse || !S_ISDIR(st.st_mode)) {
			errors |= visit(path, &st, depth, arg);
		} else {
			struct fj_walk_frame *child = calloc(1, sizeof(*child));
			if (child && open_frame(child, path) == 0) {
				child->parent = frame;
				child->pathlen = strlen(path);
				child->st = st;
				frame = child;
				depth++;
			} else {
				perror(path);
				free(child);
				errors = 1;
			}
		}
		while (frame) {
			path[frame->pathlen] = '\0';
			const char *name = next_name(frame);
			if (!name) {
				struct fj_walk_frame *parent = frame->parent;
				if (errno) {
					perror(path);
					errors = 1;
				}
				close_frame(frame);
				errors |= visit(path, &frame->st, --depth, arg);
				free(frame);
				frame = parent;
				continue;
			}
			if (!strcmp(name, ".") || !strcmp(name, ".."))
				continue;
			size_t len = frame->pathlen;
			int slash = len && path[len - 1] != '/';
			if (len + slash + strlen(name) >= sizeof(path)) {
				fprintf(stderr, "%s/%s: path too long\n", path, name);
				errors = 1;
				continue;
			}
			if (slash)
				path[len++] = '/';
			strcpy(path + len, name);
			break;
		}
		if (!frame)
			return errors;
	}
}
#endif
