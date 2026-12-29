/* rkfpv config parser: the shipped rkfpv.conf loads, and the ISP values */
#include "config.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* a config file with these lines, loaded over the defaults */
static int load_text(rkfpv_config_t *c, const char *text)
{
	char path[64];
	snprintf(path, sizeof path, "/tmp/test_config_%d.conf", (int)getpid());
	FILE *f = fopen(path, "w");
	fputs(text, f);
	fclose(f);
	config_defaults(c);
	int r = config_load_file(c, path);
	unlink(path);
	return r;
}

static const char *cam = "sc3336";
static int check_combo(const char *size, const char *sensor, const char *fps,
		       int want_fixes, int w, int h, int f, int sw)
{
	rkfpv_config_t c;
	config_defaults(&c);
	if (config_set(&c, "size", size) || config_set(&c, "sensor", sensor) || config_set(&c, "fps", fps))
		return 1;
	int n = config_check(&c, sensor_by_name(cam));
	if (n != want_fixes || c.width != w || c.height != h || c.fps != f || c.sensor_w != sw) {
		printf("FAIL combo size=%s sensor=%s fps=%s: fixes %d -> %dx%d@%d sensor_w %d\n",
		       size, sensor, fps, n, c.width, c.height, c.fps, c.sensor_w);
		return 1;
	}
	return 0;
}
int main(int argc, char **argv) {
	(void)argc;
	rkfpv_config_t c; config_defaults(&c);
	int r = config_load_file(&c, argv[1]);
	isp_settings_t *i = &c.isp;
	printf("load=%d bri=%d sat=%d sharp=%d wb=%d exp=%d gain=%d flick=%d delay=%d damp=%d blc=%d hlc=%d nrs=%d nrt=%d dehaze=%d\n",
	       r, i->brightness, i->saturation, i->sharpness, i->wb, i->exp_max_ms, i->gain_max, i->antiflicker,
	       i->ae_delay, i->ae_damp, i->blc, i->hlc, i->nr_spatial, i->nr_temporal, i->dehaze);
	rkfpv_config_t d; config_defaults(&d);
	int bad = 0;
	bad |= config_set(&d, "isp_exp_max", "4") || d.isp.exp_max_ms != 4;
	bad |= config_set(&d, "isp_exp_max", "off") == 0;       /* off not allowed there */
	bad |= config_set(&d, "isp_exp_max", "34") == 0;
	bad |= config_set(&d, "isp_nr_temporal", "iq") || d.isp.nr_temporal != ISP_IQ;
	bad |= config_set(&d, "isp_antiflicker", "60") || d.isp.antiflicker != 60;
	bad |= config_set(&d, "isp_antiflicker", "55") == 0;
	bad |= config_set(&d, "isp_wb", "shade") || d.isp.wb != 3;
	bad |= config_set(&d, "isp_wb", "purple") == 0;
	bad |= d.dvr_osd != 1 || d.blackbox != 0 || d.blackbox_baud != 1500000 || d.blackbox_osd != 1;   /* defaults */
	bad |= config_set(&d, "dvr_osd", "0") || d.dvr_osd != 0;
	bad |= config_set(&d, "dvr_osd", "2") == 0;
	bad |= d.osd_ext_port != 0 || d.osd_ext_ttl_ms != 500;             /* defaults */
	bad |= config_set(&d, "osd_ext_port", "14580") || d.osd_ext_port != 14580;
	bad |= config_set(&d, "osd_ext_port", "65536") == 0;
	bad |= config_set(&d, "osd_ext_ttl_ms", "99") == 0;
	bad |= config_set(&d, "osd_ext_ttl_ms", "10000") || d.osd_ext_ttl_ms != 10000;
	bad |= d.frame_tap != 0 || d.frame_tap_fps != 10 || d.frame_tap_scale != 2;   /* defaults */
	bad |= config_set(&d, "frame_tap_fps", "31") == 0;
	bad |= config_set(&d, "frame_tap_scale", "4") || d.frame_tap_scale != 4;
	bad |= config_set(&d, "frame_tap_scale", "0") == 0;
	bad |= config_set(&d, "blackbox", "1") || d.blackbox != 1;
	bad |= config_set(&d, "blackbox_baud", "2000000") || d.blackbox_baud != 2000000;
	bad |= config_set(&d, "blackbox_baud", "3000000") == 0;
	/* only the rates bblog's serial_baud() can set */
	bad |= config_set(&d, "blackbox_baud", "921600") || d.blackbox_baud != 921600;
	bad |= config_set(&d, "blackbox_baud", "1000000") || d.blackbox_baud != 1000000;
	bad |= config_set(&d, "blackbox_baud", "250000") == 0 || d.blackbox_baud != 1000000;
	bad |= config_set(&d, "blackbox_baud", "1200000") == 0 || d.blackbox_baud != 1000000;
	bad |= config_set(&d, "blackbox_osd", "0") || d.blackbox_osd != 0;
	bad |= config_set(&d, "blackbox_osd", "2") == 0;
	bad |= d.dvr_usb != 0 || d.dvr_idle != 0;                   /* defaults */
	bad |= config_set(&d, "dvr_usb", "1") || d.dvr_usb != 1;
	bad |= config_set(&d, "dvr_idle", "1") || d.dvr_idle != 1;
	bad |= config_set(&d, "dvr_idle", "2") == 0;
	bad |= d.isp.metering != METER_BOTTOM_STRONG || d.isp.hlc != 50;   /* defaults */
	bad |= config_set(&d, "isp_metering", "bottom_strong") || d.isp.metering != METER_BOTTOM_STRONG;
	bad |= config_set(&d, "isp_metering", "iq") || d.isp.metering != ISP_IQ;
	bad |= config_set(&d, "isp_metering", "top") == 0;
	/* outdoor exposure keys: all iq by default; negative ev is a value, not iq */
	bad |= d.isp.ev != ISP_IQ || d.isp.ae_strategy != ISP_IQ ||
	       d.isp.drc != ISP_IQ || d.isp.gamma != ISP_IQ;
	bad |= config_set(&d, "isp_ev", "-1") || d.isp.ev != -1;
	bad |= config_set(&d, "isp_ev", "-30") || d.isp.ev != -30;
	bad |= config_set(&d, "isp_ev", "-101") == 0;
	bad |= config_set(&d, "isp_ev", "off") == 0;
	bad |= config_set(&d, "isp_ev", "iq") || d.isp.ev != ISP_IQ;
	bad |= config_set(&d, "isp_ae_strategy", "highlight") || d.isp.ae_strategy != AE_STRAT_HIGHLIGHT;
	bad |= config_set(&d, "isp_ae_strategy", "iq") || d.isp.ae_strategy != ISP_IQ;
	bad |= config_set(&d, "isp_ae_strategy", "auto") == 0;
	bad |= config_set(&d, "isp_drc", "50") || d.isp.drc != 50;
	bad |= config_set(&d, "isp_drc", "0") == 0;
	bad |= config_set(&d, "isp_gamma", "22") || d.isp.gamma != 22;
	bad |= config_set(&d, "isp_gamma", "9") == 0;	/* 0.9: below the range */
	bad |= config_set(&d, "isp_gamma", "off") == 0;
	printf("edge cases %s\n", bad ? "FAIL" : "ok");

	/* junk lines are ignored (logged, default kept), the rest still loads */
	rkfpv_config_t j;
	int jr = load_text(&j, "bitrate = 5000\nnosuchkey = 1\nfps = fast\njust words\n"
			   "blackbox_baud = 123456\ngop = 60\n");
	int jbad = jr != 4 || j.bitrate_kbps != 5000 || j.gop != 60 || j.fps != 30 ||
		   j.blackbox_baud != 1500000;
	jr = load_text(&j, "# only comments\n\n   \nsize = 1280x720\n");
	jbad |= jr != 0;
	config_defaults(&j);
	jbad |= config_load_file(&j, "/nonexistent/rkfpv.conf") != 0 || j.width != 1280;
	printf("junk lines %s\n", jbad ? "FAIL" : "ok");

	/* size / fps / sensor cross-check: bad combinations -> 1280x720@30 auto */
	int cbad = 0;
	cbad |= check_combo("1280x720", "auto", "30", 0, 1280, 720, 30, 0);
	cbad |= check_combo("1920x1080", "auto", "30", 0, 1920, 1080, 30, 0);
	cbad |= check_combo("2304x1296", "2304x1296", "25", 0, 2304, 1296, 25, 2304);
	cbad |= check_combo("1152x648", "1152x648", "60", 0, 1152, 648, 60, 1152);
	cbad |= check_combo("1152x648", "1152x648", "30", 0, 1152, 648, 30, 1152);
	cbad |= check_combo("2560x1440", "auto", "30", 1, 1280, 720, 30, 0);      /* larger than the sensor */
	cbad |= check_combo("1280x720", "1152x648", "60", 1, 1280, 720, 30, 0);   /* binned needs 1152x648 */
	cbad |= check_combo("960x540", "1152x648", "60", 1, 1280, 720, 30, 0);
	cbad |= check_combo("1280x720", "auto", "60", 1, 1280, 720, 30, 0);       /* > 30 fps needs binned */
	cbad |= check_combo("1152x648", "auto", "45", 1, 1280, 720, 30, 0);
	cbad |= check_combo("1152x648", "1152x648", "90", 1, 1280, 720, 30, 0);   /* no mode that fast */
	{
		rkfpv_config_t c;
		config_defaults(&c);
		config_set(&c, "size", "1152x648");
		config_set(&c, "sensor", "1152x648");
		config_set(&c, "dvr_size", "1920x1080");
		cbad |= config_check(&c, sensor_by_name(cam)) != 1 || c.dvr_width != 0 || c.width != 1152;
		config_set(&c, "dvr_size", "1152x648");
		cbad |= config_check(&c, sensor_by_name(cam)) != 0 || c.dvr_width != 1152;
	}
	cbad |= check_combo("1280x720", "1280x720", "120", 1, 1280, 720, 30, 0);  /* a GC2093 mode */
	cam = "gc2093";
	cbad |= check_combo("1280x720", "auto", "30", 0, 1280, 720, 30, 0);
	cbad |= check_combo("1920x1080", "auto", "60", 0, 1920, 1080, 60, 0);
	cbad |= check_combo("1280x720", "auto", "60", 0, 1280, 720, 60, 0);
	cbad |= check_combo("1280x720", "1280x720", "120", 0, 1280, 720, 120, 1280);
	cbad |= check_combo("1280x720", "auto", "120", 1, 1280, 720, 30, 0);      /* > 60 fps needs the crop */
	cbad |= check_combo("1920x1080", "1280x720", "60", 1, 1280, 720, 30, 0);
	cbad |= check_combo("2304x1296", "auto", "30", 1, 1280, 720, 30, 0);      /* left over from an SC3336 */
	cbad |= check_combo("1152x648", "1152x648", "60", 1, 1280, 720, 30, 0);
	cam = "sc3336";
	{
		char n[32];
		cbad |= !sensor_subdev_name("m00_b_gc2093 4-0037\n", n, sizeof n) || strcmp(n, "gc2093");
		cbad |= sensor_subdev_name("rockchip-csi2-dphy0\n", n, sizeof n);
		cbad |= sensor_subdev_name("rkisp-isp-subdev", n, sizeof n);
	}
	printf("size/fps/sensor check %s\n", cbad ? "FAIL" : "ok");
	bad |= jbad | cbad;
	return r || bad;
}
