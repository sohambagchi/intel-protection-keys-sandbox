#!/usr/bin/env bash
set -euo pipefail

usage() {
  cat <<'EOF'
Usage:
  fetch-pks-patches.sh <series> [output-dir]

Series:
  pks-pmem-v10
  kvm-pks-v7
  trusted-keys-rfc
  all

Notes:
  - This helper prefers `b4` for downloading kernel patch threads.
  - If `b4` is not installed, it still writes a manifest and downloads
    reference pages where possible.
  - The historical best baseline is `v5.18-rc3` for `pks-pmem-v10`.
EOF
}

if [[ ${1:-} == "-h" || ${1:-} == "--help" || $# -lt 1 || $# -gt 2 ]]; then
  usage
  exit $([[ $# -ge 1 ]] && echo 0 || echo 1)
fi

series=${1}
out_root=${2:-patches}

mkdir -p "$out_root"

write_manifest() {
  local name=$1
  local dir=$2
  local msgid=$3
  local ref_url=$4
  local base=$5
  local depends=$6
  local notes=$7

  mkdir -p "$dir"

  cat > "$dir/README.txt" <<EOF
Series: $name
Message-ID: ${msgid:-not recorded here}
Reference: $ref_url
Recommended base: $base
Depends on: $depends

Notes:
$notes
EOF
}

fetch_reference() {
  local url=$1
  local dest=$2

  if command -v wget >/dev/null 2>&1; then
    wget -O "$dest" "$url" >/dev/null 2>&1 || return 1
    return 0
  fi

  if command -v curl >/dev/null 2>&1; then
    curl -L --fail --output "$dest" "$url" >/dev/null 2>&1 || return 1
    return 0
  fi

  return 1
}

fetch_with_b4() {
  local msgid=$1
  local dir=$2

  if [[ -z "$msgid" ]]; then
    return 1
  fi

  if ! command -v b4 >/dev/null 2>&1; then
    return 1
  fi

  b4 am -o "$dir" "$msgid"
}

handle_series() {
  local name=$1
  local msgid=$2
  local ref_url=$3
  local base=$4
  local depends=$5
  local notes=$6
  local dir="$out_root/$name"

  write_manifest "$name" "$dir" "$msgid" "$ref_url" "$base" "$depends" "$notes"

  if fetch_with_b4 "$msgid" "$dir"; then
    printf 'Downloaded %s with b4 into %s\n' "$name" "$dir"
  else
    printf 'Did not download %s via b4. ' "$name"
    if command -v b4 >/dev/null 2>&1; then
      printf 'b4 failed or no Message-ID was recorded.\n'
    else
      printf 'b4 is not installed.\n'
    fi
  fi

  if fetch_reference "$ref_url" "$dir/reference.html"; then
    printf 'Saved reference page for %s to %s/reference.html\n' "$name" "$dir"
  else
    printf 'Could not download reference page for %s; see README.txt\n' "$name"
  fi
}

case "$series" in
  pks-pmem-v10)
    handle_series \
      "pks-pmem-v10" \
      "20220419170649.1022246-1-ira.weiny@intel.com" \
      "https://lwn.net/Articles/891971/" \
      "v5.18-rc3" \
      "none; this series includes PKS core patches 1-24" \
      "Best practical starting point. Includes PKS core, PMEM stray-write protection, and PKS tests."
    ;;
  kvm-pks-v7)
    handle_series \
      "kvm-pks-v7" \
      "20220424101557.134102-1-lei4.wang@intel.com" \
      "https://marc.info/?l=linux-kernel&m=165079532831848&w=2" \
      "apply on top of pks-pmem-v10" \
      "pks-pmem-v10" \
      "Adds KVM guest PKS virtualization. The cover letter says it is based on top of the v10 PKS core support patchset."
    ;;
  trusted-keys-rfc)
    handle_series \
      "trusted-keys-rfc" \
      "20201009201410.3209180-1-ira.weiny@intel.com" \
      "https://mail.spinics.net/lists/linux-integrity/msg14758.html" \
      "RFC-era PKS tree; not recommended as first target" \
      "core PKS support plus PKS/PMEM API changes" \
      "Experimental RFC. Introduces vmalloc_pks() and trusted-key protection ideas, but the direct-map problem is explicitly unresolved in the cover letter."
    ;;
  all)
    "$0" pks-pmem-v10 "$out_root"
    "$0" kvm-pks-v7 "$out_root"
    "$0" trusted-keys-rfc "$out_root"
    ;;
  *)
    usage
    exit 1
    ;;
esac
