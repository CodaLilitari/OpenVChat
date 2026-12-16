#!/usr/bin/env bash
# Extracts the V-Chat 2.0 binaries and its companion tools from an installer you
# supply and checks them against the hashes in docs/sources.md. OpenVChat ships
# none of these files.
#
# Usage: tools/extract_originals.sh <installer> <output-dir>
#   <installer> is one of:
#     "Microsoft V-Chat 2.0 Suite Setup.exe"  (MS V-Chat Museum, Inno Setup; 2.0.0.220,
#                                              Avatar Wizard 2.0 and Author 1.1)
#     "2.0.0.220 vchat2L.exe"                 (Microsoft CAB self-extractor; 2.0.0.220)
#     "vchat2.exe"                            (Microsoft CAB self-extractor; 2.0.0.217)
#     "avawiz.exe"                            (Microsoft CAB self-extractor; Avatar Wizard 2.0)
#     "MSAUTH11.exe"                          (Microsoft CAB self-extractor; Author 1.1)
# Needs innoextract (Museum installer) or cabextract (Microsoft installers).
# Each installer holds only some of the files; the ones it lacks are listed as absent.
set -euo pipefail

if [ $# -ne 2 ]; then
  echo "usage: $0 <installer> <output-dir>" >&2
  exit 2
fi
installer=$1
out=$2
mkdir -p "$out"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

if innoextract --info "$installer" >/dev/null 2>&1; then
  innoextract -s -d "$work" "$installer"
else
  cabextract -q -d "$work" "$installer"
fi

modules="vchat20.exe chatwrap.dll vcgfx20.dll vchathlp.dll vchcomp.dll vchpng.dll AvaWiz2.exe author11.exe"

declare -A known=(
  [59e0752f968716fcdfe402a2a63632dfe7b62207ad3ef4f38fdbcc6243b5d412]="2.0.0.220 vchat20.exe"
  [3606f6445fed33f1d5d3f31c9bd6241fad8f22da318e8d602abe1417bcf23cb0]="2.0.0.220 chatwrap.dll"
  [727da5e0c86e2ea0b53924fcc9f1f42a3a9c649bb34d76166c6de63e981488da]="2.0.0.220 vcgfx20.dll"
  [8c865970c2cf6e3c8a87138d0bbf7490440aad836a2048cd1fed7e343548d9bd]="2.0.0.220 vchathlp.dll"
  [fb5d16fa6407356efad35a28d000c02eebf9c8a3843afbcd1977c675b3ac2b7d]="2.0.0.220 vchcomp.dll"
  [093421f1aa0336b8dab62ee4e567509fa04ba5fcbddab9433925393868705922]="2.0.0.220 vchpng.dll"
  [5d3b7e4cc40e36a7e4aca456681a6f9385a2d25ebd1564f9b90841b26db0bf13]="2.0.0.217 vchat20.exe"
  [3c030a287d583ce7022e16af1c84382f850b9b13119e122d8e64da99cbb86d53]="2.0.0.217 chatwrap.dll"
  [2cf069ad61055d90b9dbbeddbc376d2c93a4705e10b0d3eb6100b573341d410d]="2.0.0.217 vcgfx20.dll"
  [d608cac0a1d26cc47d619d9d5e43715b4dc98d7fea7562e5435ee5e596bbce91]="2.0.0.217 vchathlp.dll"
  [a85b5ce884cbb0700cdf80ef967b1aa20f489b3c6b70e88f5f6d5ec7071f7b08]="2.0.0.217 vchcomp.dll"
  [de5f115ca7af8acb72ecef275b26fcaf890b73f04ee9acb862ff6f7c9e340f4d]="2.0.0.217 vchpng.dll"
  [e7035c2c1096deeecf87ffb83b7dcee89528b28cc31a2439e3d6bae0c403d68e]="Avatar Wizard 2.0.0.108 AvaWiz2.exe"
  [8210600056eb5d20a53fa4ac9bfa5039e118d029625deed61d1fba108f805169]="Author 1.1.0005 author11.exe"
)

status=0
found=0
for m in $modules; do
  src=$(find "$work" -type f -iname "$m" | head -n 1)
  if [ -z "$src" ]; then
    echo "absent   $m"
    continue
  fi
  found=$((found + 1))
  cp "$src" "$out/$m"
  h=$(sha256sum "$out/$m" | cut -d' ' -f1)
  if [ -n "${known[$h]+x}" ]; then
    echo "ok       $m  (${known[$h]})"
  else
    echo "unknown  $m  $h"
    status=1
  fi
done
if [ "$found" -eq 0 ]; then
  echo "no V-Chat files found in $installer" >&2
  status=1
fi
exit $status
