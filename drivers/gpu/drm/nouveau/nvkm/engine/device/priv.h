/* SPDX-License-Identifier: GPL-2.0 */
#ifndef __NVKM_DEVICE_PRIV_H__
#define __NVKM_DEVICE_PRIV_H__
#include <core/device.h>

#include "../../../include/nvkm/subdev/bar.h"
#include <subdev/bios.h>
#include <subdev/bus.h>
#include <subdev/clk.h>
#include "../../../include/nvkm/subdev/devinit.h"
#include <subdev/fault.h>
#include <subdev/fb.h>
#include <subdev/fuse.h>
#include <subdev/gpio.h>
#include <subdev/i2c.h>
#include "../../../include/nvkm/subdev/ibus.h"
#include <subdev/iccsense.h>
#include "../../../include/nvkm/subdev/instmem.h"
#include "../../../include/nvkm/subdev/ltc.h"
#include <subdev/mc.h>
#include <subdev/mmu.h>
#include <subdev/mxm.h>
#include <subdev/pci.h>
#include <subdev/pmu.h>
#include <subdev/therm.h>
#include <subdev/timer.h>
#include "../../../include/nvkm/subdev/top.h"
#include <subdev/volt.h>
#include "../../../include/nvkm/subdev/secboot.h"

#include "../../../include/nvkm/engine/bsp.h"
#include <engine/ce.h>
#include <engine/cipher.h>
#include <engine/disp.h>
#include <engine/dma.h>
#include <engine/fifo.h>
#include "../../../include/nvkm/engine/gr.h"
#include "../../../include/nvkm/engine/mpeg.h"
#include "../../../include/nvkm/engine/mspdec.h"
#include "../../../include/nvkm/engine/msppp.h"
#include "../../../include/nvkm/engine/msvld.h"
#include "../../../include/nvkm/engine/nvenc.h"
#include "../../../include/nvkm/engine/nvdec.h"
#include <engine/pm.h>
#include "../../../include/nvkm/engine/sec.h"
#include "../../../include/nvkm/engine/sec2.h"
#include <engine/sw.h>
#include <engine/vic.h>
#include <engine/vp.h>

int  nvkm_device_ctor(const struct nvkm_device_func *,
		      const struct nvkm_device_quirk *,
		      struct device *, enum nvkm_device_type, u64 handle,
		      const char *name, const char *cfg, const char *dbg,
		      bool detect, bool mmio, u64 subdev_mask,
		      struct nvkm_device *);
int  nvkm_device_init(struct nvkm_device *);
int  nvkm_device_fini(struct nvkm_device *, bool suspend);
#endif
