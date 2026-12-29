#include "sensor.h"

#include <stdio.h>
#include <string.h>

static const sensor_info_t sensors[] = {
	/* 1152x648: 2x2 binning, full field of view (docs/sc3336-60fps.md) */
	{ "sc3336", 2304, 1296, 30, 1152, 648, 60, "2x2 binning" },
	/* 1280x720: centre crop, 2/3 of the field of view (docs/gc2093.md) */
	{ "gc2093", 1920, 1080, 60, 1280, 720, 120, "centre crop" },
};

const sensor_info_t *sensor_by_name(const char *name)
{
	for (unsigned i = 0; i < sizeof(sensors) / sizeof(sensors[0]); i++)
		if (!strcmp(sensors[i].name, name))
			return &sensors[i];
	return NULL;
}

/* Rockchip sensor subdevs are named "m<NN>_<f|b>_<sensor> <bus>-<addr>" */
int sensor_subdev_name(const char *subdev, char *out, int len)
{
	unsigned n;
	char side, name[32];
	if (sscanf(subdev, "m%2u_%c_%31[^ \n]", &n, &side, name) != 3 || (side != 'f' && side != 'b'))
		return 0;
	snprintf(out, (size_t)len, "%s", name);
	return 1;
}

const sensor_info_t *sensor_detect(void)
{
	char path[64], line[64], name[32];
	for (int i = 0; i < 16; i++) {
		snprintf(path, sizeof(path), "/sys/class/video4linux/v4l-subdev%d/name", i);
		FILE *f = fopen(path, "r");
		if (!f)
			continue;
		int ok = fgets(line, sizeof(line), f) != NULL;
		fclose(f);
		if (ok && sensor_subdev_name(line, name, sizeof(name))) {
			const sensor_info_t *s = sensor_by_name(name);
			if (s)
				return s;
		}
	}
	return &sensors[0];
}
