# Linux on the Lenovo Xiaoxin Pad Pro 12.7 • TB375FC

Kernel sources, board integration and hardware research for the MediaTek
MT8792 / MT6897. Tested on one **PRC 12 GiB / 256 GB** unit with Arch Linux
ARM and Plasma Wayland. This is a source release for port developers.
Other SKUs, firmware memory layouts and storage geometries need independent validation.

[Español](README.es.md) · [Build](docs/BUILD.md) · [Camera handoff](docs/research/CAMERA.md) · [Hardware notes](bringup/PERIFERICOS.md) · [Licenses](THIRD_PARTY.md)

## Set up a workspace

[Workspace guide](docs/WORKSPACE.md) · [Guía en español](docs/WORKSPACE.md#entorno-de-trabajo)

```sh
git clone https://github.com/djpallax/tb375fc-linux-bsp.git
cd tb375fc-linux-bsp
scripts/workspace.sh 7.3.6
```

## Choose a starting point

- **Full source** — [linux-tb375fc](https://github.com/djpallax/linux-tb375fc) carries [tb375fc-7.3.6](https://github.com/djpallax/linux-tb375fc/tree/tb375fc-7.3.6) and [tb375fc-7.3.5](https://github.com/djpallax/linux-tb375fc/tree/tb375fc-7.3.5) based on the corresponding Linux stable tags. The board commits were reconstructed from the lab trees. The exact tarball and Git tree hashes are in [sources.tsv](kernel/sources.tsv).
- **Another distribution** — start with [configs](configs), [patches](kernel/patches), the [ordered profile](profiles/prc-12g.list) and the per-device services under [bringup](bringup). The lab paths are preserved to keep scripts and cross-references usable. [rootfs](rootfs) contains the Arch-specific A/B and USB console integration.
- **Camera development** — the [probes](bringup/camera-probe), [earlier implementations](experiments/camera) and [lab journal](bringup/CAMARA.md) are separate from the default profile. Start with the [latest findings](docs/research/CAMERA.md).
- **Boot manager** — optional [EFI handoff patch](kernel/tb375fc-efi-kernel.patch) and [lab notes](docs/history/UEFI.md). The [UEFI and GRUB project](https://github.com/djpallax/tb375fc-boot-manager) has its own revision history.

## Hardware evidence

| Area | Observed on hardware | Open work |
|---|---|---|
| Boot and storage | Native ARM64 boot from UFS, 8 CPUs, ext4, internal microSD and exFAT reads | Other capacities, UHS |
| Graphics and input | 2944 × 1840 dual DSI, brightness, ten contacts, Mali Panthor, KWin, volume keys, pogo keyboard and touchpad | Resume and long-term stability |
| Wireless | MT7921 SoC association, SSH, Bluetooth discovery and keyboard | Wi-Fi long-term stability, Bluetooth profiles |
| Audio | Four AW88394 amplifiers, stereo capture | Physical microphone mapping |
| Power | MM8013 gauge, RTC, LVTS, direct 9 V/2 A PD negotiation | Deep suspend, charging transitions via hub |
| USB-C | External display, Ethernet, storage and reader | [Hub reconnect and xHCI issues](bringup/HUB-USB-C.md) |
| Video | MT6897 VDEC, deferred activation and VA-API integration | [VP9 playback and recovery regression tests](bringup/VIDEO-Y-ESTABILIDAD.md) |
| Cameras | Both IDs read, rear CSI-2 activity and DMA allocation | Correct dual scanout, first complete frame and V4L2 |
| Sensors | Android identified ICM4N607, TCS37013, Goodix GF3956 | SCP memory layout, automatic rotation, fingerprint transport |

Results span several builds. The assembled profile passed DT compilation.
It has not been validated as a single installable release. No private inputs,
vendor firmware, rootfs images or signed boot images are distributed.

## Reproduce a kernel tree

From a checkout of main on Linux, choose a new destination with enough space.

```sh
mkdir -p build
scripts/prepare-kernel.sh 7.3.6 build/linux
tests/profile.sh build/linux
python3 tests/slot-control.py
```

These commands verify the source tree, compile a synthetic DT for checking
references and test A/B metadata on a temporary regular file. They do not
flash a device. Read [private inputs and safety](SECURITY.md) and the
[build guide](docs/BUILD.md) before preparing a hardware image.

## Research archive

Start with the [research index](docs/research/README.md). Most primary
records are in Spanish. They preserve failed tests and superseded assumptions.
For attribution see [the source record](THIRD_PARTY.md), [buntOS credits](provenance/buntos.tsv)
and [per-target licensing](provenance/targets.tsv). The [contribution guide](CONTRIBUTING.md)
explains how to submit reproducible results.
