// SPDX-License-Identifier: MIT
/*
 * Fruit Jam ADC reader.
 *
 * The matching kernel helper exposes RP2350B ADC readings in sysfs because the
 * no-MMU userspace /dev/mem path cannot access the ADC register window.
 */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define FRUITJAM_ADC_SYSFS_DEFAULT "/sys/bus/platform/devices/400a0000.adc"
#define FRUITJAM_ADC_BASE_GPIO 40u
#define FRUITJAM_ADC_TEMP_CH 8u

static void usage(FILE *out)
{
	fprintf(out,
		"usage: fruitjam-adc [read [CHANNEL|temp]] [--samples N]\n"
		"\n"
		"CHANNEL 0-7 maps to GPIO40-GPIO47 on RP2350B; channel 0 is Fruit Jam A0.\n");
}

static int parse_channel(const char *arg, unsigned int *channel)
{
	char *end;
	unsigned long value;

	if (!arg) {
		*channel = 0;
		return 0;
	}

	if (!strcmp(arg, "temp")) {
		*channel = FRUITJAM_ADC_TEMP_CH;
		return 0;
	}

	errno = 0;
	value = strtoul(arg, &end, 0);
	if (errno || end == arg || *end || value > FRUITJAM_ADC_TEMP_CH) {
		fprintf(stderr, "fruitjam-adc: invalid channel '%s'\n", arg);
		return -1;
	}

	*channel = (unsigned int)value;
	return 0;
}

static int parse_samples(int argc, char **argv, int first, int *samples)
{
	int i;

	*samples = 1;
	for (i = first; i < argc; i++) {
		if (!strcmp(argv[i], "--samples")) {
			char *end;
			long value;

			if (i + 1 >= argc) {
				fprintf(stderr, "fruitjam-adc: --samples needs a value\n");
				return -1;
			}
			errno = 0;
			value = strtol(argv[++i], &end, 0);
			if (errno || *end || value < 1 || value > 1000) {
				fprintf(stderr, "fruitjam-adc: invalid sample count\n");
				return -1;
			}
			*samples = (int)value;
		} else {
			fprintf(stderr, "fruitjam-adc: unknown argument '%s'\n", argv[i]);
			return -1;
		}
	}
	return 0;
}

static int adc_dir_at(int parent, const char *name, const char *attr)
{
	int fd = openat(parent, name, O_RDONLY | O_DIRECTORY);
	struct stat st;

	if (fd >= 0 && fstatat(fd, attr, &st, 0) < 0) {
		close(fd);
		return -1;
	}
	return fd;
}

static int find_adc_sysfs(const char *attr)
{
	const char *env = getenv("FRUITJAM_ADC_SYSFS");
	int fd = env ? adc_dir_at(AT_FDCWD, env, attr) : -1;
	if (fd < 0)
		fd = adc_dir_at(AT_FDCWD, FRUITJAM_ADC_SYSFS_DEFAULT, attr);
	if (fd >= 0)
		return fd;

	DIR *d = opendir("/sys/bus/platform/devices");
	if (d) {
		struct dirent *de;
		while ((de = readdir(d))) {
			if (de->d_name[0] != '.')
				fd = adc_dir_at(dirfd(d), de->d_name, attr);
			if (fd >= 0)
				break;
		}
		closedir(d);
	}
	if (fd < 0)
		fprintf(stderr, "fruitjam-adc: ADC sysfs attribute '%s' not found\n", attr);
	return fd;
}

static int read_uint_attr(int dir, const char *attr, unsigned int *value)
{
	char buf[64];
	FILE *fp;
	char *end;
	unsigned long parsed;

	int fd = openat(dir, attr, O_RDONLY);
	fp = fd >= 0 ? fdopen(fd, "r") : NULL;
	if (!fp) {
		fprintf(stderr, "fruitjam-adc: open %s: %s\n", attr, strerror(errno));
		if (fd >= 0) close(fd);
		return -1;
	}
	if (!fgets(buf, sizeof(buf), fp)) {
		fprintf(stderr, "fruitjam-adc: read %s failed\n", attr);
		fclose(fp);
		return -1;
	}
	fclose(fp);

	errno = 0;
	parsed = strtoul(buf, &end, 0);
	if (errno || (end == buf)) {
		fprintf(stderr, "fruitjam-adc: invalid value from %s\n", attr);
		return -1;
	}

	*value = (unsigned int)parsed;
	return 0;
}

int main(int argc, char **argv)
{
	unsigned int channel = 0;
	int samples;
	int arg = 1;
	int i;
	char raw_attr[16];
	char mv_attr[24];
	int sysfs;

	if (argc > 1 && (!strcmp(argv[1], "-h") || !strcmp(argv[1], "--help"))) {
		usage(stdout);
		return 0;
	}

	if (argc > 1 && !strcmp(argv[1], "read"))
		arg++;
	if (arg < argc && strncmp(argv[arg], "--", 2) &&
	    parse_channel(argv[arg++], &channel) < 0) {
		usage(stderr);
		return 1;
	}
	if (parse_samples(argc, argv, arg, &samples) < 0) {
		usage(stderr);
		return 1;
	}

	snprintf(raw_attr, sizeof(raw_attr), "raw%u", channel);
	snprintf(mv_attr, sizeof(mv_attr), "millivolts%u", channel);
	sysfs = find_adc_sysfs(raw_attr);
	if (sysfs < 0)
		return 1;

	for (i = 0; i < samples; i++) {
		unsigned int raw;
		unsigned int mv;

		if (read_uint_attr(sysfs, raw_attr, &raw) < 0 ||
		    read_uint_attr(sysfs, mv_attr, &mv) < 0)
			return 1;

		if (channel == FRUITJAM_ADC_TEMP_CH)
			printf("temp adc%u raw %u millivolts %u\n", channel, raw, mv);
		else
			printf("gpio%u adc%u raw %u millivolts %u\n",
			       FRUITJAM_ADC_BASE_GPIO + channel, channel, raw, mv);
	}

	return 0;
}
