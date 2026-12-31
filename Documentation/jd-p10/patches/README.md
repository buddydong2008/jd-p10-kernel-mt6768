# Archived JD P10 patches

Patches **0001–0026 are already applied** to the source on `driver/jd-p10-k342-bsp-integrated`. Keep them as the original deltas against the K342-derived BSP history. Reapplying zero-context patches can insert duplicate code.

See the [integration guide](../../../JD-P10-INTEGRATION.md) and run `python3 -B tools/testing/jd-p10/bsp_status.py --expect integrated` from the kernel root. Inspect the active configuration independently.
