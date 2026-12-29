# Research map

| Question | Evidence and next step |
|---|---|
| Can Linux capture images? | [Camera handoff](CAMERA.md) and [journal](../../bringup/CAMARA.md). Fix shared display translation before first-frame DMA. |
| Why do sensors fail? | [Peripheral journal](../../bringup/PERIFERICOS.md) and [SCP checker](../../scripts/check-scp-layout.py). The embedded DTB needs the reservations of the LK slot that boots it. LK A loads the SCP firmware. Its release from reset is untested in Linux. Sensor samples and automatic rotation remain unverified in Linux. |
| What about fingerprint? | The GF3956 on SPI1 is associated with goodix_tee in Android. Establish what the trusted environment implements before designing a Linux backend. No biometric enrollment or templates are distributed. |
| How does the display reach HDMI? | [USB-C lab record](../../bringup/HUB-USB-C.md) and [DRM integration](../../bringup/usb-c-dp-drm.dtsi). Separate HPD, routing, image output, USB data and power-role tests. |
| How can video be reproduced? | [VDEC, VA-API and Firefox](../../bringup/VIDEO-Y-ESTABILIDAD.md). Test sustained VP9 playback and network recovery independently. |
| Which audio channels work? | [Audio and power measurements](../../bringup/PERIFERICOS.md). Slots 1 and 3 on the left, 2 and 4 on the right. Stereo capture on AIN0/AIN2. Physical mic positions remain open. Screen-off consumption does not establish suspend. |
| Why are radios missing? | [Early bring-up](../../bringup/README.md) and [recovery](../history/RESTORE.md). Check normal LK boot, reserved memory, complete overlays and matching modules. |
| What changed during boot development? | [Arch and UFS](../history/ARCH.md), [kernel rebuilds](../history/BUILD.md), [UEFI and GRUB trials](../history/UEFI.md). The older notes retain lab paths and historical failures. |

The latest measured result for a given profile takes precedence over the
initial inventory. Historical commands may reference absent private files.
