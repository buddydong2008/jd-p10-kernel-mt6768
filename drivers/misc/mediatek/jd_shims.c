// SPDX-License-Identifier: GPL-2.0
/*
 * jd_shims.c - compatibility exports for the MT8786 (mt6768) vendor modules.
 *
 * The prebuilt /vendor/lib/modules/*.ko were linked against the OEM 4.19.191
 * kernel. The LineageOS 4.19.325 tree renamed nla_parse(), drops the arm64
 * outline-atomic entry points and no longer builds the MTK AEE/EMI/OPPO-xgf
 * providers, so those modules cannot resolve. These shims restore the ABI.
 */
#include <linux/export.h>
#include <linux/types.h>

/* ---- arm64 outline atomics (__ll_sc_atomic*) ----
 * gcc/aarch64 outline-atomics would emit __aarch64_ldadd8_* calls, so use
 * compare-exchange loops: they always inline to ldxr/stxr.
 * Layout-compatible with atomic_t {int counter} / atomic64_t {long counter}.
 */
struct jd_a32 { int counter; };
struct jd_a64 { long counter; };

#define JD_CAS32(fn, EXPR, RET)							int fn(int i, struct jd_a32 *v)						{										int old = __atomic_load_n(&v->counter, __ATOMIC_SEQ_CST); 		int new_;								do {										new_ = (EXPR);							} while (!__atomic_compare_exchange_n(&v->counter, &old,					new_, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)); 		return (RET);							}

#define JD_CAS64(fn, EXPR, RET)							long fn(int i, struct jd_a64 *v)					{										long old = __atomic_load_n(&v->counter, __ATOMIC_SEQ_CST); 		long new_;								do {										new_ = (EXPR);							} while (!__atomic_compare_exchange_n(&v->counter, &old,					new_, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)); 		return (RET);							}

JD_CAS32(__ll_sc_atomic_add,		old + i,		new_)
JD_CAS32(__ll_sc_atomic_sub,		old - i,		new_)
JD_CAS32(__ll_sc_atomic_andnot,		old & ~i,		new_)
JD_CAS32(__ll_sc_atomic_or,		old | i,		new_)
JD_CAS32(__ll_sc_atomic_add_return,	old + i,		new_)
JD_CAS32(__ll_sc_atomic_sub_return,	old - i,		new_)
JD_CAS32(__ll_sc_atomic_fetch_andnot,	old & ~i,		old)
JD_CAS32(__ll_sc_atomic_fetch_or,	old | i,		old)

JD_CAS64(__ll_sc_atomic64_add,		old + (long)i,		new_)
JD_CAS64(__ll_sc_atomic64_andnot,	old & ~(long)i,		new_)
JD_CAS64(__ll_sc_atomic64_or,		old | (long)i,		new_)
JD_CAS64(__ll_sc_atomic64_add_return,	old + (long)i,		new_)
JD_CAS64(__ll_sc_atomic64_sub_return,	old - (long)i,		new_)
JD_CAS64(__ll_sc_atomic64_fetch_andnot,	old & ~(long)i,		old)
JD_CAS64(__ll_sc_atomic64_fetch_or,	old | (long)i,		old)

EXPORT_SYMBOL(__ll_sc_atomic_add);
EXPORT_SYMBOL(__ll_sc_atomic_sub);
EXPORT_SYMBOL(__ll_sc_atomic_andnot);
EXPORT_SYMBOL(__ll_sc_atomic_or);
EXPORT_SYMBOL(__ll_sc_atomic_add_return);
EXPORT_SYMBOL(__ll_sc_atomic_sub_return);
EXPORT_SYMBOL(__ll_sc_atomic_fetch_andnot);
EXPORT_SYMBOL(__ll_sc_atomic_fetch_or);
EXPORT_SYMBOL(__ll_sc_atomic64_add);
EXPORT_SYMBOL(__ll_sc_atomic64_or);
EXPORT_SYMBOL(__ll_sc_atomic64_andnot);
EXPORT_SYMBOL(__ll_sc_atomic64_add_return);
EXPORT_SYMBOL(__ll_sc_atomic64_sub_return);
EXPORT_SYMBOL(__ll_sc_atomic64_fetch_andnot);
EXPORT_SYMBOL(__ll_sc_atomic64_fetch_or);

/* ---- nla_parse(): 4.19.325 only keeps the static inline + __nla_parse() ---- */
struct nlattr;
struct nla_policy;
struct netlink_ext_ack;
extern int __nla_parse(struct nlattr **tb, int maxtype,
		       const struct nlattr *head, int len,
		       const struct nla_policy *policy, unsigned int validate,
		       struct netlink_ext_ack *extack);

int nla_parse(struct nlattr **tb, int maxtype, const struct nlattr *head,
	      int len, const struct nla_policy *policy,
	      struct netlink_ext_ack *extack)
{
	return __nla_parse(tb, maxtype, head, len, policy, 0x4, extack);
}
EXPORT_SYMBOL(nla_parse);

/* ---- MTK AEE hooks (drivers/misc/mediatek/aee not built in this tree) ---- */
int aed_combo_exception_api(void *a, int b, void *c, int d, void *e, int f)
{
	return 0;
}
EXPORT_SYMBOL(aed_combo_exception_api);

int aee_is_printk_too_much(void)
{
	return 0;
}
EXPORT_SYMBOL(aee_is_printk_too_much);

int aee_kernel_warning_api_func(void *a, int b, void *c, void *d)
{
	return 0;
}
EXPORT_SYMBOL(aee_kernel_warning_api_func);

#ifndef CONFIG_JD_P10_WMT_MODULE_EMI
/* ---- EMI globals expected by wlan_drv_gen4m ---- */
unsigned long gConEmiPhyBase;
EXPORT_SYMBOL(gConEmiPhyBase);
unsigned int gConEmiSize;
EXPORT_SYMBOL(gConEmiSize);
#endif

/* ---- MTK PPM hook (CONFIG_MTK_PPM is off) ---- */
int update_userlimit_cpu_freq(int kicker, int num_cluster, void *limit)
{
	return 0;
}
EXPORT_SYMBOL(update_userlimit_cpu_freq);
