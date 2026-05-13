# PKS Patch Download And Apply Guide

## Short Answer

If your goal is to actually boot and run the out-of-tree PKS work tracked in `docs/knowledge/PATCH.md`, the safest starting point is not the provided `linux-7.1-rc1/` tree.

Use this order instead:

1. start from `v5.18-rc3`
2. apply `PKS/PMEM v10` first
3. optionally apply `KVM PKS virtualization v7` on top
4. treat `linux-7.1-rc1/` as a later manual rebase target

That recommendation comes directly from the retrieved cover letters:

- `PKS/PMEM v10` explicitly says it is based on `5.18-rc3`
- `KVM PKS virtualization v7` explicitly says it is based on top of the `v10` PKS core support patchset

## Why The Latest Tree Is Not Automatically Easier

`linux-7.1-rc1/` helps with investigation because:

- modern `kmap_local_page()` infrastructure is already there
- it is a good comparison target for rebasing

But it is not automatically easier for first application because:

- the historical series were written against 2020-2022 kernels
- I could not verify that the x86 PKS core, PMEM PKS, or KVM PKS series are already present in `linux-7.1-rc1/`
- old mail-based series generally drift badly against current x86, MM, DAX, and KVM code

## Recommended Baselines

### Route A: Fastest Reproducible Bring-Up

Use this if you want a realistic chance of booting a PKS-enabled kernel without doing a large rebase first.

- base kernel: `v5.18-rc3`
- required series: `PKS/PMEM v10`
- optional add-on: `KVM PKS virtualization v7`

Why this route:

- the PMEM v10 cover letter gives an exact upstream base
- the PMEM series already includes PKS core patches and tests
- the KVM v7 cover letter explicitly targets that stack

### Route B: Latest-Tree Rebase

Use this only after Route A is working, or if your real goal is upstream archaeology / forward-porting.

- base kernel: `linux-7.1-rc1/` or another current upstream checkout
- expected work: manual conflict resolution and likely logic rework, not just mechanical patch application

## Series Identifiers

These are the practical series identifiers I could verify from the first-link sources.

| Series | Message ID / Reference | Best Baseline | Notes |
| --- | --- | --- | --- |
| `pks-pmem-v10` | `20220419170649.1022246-1-ira.weiny@intel.com` | `v5.18-rc3` | Includes core PKS, PMEM protection, and PKS tests |
| `kvm-pks-v7` | `20220424101557.134102-1-lei4.wang@intel.com` | on top of `pks-pmem-v10` | KVM guest PKS virtualization |
| `trusted-keys-rfc` | `20201009201410.3209180-1-ira.weiny@intel.com` | RFC-era PKS tree | Experimental; not recommended as first target |

## Download Strategy

## Preferred Tool: `b4`

Use `b4` whenever possible. It is purpose-built for retrieving patch threads from kernel mailing lists and is much more reliable than scraping archive HTML.

Install examples:

```sh
python3 -m pip install --user b4
```

Then download patch threads into a local directory:

```sh
b4 am -o ../patches/pks-pmem-v10 20220419170649.1022246-1-ira.weiny@intel.com
b4 am -o ../patches/kvm-pks-v7 20220424101557.134102-1-lei4.wang@intel.com
b4 am -o ../patches/trusted-keys-rfc 20201009201410.3209180-1-ira.weiny@intel.com
```

The helper script added in `scripts/fetch-pks-patches.sh` automates the same lookup and also records reference URLs.

## Fallback When `b4` Is Not Available

If `b4` is unavailable:

1. use the first-link reference pages from `docs/knowledge/PATCH.md`
2. download the thread manually from a browser
3. save the thread as `mbox` if the archive offers that option
4. prefer a real Git checkout of Linux for applying mail-based series

Important limitation:

- archive HTML is a poor interchange format for mail patches
- the archive endpoints in this environment were inconsistent and sometimes protected by anti-bot systems
- so manual browser download or `b4` is the realistic fallback path

## Apply Workflow

## Route A: Historical Baseline

Create a Git checkout of upstream Linux and move to `v5.18-rc3`:

```sh
git clone https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git linux-pks
cd linux-pks
git checkout -b pks-v5.18-rc3 v5.18-rc3
```

Apply the PMEM / core / test stack first:

```sh
git am ../patches/pks-pmem-v10/*.mbx
```

If you also need KVM PKS virtualization:

```sh
git am ../patches/kvm-pks-v7/*.mbx
```

For the trusted-keys RFC, expect conflicts and design issues:

```sh
git am ../patches/trusted-keys-rfc/*.mbx
```

I would only attempt that after the first two layers are already building and booting.

## Route B: Apply Against A Plain Source Tree

Your `linux-7.1-rc1/` directory is a plain source tree, not a Git repo.

Mail-based patch application is much easier in Git. The best options are:

1. use a real Git checkout instead of the extracted tree
2. if you must use the extracted tree, initialize Git first and import the tree state yourself

Example:

```sh
cd linux-7.1-rc1
git init
git add .
git commit -m "Import linux-7.1-rc1"
git am ../patches/pks-pmem-v10/*.mbx
```

If you avoid Git entirely, you will need to convert the mail thread into plain patch files and use `patch -p1`, which is a worse workflow for a multi-patch kernel series.

## Conflict Policy

If `git am` stops:

1. inspect the failing patch
2. compare against the files called out in the cover letter
3. resolve the conflict manually
4. continue with `git am --continue`

If the series is failing repeatedly on `linux-7.1-rc1`, stop and go back to `v5.18-rc3`. That is the point where the historical base becomes the lower-risk path.

## Configure, Build, Install

After application:

```sh
make olddefconfig
make menuconfig
```

Then search for these strings inside `menuconfig`:

- `PKS`
- `DEVMAP_ACCESS_PROTECTION`
- `PKS_TEST`

Then build and install:

```sh
make -j"$(nproc)"
sudo make modules_install
sudo make install
```

Reboot into the new kernel.

## Verify The Result

This repository already contains a useful verifier in `pks-check/`.

After booting the patched kernel, you can use it to confirm:

- CPUID reports PKS
- `CR4.PKS` is enabled
- `IA32_PKRS` is readable

That is a better validation step than assuming a successful build means the feature is active.

## "Can I Just Download And Install A Kernel?"

I could not verify a stock upstream release in this workspace that already contains the exact x86 PKS + PMEM + KVM patch sets tracked in `PATCH.md`.

So the honest answer is:

- I do not have a verified vanilla tarball version that you can simply install for the full feature set
- the closest practical route is to download `v5.18-rc3`, apply `PKS/PMEM v10`, and build that custom kernel
- if you also need KVM PKS virtualization, then apply `KVM PKS virtualization v7` on top

## Recommended Order Of Effort

1. prove `PKS/PMEM v10` on `v5.18-rc3`
2. add `KVM PKS virtualization v7` if needed
3. validate with `pks-check/`
4. only then attempt a forward-port to `linux-7.1-rc1/`
