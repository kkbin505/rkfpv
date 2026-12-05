/* rkfpv config parser: the shipped rkfpv.conf loads, and the ISP values */
#include "config.h"
#include <stdio.h>
int main(int argc, char **argv) {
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
	bad |= d.isp.ev != ISP_IQ || d.isp.ae_strategy != ISP_IQ || d.isp.oe_ctrl != ISP_IQ ||
	       d.isp.drc != ISP_IQ || d.isp.gamma != ISP_IQ;
	bad |= config_set(&d, "isp_ev", "-1") || d.isp.ev != -1;
	bad |= config_set(&d, "isp_ev", "-30") || d.isp.ev != -30;
	bad |= config_set(&d, "isp_ev", "-101") == 0;
	bad |= config_set(&d, "isp_ev", "off") == 0;
	bad |= config_set(&d, "isp_ev", "iq") || d.isp.ev != ISP_IQ;
	bad |= config_set(&d, "isp_ae_strategy", "highlight") || d.isp.ae_strategy != AE_STRAT_HIGHLIGHT;
	bad |= config_set(&d, "isp_ae_strategy", "iq") || d.isp.ae_strategy != ISP_IQ;
	bad |= config_set(&d, "isp_ae_strategy", "auto") == 0;
	bad |= config_set(&d, "isp_oe_ctrl", "off") || d.isp.oe_ctrl != 0;
	bad |= config_set(&d, "isp_drc", "50") || d.isp.drc != 50;
	bad |= config_set(&d, "isp_drc", "0") == 0;
	bad |= config_set(&d, "isp_gamma", "0") || d.isp.gamma != 0;
	bad |= config_set(&d, "isp_gamma", "off") == 0;
	printf("edge cases %s\n", bad ? "FAIL" : "ok");
	return r || bad;
}
