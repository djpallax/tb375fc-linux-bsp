/* SPDX-License-Identifier: GPL-2.0 */
#ifndef TB375FC_APU_H
#define TB375FC_APU_H

#include <linux/ioctl.h>
#include <linux/types.h>

/* Memory that both the program and the APU see. Freed when the file closes. */
struct apu_alloc {
	__u32 size;	/* in, bytes; out, rounded up */
	__u32 iova;	/* out: address for the command buffers, offset for mmap() */
};

struct apu_buf {
	__u64 ptr;	/* contents; written back after the job */
	__u32 size;
	__u32 pad;
};

#define APU_MAX_BUFS	8

/* Run one job and wait for it */
struct apu_run {
	__u32 type;		/* 2: MDLA */
	__u32 boost;		/* 0 to 100 */
	__u32 num_bufs;
	__u32 keep_ms;		/* stay powered this long after it, up to 1000 */
	struct apu_buf bufs[APU_MAX_BUFS];
	__s32 status;		/* out: 0 when the firmware reports success */
	__u32 ip_us;		/* out: time in the unit */
	__u32 total_us;		/* out: from the message to its answer */
	__u32 power_ons;	/* out: times the APU was powered on so far */
};

#define APU_IOC_ALLOC	_IOWR('A', 0x50, struct apu_alloc)
#define APU_IOC_FREE	_IOW('A', 0x51, __u32)
#define APU_IOC_RUN	_IOWR('A', 0x52, struct apu_run)

#endif
