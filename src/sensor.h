#ifndef SENSOR_H
#define SENSOR_H

/* The cameras rkfpv knows and their modes (kernel driver supported_modes).
 * files/fpv (sensor_modes) has the same list for the settings. */
typedef struct {
	const char *name;               /* as in the driver: "sc3336" */
	int full_w, full_h, full_fps;   /* sensor = auto: the driver's first mode;
					 * any size up to it, any rate up to full_fps */
	int fast_w, fast_h, fast_fps;   /* high frame rate mode, size = this size only */
	const char *fast_what;
} sensor_info_t;

/* by driver name; NULL: unknown */
const sensor_info_t *sensor_by_name(const char *name);
/* the camera the kernel found; SC3336 (the default camera) when there is
 * none or it is not in the table */
const sensor_info_t *sensor_detect(void);
/* "m00_b_gc2093 4-0037" -> "gc2093"; 0 = not a sensor subdev */
int sensor_subdev_name(const char *subdev, char *out, int len);

#endif
