# PKS Patch Status

## Scope

This file is based on `docs/knowledge/PATCH.md` and follows your rule for status collection:

- for each category, start from the first link listed in `PATCH.md`
- do not assume unverified merge status
- distinguish between what the linked cover letter says, and what is actually visible in the provided `linux-7.1-rc1/` source tree

## Current Tree Snapshot

The workspace contains a plain source tree at `linux-7.1-rc1/`. It is not a standalone Git checkout.

What I verified in that tree:

- I did not find `arch/x86/include/asm/pks.h`.
- I did not find `include/linux/pks.h`.
- I did not find `tools/testing/selftests/x86/test_pks.c`.
- I did not find `ARCH_ENABLE_SUPERVISOR_PKEYS` or `ARCH_HAS_SUPERVISOR_PKEYS`.
- I did not find the PMEM stray-write symbols from the v10 series such as `pks_fault_mode` or `PGMAP_PROTECTION`.
- I did find `X86_FEATURE_PKS` in `tools/testing/selftests/kvm/include/x86/processor.h`.
- I did find widespread `kmap_local_page()` / `kmap_local_folio()` usage, which helps with the historical context around the PMEM work.

Bottom line: the provided `linux-7.1-rc1/` tree is useful as a modern comparison target, but I could not verify that it already contains the x86 PKS core, PMEM PKS, or KVM PKS virtualization series tracked in `PATCH.md`.

## 1. Core x86 PKS Support

First link used:

- `https://www.spinics.net/lists/linux-doc/msg94158.html`

What the cover letter says:

- This is `V6 00/10`, dated 2021-04-01.
- It introduces x86 supervisor protection keys as a core feature.
- The series adds PKS setup code, CPUID plumbing, Kconfig support, a kernel API, PKRS save/restore across context switches, PKRS save/restore across exceptions, and PKS test code.
- The cover letter explicitly says this series was originally part of a larger PMEM / `kmap()` conversion effort, and points at the parallel `kmap_local_page()` conversion work as important context.

Practical interpretation:

- This is the clean standalone summary of the core x86 PKS design.
- It is a core-enablement series, not a full consumer/use-case stack by itself.
- The cover letter does not record an exact base tag or base commit.

Status relative to `linux-7.1-rc1/`:

- I could not verify that this exact core series is present in the provided tree.
- The key files added by the series are not present under the expected names.

## 2. PKS/PMEM Stray-Write Protection

First link used:

- `https://lore.kernel.org/lkml/20220419170649.1022246-1-ira.weiny@intel.com/`

The lore endpoint was blocked in this environment, so I used the linked LWN mirror for the cover-letter content.

What the cover letter says:

- This is `V10 00/44`, dated 2022-04-19.
- It is explicitly based on `5.18-rc3`.
- The series is split into three sections:
- patches `1-24`: PKS core
- patches `25-36`: PMEM stray-write protection
- patches `37-44`: PKS tests
- The PMEM part adds protection for DAX / `dev_pagemap` backed PMEM against stray kernel writes.
- It introduces `memremap.pks_fault_mode` with `relaxed` and `strict` handling modes.
- It explicitly does not support long-lived `kmap()` access for protected PMEM pages and instead relies on thread-local mappings such as `kmap_local_page()`.

Practical interpretation:

- This is the best documented application baseline in `PATCH.md` because it includes the PKS core, a concrete consumer, tests, and an explicit upstream base (`5.18-rc3`).
- If the goal is to boot a kernel with out-of-tree x86 PKS functionality and actually exercise it, this is the most practical starting point.

Status relative to `linux-7.1-rc1/`:

- I could not verify that the PMEM stray-write implementation is present in the provided tree.
- I did not find the PMEM-specific symbols called out by the series.

## 3. PKS for Trusted Keys

First link used:

- `https://mail.spinics.net/lists/linux-integrity/msg14758.html`

What the RFC cover letter says:

- This is `RFC 0/2`, dated 2020-10-09.
- It depends on the separate core PKS series and on the PKS/PMEM support because of a PKS API change there.
- It also points at an out-of-tree branch: `https://github.com/weiny2/linux-kernel/tree/pks-rfc-v3`.
- It introduces a `vmalloc_pks()` call and a PKS-based protection scheme for trusted-key memory.
- The cover letter explicitly says the direct-map is not protected by the current approach and lists multiple unresolved design directions for fixing that.

Practical interpretation:

- This is clearly experimental RFC work, not a polished "apply this on top of latest" series.
- It is more of a design exploration on top of earlier PKS work than a recommended first bring-up target.

Status relative to `linux-7.1-rc1/`:

- I did not find `vmalloc_pks()`.
- I did not find trusted-key PKS integration matching this RFC.
- The tree does contain newer PowerVM / `plpks` trusted-key related code, but that is a different feature line and should not be confused with this x86 PKS RFC.

## 4. KVM PKS Virtualization Support

First link used:

- `https://lore.kernel.org/lkml/20220424101557.134102-1-lei4.wang@intel.com/`

The lore endpoint was blocked in this environment, so I used the linked MARC mirror for the cover-letter content.

What the cover letter says:

- This is `v7 0/8`, dated 2022-04-24.
- It is explicitly based on top of the `v10` PKS core support kernel patchset.
- It adds KVM support for PKS CPUID enumeration, VM-entry / VM-exit PKRS handling, guest exposure of `IA32_PKRS`, and nested VMX support.
- The cover letter explicitly says PKS is not supported for shadow paging in this series.

Practical interpretation:

- This is not standalone.
- It should be treated as a follow-on layer to the `PKS/PMEM v10` baseline, not as an independent patchset to apply directly to a stock tree.

Status relative to `linux-7.1-rc1/`:

- I found `X86_FEATURE_PKS` in the KVM selftest header.
- I did not verify KVM PKS virtualization support in `arch/x86/kvm/` matching the v7 series.
- In other words: the feature bit name exists in test code, but that is not evidence that the KVM PKS virtualization series is present.

## 5. Related `kmap_local_page()` / Highmem Context

First link used:

- `https://lore.kernel.org/lkml/20201009195033.3208459-1-ira.weiny@intel.com/`

This category is background context, not a self-contained feature branch.

What the linked discussion contributes:

- It captures why PKS-based PMEM protection interacts directly with the mapping model.
- The later PMEM series makes this explicit: short-lived, thread-local mappings are compatible with PKS, while long-lived `kmap()` style usage is a problem.

Status relative to `linux-7.1-rc1/`:

- The modern tree already has extensive `kmap_local_page()` and `kmap_local_folio()` usage.
- That means the mapping-side historical blocker is much less severe on a modern tree than it was in the early RFC period.
- This helps rebasing, but it does not mean the PKS PMEM series itself is present.

## 6. Context / Background

First link used:

- `https://www.kernel.org/doc/html/latest/core-api/protection-keys.html`

What this documents:

- current upstream documentation for memory protection keys
- user-space PKU on x86
- arm64 protection-key support

What it does not establish:

- it does not prove that the x86 supervisor PKS series from `PATCH.md` landed upstream
- it does not document the PMEM or KVM PKS series

Status relative to `linux-7.1-rc1/`:

- The tree's `Documentation/core-api/protection-keys.rst` still documents PKU and arm64 pkeys.
- I did not find x86 supervisor PKS documentation there.

## Recommended Reading Order

If the goal is to run the features rather than archive the history, the most useful sequence is:

1. `PKS/PMEM v10` as the practical baseline
2. `KVM PKS virtualization v7` only if guest virtualization support is needed
3. `trusted keys RFC` only as an experimental follow-on
4. `core PKS v6` and the `kmap_local_page()` context threads as design background

## Working Conclusion

- The cleanest practical patch baseline in this repository's references is `PKS/PMEM v10`, because it includes the core PKS work and states an exact base of `5.18-rc3`.
- `KVM PKS virtualization v7` should be treated as a dependent layer on top of that.
- `trusted keys RFC` is exploratory and depends on earlier RFC-era PKS code.
- The provided `linux-7.1-rc1/` tree should be treated as a modern rebase target, not as evidence that these historical patch series are already present.
