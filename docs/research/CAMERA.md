# Camera handoff • 23 November 2026

**Last result:** both physical sensor IDs read in Arch. Rear CSI-2 traffic
observed. A RAW10 DMA allocation succeeded. No usable pixel buffer or V4L2
capture has been demonstrated. The last IOMMU experiment blanked the right
half of the display. The prior working kernel was restored.

## Measured hardware

| Position | Part | Controller | 7-bit I²C | ID | SENINF |
|---|---|---|---|---|---|
| Rear | OV13B10 | I²C4 at 0x11b71000 | 0x36 | 0x560d42 | 1 |
| Front | SC820CS | I²C9 at 0x11cc1000 | 0x36 | 0xd154 | 0 |

Both reported 24 MHz MCLK and 1.8 V DOVDD through Linux during ID tests.
Rear AFVDD reported 2.8 V. Framework readings do not measure the physical
rail. Other units may use different parts. Disregard the early 0x11b73000
and 0x11d00000 bus labels, the vendor sensor node's 0x10 as a physical
address and the assumption that compiling OV13B10 identifies the module.

## Experiments in order

1. [First boot](../history/CAMERA-FIRST-BOOT.md) enabled the controllers.
   An unpowered scan found nothing. A minimal test DT also lost touch and
   radio dependencies. [Restore notes](../history/RESTORE.md) explain why
   subsequent experiments started from a known working device profile.
2. [Probes and DT fragments](../../bringup/camera-probe) establish rail
   constraints, power sequencing and ID reads. Start by reviewing
   [camera-rails.dtsi](../../bringup/camera-rails.dtsi), camera-id.dtsi and
   tb375fc-camera-id.c. A failed early power experiment caused a black screen.
   The [full journal](../../bringup/CAMARA.md) records rollback and corrections.
3. CAMSYS_MAIN, clock gates and D-PHY tests progressed to rear streaming.
   The optional rear stream probe requests lenovo/tb375fc/ov13b10-video.bin.
   The [extractor](../../scripts/extract-ov13b10-video.py) works with the
   compatible local module. Keep the module and its output private.
   In the 4208 × 3120 test the CSI1 packet counter changed 14 times. MAC
   flags indicated frame start/end and valid CRC, alongside FIFO and resync
   errors. Isolate startup, active frames and shutdown to interpret them.
4. CAMSV0 reset was observed with DMA idle. The allocation test reserves and
   releases 16,423,680 bytes (5,264 bytes per line). It never starts WDMA.
   The [Lineage IOMMU inspection script](../../scripts/capture-lineage-camera-iommu.sh)
   documents how the comparison was made. Raw output may identify a device.

## Next experiment

Lineage associates OVL0 with LARB0 and the second OVL with LARB20.
CAMSV0 uses LARB14 ports 0 and 1 for CQI and IMG1 on display IOMMU
0x1e802000. The second output uses a different path. The first Linux
mapping caused display translation faults. The second used one display
SMI dependency for all three LARBs. Both OVLs and the test client joined
one group. The active CRTC, IRQ activity and zero sampled faults masked
a visible half-screen failure.

Keep camsv-display-iommu.dtsi out of normal builds. Compare LARB20's SMI
parent and port IDs with the active Lineage topology, including the LARB21
reference in the component list. Check both scanout mappings and visually
verify a full-width pattern with the camera idle. Only then retry allocation.
A subsequent milestone is a single completed frame with correct stride
and contents before implementing a capture queue, V4L2 and application integration.

## Recovered material

[Earlier C sources](../../experiments/camera) preserve the ID-only, analog
PHY, stream, packet counter, measured CSI1 and CAMSYS clock iterations.
Use the current probe Makefile for current tests. The archived sources are
alternatives, not a set of modules to load together. The preliminary
[checkpoint](../../bringup/CAMARA-CHECKPOINT-2026-11-21.md) and
[Lineage inventory](../../bringup/CAMARA-LINEAGE-MEDIDO-2026-11-21.md)
are retained for context. Two obsolete local DT sketches with conflicting
sensor assumptions were replaced by these notes and the measured fragments.
