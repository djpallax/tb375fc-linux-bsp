> Historical lab record for one 12 GiB PRC unit. Paths and device values are examples. See the [current hardware status](../README.md) before using it. Earlier camera bus assignments were superseded by the physical ID measurements.

# Cámara — medición desde archivos de Lineage (2026-11-21)

Fuente: builds/lineage24-aphelion/current.dts (en vivo, detector live) +
builds/lineage24-aphelion/modules/current (módulos vendor_dlkm/platform).

## Buses y estado
- i2c@11b73000 (i2c4, cámara trasera): fragment@50, clock-frequency 0xF4240 (~1 MHz), status okay
- i2c@11d00000 (i2c9, cámara frontal): fragment@49, status okay (400 kHz según nota anterior)

## Sensor trasera (sensor0@10)
- compatible: mediatek,imgsensor
- sensor-names: gc13a0_mipi_raw, ov13b10_mipi_raw  (la variante física de ESTA unidad aún no se confirma)
- reg 0x10, #thermal-sensor-cells 0
- pinctrl-names: mclk_off,mclk_2mA,mclk_4mA,mclk_6mA,mclk_8mA,avdd1_off,avdd1_on,dvdd1_off,dvdd1_on,rst_low,rst_high
- pinctrl-0..4 mclk (cam0), -5/6 avdd1 (cam0@2/3), -7/8 dvdd1 (cam0@4/5), -9/10 rst (cam0@0/1)
- dovdd-supply: &mt6368_vsim2 ; afvdd-supply: &mt6368_vibr
- clocks: topckgen idx 0x96,0x95,0xbd,0x94,0x93,0x8f,0x8e + mclk idx 0x0e
- clock-names: "6","12","13","19.2","24","26","52","mclk"
- status okay (phandle 0x5b); endpoint → seninf_csi_port_1_in (phandle 0x39)

## Sensor frontal (sensor1@10)
- compatible: mediatek,imgsensor
- sensor-names: s5k4h7_mipi_raw, sc820cs_mipi_raw
- reg 0x10, #thermal-sensor-cells 0
- pinctrl análogo cam1 (mclk/avdd1 cam1@0/1, dvdd1 cam1@2/3, rst cam1@4/5)
- dovdd-supply: &mt6368_vsim2
- clocks: topckgen idx 0x96,0x95,0xbd,0x94,0x93,0x8f,0x8e + mclk idx 0x10
- clock-names: ídem ("...","mclk")
- status okay (phandle 0x5c); endpoint → seninf_csi_port_0_in (phandle 0x38)

## Eeprom
- camera_eeprom0@50 (i2c4), camera_eeprom1@50 (i2c9), compatible mediatek,camera_eeprom, status okay
- AF: camera-af-main@c (i2c4), compatible mediatek,gt9772b, reg 0x0c, port → main_af_endpoint (mtk_composite_v4l2_2)

## Seninf
- fragment@46 target <&seninf_top>
- seninf_csi_port_0 (frontend): mediatek,seninf, csi-port 0, dphy-settle-delay-dt 0x11,
  nvmem-cells csi_efuse0, cell-name rg_csi → endpoint → sensor1_out
- seninf_csi_port_1 (rear): mediatek,seninf, csi-port 1, hs-trail-parameter 0x20,
  nvmem-cells csi_efuse1, cell-name rg_csi → endpoint → sensor0_out

## Módulos (vendor_dlkm + platform, 1220 total)
- imgsensor.ko, imgsensor-glue.ko, camera_dpe_isp7sp.ko, mtk-cam-isp7sp.ko,
  mtk_imgsys_isp7sp.ko, camera_af_media.ko, camera_eeprom_v4l2.ko, camera_pda.ko,
  oplus_camera_ois_power.ko, oplus_cam_event_report.ko, oplus_sensor_deviceinfo.ko,
  oplus_sensor_feedback.ko, sensorhub.ko, mtk_jpeg.ko,
  clk-mt6897-cam.ko (platform), mediatek-drm (platform)
- Los .ko oplus_camera_* (gt9764v, dw9800s, sy7806e, jd5516w, ...) son para OTRAS
  variantes de sensor; no son de gc13a0/ov13b10/s5k4h7/sc820cs.

## Firmware
- vendor.img: lib3a.ccu (motor 3A) + librerías tuning para gc13a0/ov13b10/s5k4h7/sc820cs
  (de la sesión anterior; no re-verificado en este dump).

## Implicación para el port nativo (Arch)
Pista clara de lo que falta instalar: driver imgsensor + glue, mtk-cam-isp7sp/
mtk_imgsys_isp7sp, clk-mt6897-cam, camera_af_media (gt9772b), camera_eeprom,
config seninf (ports 0/1 + nvmem csi_efuse0/1), pinctrl MTK para cam0/cam1,
topckgen (idx 0x96/0x95/0xbd/0x94/0x93/0x8f/0x8e + 0x0e rear / 0x10 front),
reguladores vsim2/vibr, sensor-names y el dtsi de cámara completo.
