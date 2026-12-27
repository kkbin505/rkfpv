#!/usr/bin/env python3
"""Make a mono OV9281 IQ file (ISP21) from an IMX462 one.

  mkiq.py imx462_WS-IMX462-A_default.json ov9281_RPI-OV9281_default.json

Exposure, gain and black level are the OV9281's; every colour step is off.
Noise reduction, sharpening and gamma are the source file's: not tuned.
"""
import json
import sys

d = json.load(open(sys.argv[1]))
s = d["sensor_calib"]
s["resolution"] = {"width": 1280, "height": 720}
# gain register = 16 x gain, 1x .. 15.5x
s["Gain2Reg"] = {"GainMode": "EXPGAIN_MODE_LINEAR",
                 "GainRange": [1, 15.5, 16, 0, 1, 16, 248], "GainRange_len": 7}
s["CISGainSet"]["CISAgainRange"] = {"Min": 1, "Max": 15.5}
s["CISTimeSet"]["Linear"].update(CISTimeRegMin=4, CISLinTimeRegMaxFac={"fCoeff": [1, 25]})
s["CISExpUpdate"]["Linear"].update(time_update=2, gain_update=2)

for scene in d["main_scene"]:
    for sub in scene["sub_scene"]:
        q = sub["scene_isp21"]
        blc = q["ablc_calib"]["BlcTuningPara"]["BLC_Data"]
        for ch in ("R_Channel", "Gr_Channel", "Gb_Channel", "B_Channel"):
            blc[ch] = [256.0] * len(blc[ch])        # 0x40 of 10 bits, in 12 bits
        wb = q["wb_v21"]
        wb["control"]["mode"] = "CALIB_WB_MODE_MANUAL"
        wb["manualPara"]["mode"] = "CALIB_MWB_MODE_WBGAIN"
        wb["manualPara"]["cfg"]["mwbGain"] = [1.0, 1.0, 1.0, 1.0]
        q["ccm_calib"]["control"]["enable"] = 0
        q["lut3d_calib"]["common"]["enable"] = 0
        q["cnr_v1"]["TuningPara"]["enable"] = 0
        q["colorAsGrey"]["param"]["enable"] = 1
        # lens shading: off, but the tables must name this resolution
        lsc = q["lsc_v2"]
        lsc["common"]["enable"] = 0
        for r in lsc["common"]["resolutionAll"]:
            if r["name"] == "1920x1080":
                r["name"] = "1280x720"
                r["lsc_sect_size_x"] = [80] * 16
                r["lsc_sect_size_y"] = [45] * 16
        for t in lsc["tbl"]["tableAll"]:
            if t["resolution"] == "1920x1080":
                t["resolution"] = "1280x720"
                t["name"] = t["name"].replace("1920x1080", "1280x720")
json.dump(d, open(sys.argv[2], "w"), indent=1)
