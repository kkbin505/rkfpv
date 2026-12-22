/*
 * IQ file with fallback, shared by rkfpv and rkcam. A custom IQ directory
 * (fpv iq: /userdata/iq) must never cost the video:
 *  - rkaiq fails to start with it -> start again with the stock IQ;
 *  - it crashed or hung the video program twice in a row (<dir>/.tries,
 *    cleared at the first encoded frame) -> the stock IQ for this start.
 * /tmp/isp.status tells `fpv iq status` which directory runs and why.
 */
#ifndef IQ_H
#define IQ_H

#define ISP_STATUS "/tmp/isp.status"

/* isp_start() with dir (the setting) and stock (the board's stock IQ
 * directory); writes the status file. Returns isp_start()'s result. */
int iq_start(const char *dir, const char *stock, int fps, int mirror, int flip,
	     int sensor_w, int sensor_h);

/* the first frame was encoded: the custom IQ works */
void iq_first_frame(void);

/* stopped by a signal before the first frame (not a crash, not a hang):
 * this start says nothing about the custom IQ file */
void iq_stopped_early(void);

#endif
