// SPDX-License-Identifier: GPL-2.0
/*
 * pkeys_detect.c
 *
 * Linux x86-64 kernel module that diagnoses Intel protection-key support.
 *
 * It reports:
 * - CPUID leaf 0 maximum supported basic leaf.
 * - CPUID.(EAX=7, ECX=0):ECX bits:
 *   - bit 3  (PKU):   CPU supports protection keys for user-mode pages.
 *   - bit 4  (OSPKE): OS has enabled CR4.PKE; RDPKRU/WRPKRU are usable.
 *   - bit 31 (PKS):   CPU supports protection keys for supervisor-mode pages.
 * - CR4.PKE and CR4.PKS on the current logical CPU.
 * - Current PKRU value if RDPKRU is architecturally safe to execute.
 * - Current IA32_PKRS MSR (MSR 0x6E1) if CPUID reports PKS support.
 * - AD/WD pairs for protection-key domains 0..15 for PKRU and IA32_PKRS.
 *
 * Safety notes:
 * - PKRU is not an MSR.
 * - IA32_PKRS is an MSR.
 * - RDPKRU requires CR4.PKE = 1; otherwise it raises #UD.
 * - RDMSR is privileged; reading IA32_PKRS directly is appropriate only in
 *   kernel mode.
 * - CPUID support does not imply the OS has enabled or actively uses the
 *   feature.
 * - Protection keys matter only with 4-level or 5-level paging and page-table
 *   protection-key bits 62:59.
 * - Protection keys affect data accesses, not instruction fetch.
 *
 * Build example:
 *   printf 'obj-m += pkeys_detect.o\n' > Makefile
 *   make -C /lib/modules/$(uname -r)/build M="$PWD" modules
 *
 * Run example:
 *   sudo insmod pkeys_detect.ko
 *   journalctl -k -n 100 --no-pager
 *   sudo rmmod pkeys_detect
 */

#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/smp.h>
#include <linux/string.h>
#include <linux/types.h>

#include <asm/msr.h>
#include <asm/processor.h>
#include <asm/special_insns.h>
#include <uapi/asm/processor-flags.h>

#ifndef CONFIG_X86_64
#error "pkeys_detect.c targets x86-64 only"
#endif

#define PKEYS_CPUID_LEAF_EXT_FEATURES  0x00000007U
#define PKEYS_CPUID_SUBLEAF_0          0U

#define PKEYS_CPUID_ECX_PKU_BIT        3U
#define PKEYS_CPUID_ECX_OSPKE_BIT      4U
#define PKEYS_CPUID_ECX_PKS_BIT        31U

#define PKEYS_CR4_PKS_BIT              24U
#define PKEYS_CR4_PKS                  (1UL << PKEYS_CR4_PKS_BIT)

#define PKEYS_MSR_IA32_PKRS            0x000006E1U
#define PKEYS_NUM_DOMAINS              16U

struct pkeys_cpuid_leaf {
	u32 eax;
	u32 ebx;
	u32 ecx;
	u32 edx;
};

struct pkeys_snapshot {
	int cpu;
	bool have_leaf7;
	bool pku;
	bool ospke;
	bool pks;
	bool cr4_pke;
	bool cr4_pks;
	u32 max_basic_leaf;
	u32 cpuid_7_0_ecx;
	unsigned long cr4;
	bool pkru_valid;
	u32 pkru;
	bool pkrs_attempted;
	bool pkrs_valid;
	u64 pkrs;
	int pkrs_err;
};

static inline bool pkeys_test_u32_bit(u32 value, u32 bit)
{
	return ((value >> bit) & 1U) != 0U;
}

static void pkeys_cpuid_count(u32 leaf, u32 subleaf, struct pkeys_cpuid_leaf *out)
{
	cpuid_count(leaf, (int)subleaf, &out->eax, &out->ebx, &out->ecx, &out->edx);
}

static u32 pkeys_rdpkru(void)
{
	u32 eax;
	u32 edx;
	u32 ecx = 0;

	/*
	 * Architecturally, ECX must be zero for RDPKRU. The instruction returns
	 * PKRU in EAX and clears EDX.
	 */
	asm volatile(".byte 0x0f, 0x01, 0xee"
		     : "=a"(eax), "=d"(edx)
		     : "c"(ecx)
		     : "memory");

	return eax;
}

static void pkeys_dump_domains(const char *label, u32 value)
{
	u32 domain;

	pr_info("%s per-key AD/WD table:\n", label);
	pr_info("key  AD  WD\n");

	for (domain = 0; domain < PKEYS_NUM_DOMAINS; ++domain) {
		u32 ad = (value >> (2U * domain)) & 1U;
		u32 wd = (value >> (2U * domain + 1U)) & 1U;

		pr_info("%2u   %u   %u\n", domain, ad, wd);
	}
}

static void pkeys_collect_snapshot(struct pkeys_snapshot *snapshot)
{
	struct pkeys_cpuid_leaf leaf0;
	struct pkeys_cpuid_leaf leaf7;
	int cpu;

	memset(snapshot, 0, sizeof(*snapshot));

	/*
	 * CR4, PKRU, and IA32_PKRS are per-logical-CPU state. Pin to one CPU long
	 * enough to capture a coherent snapshot.
	 */
	cpu = get_cpu();
	snapshot->cpu = cpu;

	pkeys_cpuid_count(0U, 0U, &leaf0);
	snapshot->max_basic_leaf = leaf0.eax;
	snapshot->cr4 = __read_cr4();
	snapshot->cr4_pke = (snapshot->cr4 & X86_CR4_PKE) != 0UL;
	snapshot->cr4_pks = (snapshot->cr4 & PKEYS_CR4_PKS) != 0UL;

	if (snapshot->max_basic_leaf >= PKEYS_CPUID_LEAF_EXT_FEATURES) {
		snapshot->have_leaf7 = true;
		pkeys_cpuid_count(PKEYS_CPUID_LEAF_EXT_FEATURES,
				  PKEYS_CPUID_SUBLEAF_0,
				  &leaf7);
		snapshot->cpuid_7_0_ecx = leaf7.ecx;
		snapshot->pku = pkeys_test_u32_bit(leaf7.ecx,
						  PKEYS_CPUID_ECX_PKU_BIT);
		snapshot->ospke = pkeys_test_u32_bit(leaf7.ecx,
						    PKEYS_CPUID_ECX_OSPKE_BIT);
		snapshot->pks = pkeys_test_u32_bit(leaf7.ecx,
						  PKEYS_CPUID_ECX_PKS_BIT);

		/*
		 * RDPKRU is safe only when CR4.PKE is enabled. OSPKE is defined to
		 * reflect that state; checking both avoids executing the instruction if
		 * firmware or virtualization presents inconsistent state.
		 */
		if (snapshot->ospke && snapshot->cr4_pke) {
			snapshot->pkru = pkeys_rdpkru();
			snapshot->pkru_valid = true;
		}

		if (snapshot->pks) {
			snapshot->pkrs_attempted = true;
			snapshot->pkrs = native_read_msr_safe(PKEYS_MSR_IA32_PKRS,
						     &snapshot->pkrs_err);
			snapshot->pkrs_valid = snapshot->pkrs_err == 0;
		}
	}

	put_cpu();
}

static const char *pkeys_yesno(bool value)
{
	return value ? "yes" : "no";
}

static void pkeys_print_safety_notes(void)
{
	pr_info("Safety notes:\n");
	pr_info("PKRU is not an MSR.\n");
	pr_info("IA32_PKRS is an MSR (index 0x%X).\n", PKEYS_MSR_IA32_PKRS);
	pr_info("RDPKRU requires CR4.PKE=1; otherwise the CPU raises #UD.\n");
	pr_info("RDMSR is privileged; it cannot be executed directly from ordinary user space.\n");
	pr_info("CPUID support does not imply the OS has enabled or uses the feature.\n");
	pr_info("Protection keys matter only with 4-level or 5-level paging and page-table key bits 62:59.\n");
	pr_info("Protection keys affect data accesses, not instruction fetch.\n");
}

static void pkeys_print_report(const struct pkeys_snapshot *snapshot)
{
	pr_info("Intel protection-key diagnostic report for logical CPU %d\n",
		snapshot->cpu);
	pr_info("Maximum supported basic CPUID leaf: 0x%08x\n",
		snapshot->max_basic_leaf);
	pr_info("CPUID leaf 0x7 available: %s\n",
		pkeys_yesno(snapshot->have_leaf7));

	if (!snapshot->have_leaf7) {
		pr_info("CPU supports PKU: no\n");
		pr_info("OS enabled PKU / OSPKE: no\n");
		pr_info("Current PKRU value: unavailable (CPUID leaf 0x7 not supported)\n");
		pr_info("CPU supports PKS: no\n");
		pr_info("Current IA32_PKRS value: unavailable (CPUID leaf 0x7 not supported)\n");
		pkeys_print_safety_notes();
		return;
	}

	pr_info("CPUID.(EAX=7, ECX=0):ECX = 0x%08x\n", snapshot->cpuid_7_0_ecx);
	pr_info("CR4 = 0x%016lx\n", snapshot->cr4);
	pr_info("CR4.PKE: %s\n", pkeys_yesno(snapshot->cr4_pke));
	pr_info("CR4.PKS: %s\n", pkeys_yesno(snapshot->cr4_pks));

	pr_info("CPU supports PKU: %s\n", pkeys_yesno(snapshot->pku));
	pr_info("OS enabled PKU / OSPKE: %s\n", pkeys_yesno(snapshot->ospke));

	if (snapshot->pkru_valid) {
		pr_info("Current PKRU value: 0x%08x\n", snapshot->pkru);
		pkeys_dump_domains("PKRU", snapshot->pkru);
	} else if (!snapshot->pku) {
		pr_info("Current PKRU value: unavailable (CPU does not support PKU)\n");
	} else if (!snapshot->ospke || !snapshot->cr4_pke) {
		pr_info("Current PKRU value: unavailable (RDPKRU requires CR4.PKE=1)\n");
	} else {
		pr_info("Current PKRU value: unavailable (internal error while collecting snapshot)\n");
	}

	pr_info("CPU supports PKS: %s\n", pkeys_yesno(snapshot->pks));
	pr_info("OS enabled PKS / CR4.PKS: %s\n", pkeys_yesno(snapshot->cr4_pks));

	if (!snapshot->pks) {
		pr_info("Current IA32_PKRS value: unavailable (CPU does not support PKS)\n");
	} else if (!snapshot->pkrs_attempted) {
		pr_info("Current IA32_PKRS value: unavailable (internal error before RDMSR)\n");
	} else if (!snapshot->pkrs_valid) {
		pr_info("Current IA32_PKRS value: unavailable (RDMSR failed, err=%d)\n",
			snapshot->pkrs_err);
	} else {
		u32 pkrs_lo = (u32)(snapshot->pkrs & 0xffffffffULL);
		u32 pkrs_hi = (u32)(snapshot->pkrs >> 32);

		pr_info("Current IA32_PKRS value: 0x%016llx\n",
			(unsigned long long)snapshot->pkrs);
		if (pkrs_hi != 0U)
			pr_info("IA32_PKRS reserved bits [63:32] are non-zero: 0x%08x\n",
				pkrs_hi);
		if (!snapshot->cr4_pks)
			pr_info("IA32_PKRS is readable, but CR4.PKS=0 so it does not currently affect access checks.\n");
		pkeys_dump_domains("IA32_PKRS[31:0]", pkrs_lo);
	}

	pkeys_print_safety_notes();
}

static int __init pkeys_detect_init(void)
{
	struct pkeys_snapshot snapshot;

	pkeys_collect_snapshot(&snapshot);
	pkeys_print_report(&snapshot);

	return 0;
}

static void __exit pkeys_detect_exit(void)
{
	pr_info("module unloaded\n");
}

module_init(pkeys_detect_init);
module_exit(pkeys_detect_exit);

MODULE_AUTHOR("OpenCode");
MODULE_DESCRIPTION("Diagnose Intel PKU/PKRU and PKS/IA32_PKRS support on x86-64");
MODULE_LICENSE("GPL");
MODULE_VERSION("1.0");
