# JD P10 Android experiments

Based on 41ecae38. Neither experiment has been run on a tablet. Do not use these outputs as a K109 recovery image.

## Same-build wireless

Use k105.config with jd-p10-p0b, jd-p10-hx-fast, jd-p10-hx-wake, USB_UAS and NLS_CODEPAGE_936 enabled, DEBUG_INFO disabled for the GCC 12.5 local reference. The separate jd-p10-wmt-abi fragment drops the two EMI placeholders from jd_shims only for the matching WMT build. The kernel must be built with the same configuration as the new modules. Check both exports belong to wmt_drv and the wireless group has no duplicate exports. Keep version checking enabled. The original vendor modules fail the static ABI check for this reference. Do not mix the two sets.

The WLAN change sizes the uint32_t scratch buffer in words and copies two fixed-width 10-byte firmware version fields to pre-zeroed 32-byte buffers. GCC missing-attributes remains a warning only for connfem_module.o. Do not install the unrelated mt6357 or mt6359 accdet modules on this basis. Duplicate audio exports remain.

## Sensor experiments

Use jd-p10-sensor-id alone on a sensor-disabled configuration, not on the wireless trial. JD_SENSOR logs only read identity registers at late init on unbound board nodes. Register reads send an I2C selector. No device reset, configuration writes, forced binding, IRQ request, or input events. For this board only, verify bus and compatible first. No DT client or no ID is inconclusive. The MTK framework is a separate compile check with MTK_SENSOR_SUPPORT=y and JD_P10_SENSOR_ID disabled. The two NanoHub operations must not be built for the direct I2C path. No functional MIR3DA or STK3X3X data driver is claimed.
