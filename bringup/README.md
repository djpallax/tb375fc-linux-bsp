> Historical lab record for one 12 GiB PRC unit. Paths and device values are examples. See the [current hardware status](../README.md) before using it. Earlier camera bus assignments were superseded by the physical ID measurements.

# TB375FC display and touch bring-up

See [PERIFERICOS.md](PERIFERICOS.md) for the current hardware inventory,
tuning points and verification status for each peripheral.

The saved SPI2 stages progress from controller only, through the VDDIO regulator, to enumeration without a panel follower. The touch-enum image booted on the 12 GiB PRC tablet with its bootloader framebuffer. The NT36532 module and evdev then registered a touchscreen and a stylus. A 102,960-byte capture contained 4,290 arm64 input records, including multitouch X/Y and tracking IDs. Pen contact remains to be measured.

The Arch root needs the original `novatek_ts_fw_boe.bin` and `novatek_ts_fw_tm.bin` from this tablet’s Lineage `/vendor/firmware`, installed in `/usr/lib/firmware/lenovo/tb375fc/`. The driver selects the file from its panel ID GPIO when probing and uploads it to controller SRAM when an evdev client opens the device. The current test root has an explicit `install ... /bin/false` rule for Novatek, so manual probing there uses `modprobe --ignore-install novatek-nvt-spi`.

The regular `scripts/build-native-arch.sh` accepts one or more overlay paths after the output directory. Use `bringup/spi2-touch-enum.dtsi` for the proven touch stage. Append `bringup/native-display.dtsi` to add the MediaTek scanout and DSI graph, panel, PWM backlight and touch panel follower. The display graph is adapted from the local buntOS reference. Build into a separate directory, sign the 64 MiB boot image with `scripts/sign-boot.sh` and use `scripts/boot-trial-b.sh` from fastbootd A. Keep the known-good signed image available for rollback. The selector in OrangeFox requires reenrolling its profile with the new boot hash after validating an image.

## Native display result

The display stage with SPM enabled loaded the DSI PHY, MMSYS, PWM, panel and MediaTek DRM in that order. The kernel exposed a connected and enabled DSI connector at 2944 × 1840. fb0 switched to mediatekdrmfb and the operator confirmed the login was visible. The backlight reported both test settings, 65 and 75, and was restored to 75. With native DSI active, the touchscreen capture yielded 12,192 input records and ten live slots within one SYN_REPORT frame.

The files in `display-userspace/` reproduce the load order. Overlay them on the Arch root with root ownership, then enable `tb375fc-display.service`. The unit checks that the panel DT node is enabled. The modprobe rules suppress early autoload of the display stack so its initialization order stays explicit.

## Wi-Fi and thermal control

The radio overlay `wifi-prc-12g.dtsi` is for the measured 12 GiB PRC LK configuration. Its addressed firmware reservation and DMA window were checked against the FDT passed by LK in normal boot. The kernel removes the radio nodes if either value differs. Normal boot supplied the firmware at `0x8cc00000` and 20 MiB of DMA space at `0x8d900000`. Recovery mode supplied neither. OrangeFox therefore selects B and requests a normal boot.

Extract the per-device calibration with `debugfs -R 'dump /APCFG/APRDEB/WIFI wifi-nvram.bin' nvdata.bin` from a backup of the same tablet. Install it mode 0600 as `/usr/lib/firmware/lenovo/tb375fc/wifi-nvram.bin`. Patch 0006 sets the aggregate MT7921 SoC RX completion mask required by Linux 7.3. After building the kernel, build matching modules with `make -C <source> O=<output> ARCH=arm64 LLVM=1 modules`. Install the corrected `mt7921soc.ko` along with its dependencies, run `depmod -a`, and overlay `wifi-userspace/` as root. The test loaded the fixed module and obtained 44 BSS records with `iw` from the signed Arch Linux ARM package, 13 on 2.4 GHz and 31 on 5 GHz. No association was attempted. [Arch Linux ARM iw](https://archlinuxarm.org/packages/aarch64/iw)

Append `lvts.dtsi` and the private include generated with `python3 scripts/thermal-calibration.py <live-lk.dtb> <private-calibration.dtsi>`. The generator reads calibration from LK; keep the generated include with that unit’s other device-specific inputs. The native kernel registered the calibrated LVTS monitors and three cpufreq cooling devices. CPU0 rose from 40.4 to 46.8 °C under five seconds of one-core load and returned to about 40.0 °C. CPU zones exposed passive trip points at 85 °C and critical points at 115 °C. GPU/APU sensor reads returned ENODATA while their domains were off.

## GPU and combined boot

Add `gpu-prc-12g.dtsi` after the overlays above. GPUEB requires the shared memory that LK reserved for the unit, checked by patch 0007. Panthor loads `arm/mali/arch11.8/mali_csffw.bin` from the existing Arch firmware tree. The tested G615 reported ID `b8a31030`, six shader cores, CSF interface 2.8.0 and a usable `/dev/dri/renderD128`. The `panthor-probe.c` program queries GPU and CSF information and creates a GPU VM. Compile it against the output of the same kernel's `make headers_install`. While runtime power was temporarily forced on, the two GPU sensors reported 43.8 and 43.0 °C. Runtime power control was restored afterward. [Upstream Mali firmware](https://kernel.googlesource.com/pub/scm/linux/kernel/git/firmware/linux-firmware.git/+/930ef9046e3848df688d98b7d5e68154b031dc66)

The combined build uses these overlays in order, after the stock `ufs-stage.dtsi` included by the build script. Treat these compiled images as unit-specific because they include LK calibration.

```bash
umask 077
python3 scripts/thermal-calibration.py "$lk_fdt" "$private/thermal-calibration.dtsi"
scripts/build-native-arch.sh "$linux" "$lk_fdt" "$archroot_partuuid" "$out" \
    bringup/spi2-touch-enum.dtsi bringup/native-display.dtsi \
    bringup/wifi-prc-12g.dtsi bringup/lvts.dtsi bringup/gpu-prc-12g.dtsi \
    "$private/thermal-calibration.dtsi"
make -C "$linux" O="$out" ARCH=arm64 LLVM=1 -j12 modules
scripts/sign-boot.sh "$out/boot-arch.img" "$private/linux-development.pem" "$signed/boot.img"
```

Overlay `display-userspace/`, `wifi-userspace/` and `gpu-userspace/` on Arch as root. After installing the firmware, the Wi-Fi calibration and the matching modules, enable `tb375fc-display.service`, `tb375fc-wifi.service` and `tb375fc-gpu.service`. Pair the signed image with the OrangeFox version that starts B normally. Re-enroll the new boot profile with `scripts/boot-profile.py` and `scripts/install-console-recovery.sh`. The recovery repacker and build steps are in the OrangeFox branch.

The GPU check covers the kernel, power controller, firmware and render interface. Rendering with Mesa and desktop integration are separate verification steps. The thermal test sampled temperatures and cooling-device registration without heating the tablet to the passive or critical trip points.

On the combined image, OrangeFox verified B's boot profile and booted Linux in normal mode. LineageOS A also completed boot after installing the recovery update. A subsequent ordinary reboot of Arch started the display, Wi-Fi and GPU services automatically. The same boot exposed the Novatek input devices, `wlan0` and `renderD128`. A second Wi-Fi scan returned 34 BSS records, 12 on 2.4 GHz and 22 on 5 GHz. The final Panthor VM query succeeded again.

A full in-tree build produced 1,702 modules. The tablet received the corrected MT7921 SoC module from that build, its checksum was verified before installation, and depmod resolved its seven dependencies. A further reboot again brought up the three services, wlan0 with running firmware, both Novatek devices, and a successful Panthor VM query.

## Bluetooth and local maintenance

Append `bluetooth.dtsi` to the combined overlays. The controller shares CONNSYS with Wi-Fi, so use the normal LK boot path and bring up Wi-Fi first. Install the distribution's signed BlueZ packages and overlay `bluetooth-userspace/`. Enable `tb375fc-bluetooth.service`. If HCI reports an unconfigured controller, the service assigns a per-installation locally administered address stored mode 0600. Do not share that file across installs. The hardware test reached HCI, reported WMT calibration status 0, and discovered seven devices including both BLE and classic Bluetooth. Pairing and audio profiles are independent tests.

For wireless lab access, the board config enables the AF_ALG hash, symmetric cipher and AEAD interfaces and key DH operations required by iwd. The USB serial login from the host uses:

```bash
picocom -b 115200 /dev/serial/by-id/usb-TB375FC_Arch_Linux_ARM_console-if00
```

From the tablet's serial shell:

```bash
iwctl station wlan0 scan
iwctl station wlan0 get-networks
iwctl station wlan0 connect 'SSID'
ip -4 -br addr show dev wlan0
```

Enter the passphrase at iwd's prompt. Exit picocom with Ctrl+A then Ctrl+X. Test access from the host over the agreed Wi-Fi network before unplugging the serial cable. The lab SSH service uses an Ed25519 public key and port 2222, with password authentication disabled.

### microSD, battery and USB-C bring-up

Append `microsd.dtsi` and `battery-monitor.dtsi` to the native board overlay
list. The microSD trial uses the Lenovo card-detect polarity and starts at
25 MHz without a 1.8 V switch. Check `lsblk` and repeat a direct read before
enabling faster modes. The MM8013 gauge reports battery telemetry through
`/sys/class/power_supply/mm8013/uevent`. The MT6685 exposes `/dev/rtc0`.

Install the module tree built with the same configuration as the boot image.
When enabling the iwd board fragment, KPP moves into the kernel. A stale
`kpp.ko` under the same kernel release makes Bluetooth fail with a duplicate
`crypto_alloc_kpp` export. Stage modules in a fresh directory with
`modules_install`, replace the previous module tree and run `depmod -a`.

The charging and USB host overlays are experimental. Start with
`charging-pd.dtsi` followed by `charging-5v.dtsi`, which restricts `sink-pdos`
to `PDO_FIXED(5000, 3000, PDO_FIXED_USB_COMM)`. Block modalias autoload of
`nu2115_charger`, `mt6375_charger` and `tcpci_mt6375` before reboot. Probe
the connector temperature and the UPM6720 charger first, then the MT6375
charger and TCPC. Verify the temperature, VBUS and battery current before
testing the stock 9 V contract. Keep direct charging disabled. Test
`usb-c-host.dtsi` as a separate image after establishing wireless SSH and
verifying the VBUS path. Check negotiated speed, power and data roles, and
each hub function separately.

On the tested 12 GiB TB375FC, the internal reader enumerated a 59.5 GiB SDXC
card. Two direct reads of its first 4 MiB matched. With `CONFIG_EXFAT_FS=m`,
its exFAT partition mounted read-only and directory enumeration succeeded.
Bluetooth initialized on a subsequent boot after removing the obsolete KPP
module and regenerating module indices. Wireless SSH survived a physical
USB disconnect. One boot needed a manual reconnect using the saved profile.

The powered test hub accepted a PD data-role swap while the tablet remained
a power sink. After checking `port0/power_role` contains `[sink]`, request
host with `echo host > /sys/class/typec/port0/data_role`. Check both that file
and `/sys/class/usb_role/*/role` before testing peripherals. At 5 V the gauge
reported approximately +0.76 A into the battery. USB 2.0 enumerated a Realtek
Ethernet adapter, a mass-storage reader and a Verbatim flash drive, with
repeated disconnects. Treat this hub configuration as experimental.

A direct 65 W USB-PD charger negotiated a 9 V / 2 A limit. The MM8013
reported up to +2.58 A at the battery during this test. The negotiated
limit is separate from measured input power. For a persistent setup,
install the three files under `charging-userspace/` as root with their
recorded modes. If transferring a tar archive, extract it with
`--no-same-owner --no-overwrite-dir` to retain the installed system
directory ownership and permissions. Enable `tb375fc-charging.service`.
The service checks both temperature sources,
loads input protection before TCPM, and keeps direct charging disabled.
`usb-2-only.dtsi` is an optional diagnostic override for `usb-c-host.dtsi`
that disables the SuperSpeed PHY and masks the associated controller port.

The USB 2.0-only image still dropped and re-enumerated the root hub with
Ethernet, HDMI and storage unplugged, even with USB autosuspend disabled.
The power role stayed sink and USB-PD continued at 9 V during these drops.
The hub's reader (1908:0226) enumerated without a card. Its SD slot,
downstream USB-C data port and HDMI output remain to be tested end-to-end.
The kernel exposed DSI only. DisplayPort Alt Mode needs board integration
for the orientation redriver and MT6897 display routing.

The USB 2.0-only diagnostic image was re-enrolled in OrangeFox and booted
through its selector. Bluetooth and the guarded charging service were
active after this reboot. The MT6375 exposes `charge_behaviour` with
`auto` and `inhibit-charge` modes. Leave `auto` selected for normal charging.
