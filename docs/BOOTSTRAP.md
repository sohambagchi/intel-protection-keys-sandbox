# Protection-Key Diagnostic Bootstrap

## What Was Written

The repository now contains `pks-check/pkeys_detect.c`, a single-file Linux kernel module for x86-64 that detects and reports Intel protection-key support for:

- PKU / PKRU for user-mode pages.
- PKS / IA32_PKRS for supervisor-mode pages.

This is a kernel-mode implementation because you explicitly chose the kernel path. That choice matters for PKS because `IA32_PKRS` is an MSR and `RDMSR` is privileged. A normal user-space program cannot read it directly.

## Why This Form Was Chosen

The original requirement allowed one of two PKS implementations:

- a kernel-mode version that reads `CR4` and `IA32_PKRS`, or
- a Linux user-space version that uses `/dev/cpu/N/msr`.

The kernel-module form was selected because it can directly and safely read the architectural state the task asked for:

- `CPUID`
- `CR4`
- `PKRU`
- `IA32_PKRS`

That keeps the diagnostic close to the hardware and avoids permission-model issues around `/dev/cpu/N/msr`.

## What The Module Does

When the module is loaded, it prints a concise report to the kernel log for the current logical CPU.

The report includes:

- maximum supported basic CPUID leaf
- whether CPUID leaf `0x7` exists
- raw `CPUID.(EAX=7, ECX=0):ECX`
- whether the CPU supports PKU
- whether the OS enabled PKU via OSPKE / `CR4.PKE`
- current `PKRU` value when it is safe to read
- whether the CPU supports PKS
- whether the OS enabled PKS via `CR4.PKS`
- current `IA32_PKRS` value when readable
- per-domain AD/WD decode tables for `PKRU` and `IA32_PKRS[31:0]`

## Why Each Step Exists

### Step 1: Pin Execution To One Logical CPU

The code uses `get_cpu()` / `put_cpu()` while collecting the snapshot.

Why:

- `CR4`, `PKRU`, and `IA32_PKRS` are per-logical-CPU state.
- Without pinning, the task could migrate between CPUs while collecting the values.
- Migration during collection could create a mixed report where `CPUID`, `CR4`, `PKRU`, and `PKRS` came from different CPUs.

Implication:

- The report is coherent for one logical CPU at module-load time.
- On Linux, these settings are typically system-consistent, but this is still the correct defensive design.

### Step 2: Read CPUID Leaf 0 First

The code reads `CPUID` with leaf `0` and captures `EAX` as the maximum supported basic CPUID leaf.

Why:

- The requirement explicitly said not to assume leaf `0x7` exists.
- `CPUID.(EAX=7, ECX=0)` is valid only if the maximum basic leaf is at least `0x7`.

Implication:

- The tool will not decode feature bits from a leaf that the processor does not advertise.
- If leaf `0x7` does not exist, the module reports that PKU and PKS cannot be established through the required interface.

### Step 3: Read `CPUID.(EAX=7, ECX=0):ECX`

If leaf `0x7` exists, the module reads subleaf `0` and decodes the required ECX bits:

- `ECX[3]`  = `PKU`
- `ECX[4]`  = `OSPKE`
- `ECX[31]` = `PKS`

Why:

- These are the architecturally defined feature bits you requested.
- `PKU` means the CPU supports protection keys for user-mode pages.
- `OSPKE` means the OS has enabled `CR4.PKE`, which in turn makes `RDPKRU` and `WRPKRU` architecturally usable.
- `PKS` means the CPU supports protection keys for supervisor-mode pages.

Implication:

- CPU support and OS enablement are different things.
- A CPU can support PKU while the OS leaves `CR4.PKE` clear.
- A CPU can support PKS while the OS leaves `CR4.PKS` clear.

### Step 4: Read `CR4`

The module reads `CR4` directly and checks:

- `CR4.PKE` bit 22
- `CR4.PKS` bit 24

Why:

- `OSPKE` is defined to reflect `CR4.PKE`, but reading `CR4` directly is the most direct kernel-mode confirmation.
- For PKS there is no CPUID bit analogous to `OSPKE`; kernel mode can determine actual enablement by reading `CR4.PKS`.

Implication:

- The report distinguishes support from enablement.
- If `PKS=1` but `CR4.PKS=0`, the CPU supports PKS but it is not currently active in access-right checks.

### Step 5: Read `PKRU` Only When It Is Safe

The module executes `RDPKRU` only when both of these are true:

- `CPUID.7.0:ECX.OSPKE = 1`
- `CR4.PKE = 1`

The inline assembly explicitly sets `ECX=0` before executing the instruction.

Why:

- Architecturally, `RDPKRU` requires `ECX=0`.
- If `CR4.PKE=0`, `RDPKRU` raises `#UD`.
- The double-check avoids executing it when the architectural state looks inconsistent.

Implication:

- The module avoids faulting just to discover that PKRU is unavailable.
- The printed `PKRU` value is the live register value for the current logical CPU.

Important detail:

- `PKRU` is not an MSR.
- It must not be read with `RDMSR`.
- It is accessed with `RDPKRU` / `WRPKRU`.

### Step 6: Decode `PKRU` Into 16 AD/WD Pairs

The module decodes `PKRU` as 16 protection-key domains.

For domain `i`:

- bit `2*i` is `ADi` (access disable)
- bit `2*i + 1` is `WDi` (write disable)

Why:

- This is the architectural layout of the 32-bit register.
- Raw hex is useful, but the per-domain table is the human-usable diagnostic output.

Implication:

- You can immediately see which keys disable reads and/or writes for user-mode linear addresses.

### Step 7: Read `IA32_PKRS` Only If PKS Is Supported

If `CPUID.7.0:ECX.PKS = 1`, the module reads `IA32_PKRS` MSR `0x6E1` using `native_read_msr_safe()`.

Why:

- The requirement said to read `IA32_PKRS` only if CPUID reports PKS support.
- `native_read_msr_safe()` is more robust than raw `RDMSR` because it returns an error instead of crashing the kernel on fault.

Implication:

- The module satisfies the direct-hardware requirement while still behaving like a diagnostic tool rather than a crash trigger.

Important detail:

- `IA32_PKRS` is an MSR.
- `RDMSR` is privileged.
- This is exactly why the kernel-mode implementation is suitable here.

### Step 8: Decode `IA32_PKRS[31:0]`

The module decodes the low 32 bits of `IA32_PKRS` using the same 16-domain AD/WD layout as `PKRU`.

Why:

- The SDM defines the same pair structure for supervisor protection-key rights.
- The task explicitly required decoding domains `0..15`.

Implication:

- The table shows which supervisor protection keys disable reads and/or writes.

Important reserved-bit rule:

- `IA32_PKRS[63:32]` is reserved.
- The module treats only `IA32_PKRS[31:0]` as effective rights bits.
- If reserved upper bits are non-zero, the module prints that fact because it is architecturally suspicious.

### Step 9: Print Safety Notes In The Report

The module finishes with explicit safety notes.

Why:

- Protection-key diagnostics are easy to misread.
- The requested notes capture the architectural boundaries and the most common mistakes.

Implication:

- The log output is not only a yes/no feature probe; it also explains what the numbers do and do not mean.

## Architectural Meaning Of The Results

### If `PKU=yes` But `OSPKE=no`

This means the CPU implements PKU, but the OS has not enabled `CR4.PKE`.

Implications:

- `RDPKRU` and `WRPKRU` are not usable.
- `PKRU` does not currently participate in access checks.
- User-mode page protection keys exist architecturally, but the OS has not turned the feature on.

### If `PKS=yes` But `CR4.PKS=no`

This means the CPU implements PKS, but supervisor protection keys are not enabled.

Implications:

- `IA32_PKRS` can still be read in kernel mode on supporting hardware.
- Its current contents do not affect access checks while `CR4.PKS=0`.

### If Both Support And Enablement Are Present

Then the machine has both the hardware capability and the current OS activation for that feature.

Implications:

- `PKRU` is active for user-mode data accesses when `CR4.PKE=1`.
- `IA32_PKRS` is active for supervisor-mode data accesses when `CR4.PKS=1`.

## Important Architectural Limits

### Protection Keys Do Not Control Instruction Fetch

Protection keys affect data accesses only.

Implication:

- They do not replace NX/XD or execute permissions.
- A page can still need separate instruction-fetch controls.

### Protection Keys Depend On Paging Mode And Page Metadata

The SDM requirement is that protection keys matter only with 4-level or 5-level paging, using page-table-entry protection-key bits `62:59`.

Implication:

- Merely having PKU or PKS enabled does not change access rights for pages that are not mapped with protection-key metadata.

### CPUID Is Necessary But Not Sufficient

CPUID tells you what the CPU can do and, for OSPKE, whether the OS enabled `CR4.PKE`.

Implication:

- It does not prove that software is actively using the feature for any particular page mapping.

## Build And Run

This repository now also contains `pks-check/Makefile`:

```make
obj-m += pkeys_detect.o

KDIR ?= /lib/modules/$(shell uname -r)/build
PWD  := $(shell pwd)

.PHONY: all clean

all:
	$(MAKE) -C $(KDIR) M=$(PWD) modules

clean:
	$(MAKE) -C $(KDIR) M=$(PWD) clean
```

Build from the `pks-check/` directory with:

```sh
cd pks-check
make
```

Clean build outputs with:

```sh
cd pks-check
make clean
```

Or invoke Kbuild directly:

```sh
make -C /lib/modules/$(uname -r)/build M="$PWD" modules
```

Load and inspect the report:

```sh
cd pks-check
sudo insmod pkeys_detect.ko
journalctl -k -n 100 --no-pager
```

Unload the module:

```sh
sudo rmmod pkeys_detect
```

## Expected Output Shape

The exact values depend on the machine, but the output is designed to look like this:

```text
pkeys_detect: Intel protection-key diagnostic report for logical CPU 0
pkeys_detect: Maximum supported basic CPUID leaf: 0x00000016
pkeys_detect: CPUID leaf 0x7 available: yes
pkeys_detect: CPUID.(EAX=7, ECX=0):ECX = 0x80000018
pkeys_detect: CR4 = 0x00000000003506f0
pkeys_detect: CR4.PKE: yes
pkeys_detect: CR4.PKS: no
pkeys_detect: CPU supports PKU: yes
pkeys_detect: OS enabled PKU / OSPKE: yes
pkeys_detect: Current PKRU value: 0x00000000
pkeys_detect: PKRU per-key AD/WD table:
...
pkeys_detect: CPU supports PKS: yes
pkeys_detect: OS enabled PKS / CR4.PKS: no
pkeys_detect: Current IA32_PKRS value: 0x0000000000000000
...
```

## Why The Code Is Structured This Way

The source is intentionally small and explicit:

- `pkeys_collect_snapshot()` gathers the hardware state.
- `pkeys_print_report()` formats the result.
- `pkeys_dump_domains()` decodes the 16 AD/WD pairs.
- `pkeys_rdpkru()` uses the minimum necessary inline assembly.

This split keeps the code readable while avoiding unnecessary abstractions.

## Limitations

- The module reports one coherent snapshot from the logical CPU it ran on during module initialization.
- It does not walk page tables, so it does not prove that any particular mapping uses protection-key bits `62:59`.
- It does not modify PKRU, PKRS, CR4, or page tables; it is strictly diagnostic.
- It does not attempt a user-space `/dev/cpu/N/msr` path because the kernel-mode implementation was chosen instead.

## Bottom Line

`pks-check/pkeys_detect.c` is a direct-hardware diagnostic for x86-64 Linux kernel mode. It differentiates support from enablement, reads the architecturally correct registers, avoids undefined or fault-prone probing, and explains the limits of what the reported values mean.
