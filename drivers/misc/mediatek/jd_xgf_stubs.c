// SPDX-License-Identifier: GPL-2.0
/*
 * jd_xgf_stubs.c - inert exports for the OPLUS xgf/fpsgo vendor module.
 *
 * fpsgo.ko references 24 functions and 18 data objects exported by the OEM
 * 4.19.191 build (oplus_performance / xgf, which this tree does not carry).
 * Classification was taken from the module's own relocations:
 *   R_AARCH64_CALL26                      -> function,  return 0
 *   R_AARCH64_ADR_PREL_PG_HI21 + ADD      -> function address taken, return 0
 *   R_AARCH64_MOVW_UABS_G*_NC / LDST64    -> data object, zeroed buffer
 *
 * All data objects are zero: the module reads them as "feature disabled"
 * (xgf_ko_enabled=0, xgf_max_events=0, event_index=0), so every event path
 * short-circuits. That is the intended degradation: fpsgo loads, does nothing.
 */
#include <linux/export.h>
#include <linux/types.h>

long notify_xgf_ko_ready(void) { return 0; }
EXPORT_SYMBOL(notify_xgf_ko_ready);
long xgf_alloc(void) { return 0; }
EXPORT_SYMBOL(xgf_alloc);
long xgf_atomic_read(void) { return 0; }
EXPORT_SYMBOL(xgf_atomic_read);
long xgf_check_main_sf_pid(void) { return 0; }
EXPORT_SYMBOL(xgf_check_main_sf_pid);
long xgf_check_specific_pid(void) { return 0; }
EXPORT_SYMBOL(xgf_check_specific_pid);
long xgf_clean_deps_list(void) { return 0; }
EXPORT_SYMBOL(xgf_clean_deps_list);
long xgf_dep_frames_mod(void) { return 0; }
EXPORT_SYMBOL(xgf_dep_frames_mod);
long xgf_extra_sub_assign(void) { return 0; }
EXPORT_SYMBOL(xgf_extra_sub_assign);
long xgf_free(void) { return 0; }
EXPORT_SYMBOL(xgf_free);
long xgf_get_dep(void) { return 0; }
EXPORT_SYMBOL(xgf_get_dep);
long xgf_get_display_rate(void) { return 0; }
EXPORT_SYMBOL(xgf_get_display_rate);
long xgf_get_process_id(void) { return 0; }
EXPORT_SYMBOL(xgf_get_process_id);
long xgf_hw_events_update(void) { return 0; }
EXPORT_SYMBOL(xgf_hw_events_update);
long xgf_ko_init(void) { return 0; }
EXPORT_SYMBOL(xgf_ko_init);
long xgf_lockprove(void) { return 0; }
EXPORT_SYMBOL(xgf_lockprove);
long xgf_num_possible_cpus(void) { return 0; }
EXPORT_SYMBOL(xgf_num_possible_cpus);
long xgf_set_logical_render_info(void) { return 0; }
EXPORT_SYMBOL(xgf_set_logical_render_info);
long xgf_set_logical_render_runtime(void) { return 0; }
EXPORT_SYMBOL(xgf_set_logical_render_runtime);
long xgf_set_timer_info(void) { return 0; }
EXPORT_SYMBOL(xgf_set_timer_info);
long xgf_spid_sub_assign(void) { return 0; }
EXPORT_SYMBOL(xgf_spid_sub_assign);
long xgf_trace(void) { return 0; }
EXPORT_SYMBOL(xgf_trace);
long xgf_ema2_init(void) { return 0; }
EXPORT_SYMBOL(xgf_ema2_init);
long xgf_ema2_predict(void) { return 0; }
EXPORT_SYMBOL(xgf_ema2_predict);
long xgf_est_runtime(void) { return 0; }
EXPORT_SYMBOL(xgf_est_runtime);

char fstb_can_update_thr[65536] __attribute__((aligned(64)));
EXPORT_SYMBOL(fstb_can_update_thr);
char fstb_event_buffer_size[65536] __attribute__((aligned(64)));
EXPORT_SYMBOL(fstb_event_buffer_size);
char fstb_event_data[1048576] __attribute__((aligned(64)));
EXPORT_SYMBOL(fstb_event_data);
char fstb_event_data_idx[65536] __attribute__((aligned(64)));
EXPORT_SYMBOL(fstb_event_data_idx);
char fstb_fps_choice[65536] __attribute__((aligned(64)));
EXPORT_SYMBOL(fstb_fps_choice);
char fstb_fps_num[65536] __attribute__((aligned(64)));
EXPORT_SYMBOL(fstb_fps_num);
char fstb_frame_num[65536] __attribute__((aligned(64)));
EXPORT_SYMBOL(fstb_frame_num);
char fstb_is_eara_active[65536] __attribute__((aligned(64)));
EXPORT_SYMBOL(fstb_is_eara_active);
char fstb_no_stable_multiple[65536] __attribute__((aligned(64)));
EXPORT_SYMBOL(fstb_no_stable_multiple);
char fstb_no_stable_multiple_eara[65536] __attribute__((aligned(64)));
EXPORT_SYMBOL(fstb_no_stable_multiple_eara);
char fstb_no_stable_thr[65536] __attribute__((aligned(64)));
EXPORT_SYMBOL(fstb_no_stable_thr);
char fstb_separate_runtime_enable[65536] __attribute__((aligned(64)));
EXPORT_SYMBOL(fstb_separate_runtime_enable);
char fstb_target_fps_margin_high_fps[65536] __attribute__((aligned(64)));
EXPORT_SYMBOL(fstb_target_fps_margin_high_fps);
char fstb_target_fps_margin_low_fps[65536] __attribute__((aligned(64)));
EXPORT_SYMBOL(fstb_target_fps_margin_low_fps);
char xgf_event_data[1048576] __attribute__((aligned(64)));
EXPORT_SYMBOL(xgf_event_data);
char xgf_event_index[65536] __attribute__((aligned(64)));
EXPORT_SYMBOL(xgf_event_index);
char xgf_ko_enabled[65536] __attribute__((aligned(64)));
EXPORT_SYMBOL(xgf_ko_enabled);
char xgf_max_events[65536] __attribute__((aligned(64)));
EXPORT_SYMBOL(xgf_max_events);
