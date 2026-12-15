# Source and licensing record

Reconstructed on 2026-12-15 from the TB375FC lab. Git author labels on
the public snapshots identify the integration work. They do not replace
the authors of imported files. Keep copyright notices, license texts,
modification records and the provenance index with redistributions.

| Component | Source and treatment |
|---|---|
| Linux | [Stable archives](https://cdn.kernel.org/pub/linux/kernel/v7.x/). The [fork](https://github.com/djpallax/linux-tb375fc) carries stable history. The optional archive reconstruction produces a standalone snapshot. See [archive checksums and trees](kernel/sources.tsv), Linux COPYING and [licensing rules](https://docs.kernel.org/process/license-rules.html). GPL version 2 only for the combined kernel. Existing file-level alternatives and exceptions remain. |
| Board port | [buntOS source, 99dad920](https://github.com/blackmallangcow/buntos-TB375FC/tree/99dad9201fcf94bba0e5c2d78266f0c936db6d05/kernel/tb375fc). Adapted 7.2.x patches, board DTS, SoC DTS and configuration. [Patch index](provenance/buntos.tsv) records upstream filenames, credits and license exceptions from REUSE.toml. It describes the reference queue, including changes that may already be upstream. |
| Local changes | Native DT embedding, LK console and memory checks, radio, DRM, Type-C, camera and other adaptations are recorded on the kernel branches and exported in order. Preserve existing BSD-3-Clause-Clear, GPL and dual licenses. The additional EFI patch comes from the [boot manager](https://github.com/djpallax/tb375fc-boot-manager/tree/850397a8661dfe81f720f206c2a45e18c175523c) and follows the Linux files it modifies. |
| Userspace | The modified slot keeper is a separate GPL-3.0-or-later userspace program by buntOS contributors. The Firefox DRM wrapper is MIT, copyright 2026 TB375FC contributors. The [MIT VA-API backend](https://github.com/blackmallangcow/buntos-TB375FC/tree/99dad9201fcf94bba0e5c2d78266f0c936db6d05/bsp/lenovo-tb375fc/vaapi) is built separately. |
| Camera | [MT6897 vendor driver reference](https://github.com/mt6897-devs/android_vendor_mediatek_kernel_modules/tree/6bceb1b8e3444dd6caf80ad7470c9e57bbdcd1ab/mtkcam). Independent probes and observations only. No Android modules, firmware, tuning tables or calibration dumps supplied. |
| Research | Original lab notes edited for privacy and portability. Attribute TB375FC contributors, preserve linked credits, indicate edits and share adaptations under [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/). Embedded source retains its applicable code license. |

The combined patch exports are containers for changes to multiple files.
Their licensing follows each changed file. The metadata describes the GPLv2
distribution of the combined kernel and does not relicense constituent works.
The main tree includes license texts for the integration. The kernel branches
also carry the upstream license directory and exceptions.

Permission to distribute a vendor image or extracted firmware must be
established separately. If distributing binaries, provide exact corresponding
source, configuration and build/install scripts as required by the applicable
licenses. A pointer to a moving branch cannot identify that source.
