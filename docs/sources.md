# Sources

Where each original file comes from. OpenVChat ships none of them. The hashes let anyone check that their own copies match the ones these notes were written from.

## V-Chat installers and archives

| File | Source | SHA-256 |
| --- | --- | --- |
| `Microsoft V-Chat 2.0 Suite Setup.zip` (Inno Setup installer; contains 2.0.0.220, Avatar Wizard 2.0, Author 1.1, worlds, the SDK 1.0 beta as PDF, dgVoodoo 2.86.3) | MS V-Chat Museum, `github.com/msvchat/msvchat.github.io`, `vchat/downloads/` | `4ea694c2253509268b87ae3fb8d0d07f0c954c819201899186d45af0b157768b` |
| `microsoft v-chat 2.0 suite.iss` (the installer's script) | same | `8f2363619d314a956d21ff0ec3605a686d85e230e7205df1865eb201ce383574` |
| `2.0.0.220 vchat2L.exe` (Microsoft's self-extracting CAB, 2.0.0.220) | archive.org item `2.0.0.220-vchat-2-l` | `ad04feb9f3c2fde8b3b8721adba04050dd3a39f47d9c19b19aa6057ac3aea149` |
| `vchat2.exe` (Microsoft's self-extracting CAB, 2.0.0.217) | archive.org item `tucows_193892_Microsoft_V-Chat` | `11d30e8467401dd3c8cf9c85066cf15eb6245742705b1273e51ff0262ce6f008` |
| `Vchat releases worlds and files.zip` (1.1, 2.0.0.172 beta and 2.0.0.217 installers, Avatar Wizard, Author 1.1, avatars, 168 world files) | archive.org item `vchatreleasesworlds` | `e3c3c05fad82530412e64ff1c2eb87237679c461c3d6b03c9cc5f5e4d89762c9` |
| `sdk.doc` (V-Chat SDK 1.0 beta documentation; the rest of the SDK is lost) | archive.org item `v-chatsdk_20221219` | `281a3cd35c45a44b26c21ef802f5bfd36d4f4a631724dcbfd329add46f15961f` |

The `vchatreleasesworlds` archive holds these installers:

| File | What it installs | SHA-256 |
| --- | --- | --- |
| `vchat1.1.exe` | V-Chat 1.1.0243 | `fbabb4a8f1ee014a24b19db7daf38e27f443d217d0cfad4ff89b8c6a604529b6` |
| `vchat2b.exe` | V-Chat 2.0.0.172 beta | `ae13fb49cdc62eda0050d2a05d0d793c4d0d93d05fcad57aa90b4394b716881b` |
| `vchat2.exe` | V-Chat 2.0.0.217 (the same file as the Tucows item above) | `11d30e8467401dd3c8cf9c85066cf15eb6245742705b1273e51ff0262ce6f008` |
| `avawiz.exe` | Avatar Wizard 2.0.0.108 | `027f56e7074117b4d8af26467aa49cc071fda0df4bbddd37a30015fa88cedaee` |
| `MSAUTH11.exe` | V-Chat Author 1.10.0005 | `0fd9a824ebcf330ff3226fc93492427e02e1ea47642e05193a3a7c53ddc82008` |

## V-Chat binaries

From the installers above.

| Build | File | SHA-256 |
| --- | --- | --- |
| 2.0.0.220 | `vchat20.exe` | `59e0752f968716fcdfe402a2a63632dfe7b62207ad3ef4f38fdbcc6243b5d412` |
| 2.0.0.220 | `chatwrap.dll` | `3606f6445fed33f1d5d3f31c9bd6241fad8f22da318e8d602abe1417bcf23cb0` |
| 2.0.0.220 | `vcgfx20.dll` | `727da5e0c86e2ea0b53924fcc9f1f42a3a9c649bb34d76166c6de63e981488da` |
| 2.0.0.220 | `vchathlp.dll` | `8c865970c2cf6e3c8a87138d0bbf7490440aad836a2048cd1fed7e343548d9bd` |
| 2.0.0.220 | `vchcomp.dll` | `fb5d16fa6407356efad35a28d000c02eebf9c8a3843afbcd1977c675b3ac2b7d` |
| 2.0.0.220 | `vchpng.dll` | `093421f1aa0336b8dab62ee4e567509fa04ba5fcbddab9433925393868705922` |
| 2.0.0.217 | `vchat20.exe` | `5d3b7e4cc40e36a7e4aca456681a6f9385a2d25ebd1564f9b90841b26db0bf13` |
| 2.0.0.217 | `chatwrap.dll` | `3c030a287d583ce7022e16af1c84382f850b9b13119e122d8e64da99cbb86d53` |
| 2.0.0.217 | `vcgfx20.dll` | `2cf069ad61055d90b9dbbeddbc376d2c93a4705e10b0d3eb6100b573341d410d` |
| 2.0.0.217 | `vchathlp.dll` | `d608cac0a1d26cc47d619d9d5e43715b4dc98d7fea7562e5435ee5e596bbce91` |
| 2.0.0.217 | `vchcomp.dll` | `a85b5ce884cbb0700cdf80ef967b1aa20f489b3c6b70e88f5f6d5ec7071f7b08` |
| 2.0.0.217 | `vchpng.dll` | `de5f115ca7af8acb72ecef275b26fcaf890b73f04ee9acb862ff6f7c9e340f4d` |
| 2.0.0.172 beta | `vchat20.exe` | `e6958424e83471522f230835bc89d0330d7f247c15f2f8f80c319da266d78d0a` |
| 2.0.0.172 beta | `chatwrap.dll` | `8fc4c66700a57f5c35293a21dff426fcdc02dae22a85c3650c79a25446a63821` |
| 2.0.0.172 beta | `vcgfx20.dll` | `88499654d80333744eaf8b613da805b561beddffc6f491fa754370476f8768a1` |
| 1.1.0243 | `VCHAT11.EXE` | `6160b7efb6145a317d9b0890a172f37bbfea80d208f96e8b3cb9d6b95f0b975c` |
| 1.1.0243 | `CHATSOCK.DLL` | `6112038cc0d4752016ed9e13c7e40f0fd4c5fef974d759bab38b9aaa6acdbc0c` |
| Avatar Wizard 2.0.0.108 | `AvaWiz2.exe` | `e7035c2c1096deeecf87ffb83b7dcee89528b28cc31a2439e3d6bae0c403d68e` |
| Author 1.1.0005 | `author11.exe` | `8210600056eb5d20a53fa4ac9bfa5039e118d029625deed61d1fba108f805169` |

The 2.0.0.220 binaries are identical in archive.org's installer and in the Museum installer.

## Documents

| Document | Source |
| --- | --- |
| Smith, Farnham & Drucker, "The Social Life of Small Graphical Chat Spaces", CHI 2000 | `microsoft.com/en-us/research/wp-content/uploads/1999/09/The-Social-Life-of-Small-Graphical-Chat-Spaces.pdf` |
| IRCX draft (Microsoft's IRC extensions) | `irchelp.org/protocol/ircx.html` |
| `.wdb` world format notes and renders | flatplaces.net ("Not Quite 3D"), Phil Richards |
| V-Chat SDK 1.0 beta documentation, a 35-page Microsoft draft of 29 November 1995 marked "Microsoft Confidential". OpenVChat uses it as a reference only: [formats.md](formats.md) restates what it says in our own words and copies none of its text. | `sdk.doc` from archive.org (above). The Museum installer's `sdk.pdf` is the same document exported with OpenOffice 4.1.1 on 27 October 2023, SHA-256 `4b1292bee19675bea60171b7d7ceacec2f6cdf401c49fd14ef845397d61b767a`. |
| Microsoft's `.wdb` reader in the Virtual Worlds 1.5 source, `vwgcache/readwdb.cpp` (Microsoft Research Source License). [formats.md](formats.md) was written from V-Chat's own binaries; this reader was only compared with it, and its code is not used. | `source.exe` from vworlds.org, Wayback Machine capture of 17 April 2001, SHA-256 `5c8f617b93056643fa2b9148520f23c13fa4c371a05ffcb675b170b63f8dd521` |

## Related tools

| Tool | Source | License |
| --- | --- | --- |
| `wdb_to_x3d` (converts V-Chat `.wdb` worlds to X3D) | `github.com/NakaginPhil/wdb_to_x3d` | GPL-3.0 (kept separate from this project) |

## Prior-art search

On 15 December 2026, GitHub repositories (`vchat20`, `"V-Chat" microsoft`, `msvchat`, `vchat decomp`, `vchat reimplementation`) and the web were searched for any decompilation, reimplementation or symbol map of V-Chat. None was found. The only V-Chat repositories are the Museum's own (`msvchat/msvchat`, `msvchat/msvchat.github.io`) and `wdb_to_x3d`.
