# ShellBagsExplorer

**English** · [Türkçe](README.tr.md)

ShellBagsExplorer shows the folders that were opened on a PC, even if they were deleted since or were on a USB drive that is no longer there. Windows keeps this list in the registry (ShellBags). It is made for manual PC checks in FiveM and other games.

made by Nors

## Use
Run `build\ShellBagsExplorer.exe`. Windows asks for administrator rights, because the registry files of the users are protected. It needs Windows 10 or 11, 64-bit, and nothing else.

## What it shows
- **Last Opened**: the newest time the folder is known to have been used, itself or on the way to a folder inside it. Windows does not note every visit, so it can also have been opened later. The details say where the time comes from.
- **Status**

| Status | Meaning |
|---|---|
| On disk | There is a folder at the path |
| Recreated | There is a folder at the path, but not the recorded one: it was deleted and made again, or another drive has this letter now. Updates also do this |
| Moved | The folder was renamed or moved. The details show where it is now |
| Deleted | The folder is gone. The details say if it is in the Recycle Bin |
| Not connected | There is no drive with this letter now |
| - | Not on a drive: system folders, phones, network, inside of archives |

- **Type**: folder, drive, archive (an opened zip or rar), archive content, phone, network, Control Panel and more. **Search** is a search in Explorer: the path tells in which folder. Windows does not keep the searched word here.
- **Details** (double-click a row): first and last opening, when the folder was created and modified (as recorded and on disk now), MFT record, view settings, download address of an archive if Windows noted it, registry key and the raw data.

It reads all users of the PC, applies the registry transaction logs and recovers records that were deleted from the registry. If only a part could be recovered, the folder is shown as `(name lost)` or `(parent lost)`.

## Filters
Filters that are on combine: **Deleted** + **Since logon** shows deleted folders used since the last logon.

| Filter | Shows |
|---|---|
| Since logon | Folders used since the user's last logon |
| On disk / Deleted / Moved | Folders with that status |
| Archives | Opened zip, rar and other archives, and the folders inside them |

The search box looks in all values of a folder. Search for `(recovered)` to see records that were deleted from the registry (Windows also removes old ones by itself), and for `(icon)` to see files and folders that were not opened but had a saved icon position, mostly on the desktop.

## ShellBags Bypass
The **ShellBags Bypass** button looks for signs that the ShellBags were deleted, cleaned or kept from recording:

| Check | Looks at |
|---|---|
| ShellBags missing | The list does not exist |
| ShellBags deleted | An older, deleted list in the registry file, or many deleted records |
| Missing entries | Numbers missing from the lists, as if single folders were removed |
| Record history | Very few records, or the oldest one is much newer than Windows |
| Recording stopped | No new record in the last 7 days |
| Folder limit | `BagMRU Size` set so low that old folders are dropped |
| Recording blocked | The user may no longer write to the keys |
| UsrClass.dat replaced | The registry file is newer than the user |

FAIL is a clear sign, WARN means "look closer". Cleaner programs also cause some of these. While copied files are open, this button is **Back to this PC** instead.

## Controls
- Click a column header to sort. Drag the lines between headers or above the details to resize.
- Right-click a folder to show or copy its details, name or path, to open it, or to open its key in the Registry Editor. **Open folder** uses Explorer, so Windows records that visit too.
- Right-click a detail row to copy it.
- Keys: F5 refresh · Ctrl+F search · Enter details · Ctrl+C copy the selected folder · Up / Down / PgUp / PgDn / Home / End move · Esc close menu, clear search or close the details.
- To read copied files, drop `UsrClass.dat` and `NTUSER.DAT` (or a folder with them) on the exe, or run `ShellBagsExplorer.exe <files or folder>`. Keep the `.LOG1` and `.LOG2` files next to them. The status is not checked then.

It changes nothing in the ShellBags. While reading, it writes a temporary copy of the registry to the Temp folder and deletes it again. If it ever stops unexpectedly, it writes `ShellBagsExplorer-error.txt` next to the exe.

## Source
- `src/core`: registry hive reader, shell items, the folder list and recovery.
- `src/win`: reading the hives of the users, folder status, the bypass checks and the window.
- `tests/selftest.cpp`: checks for `src/core`: `g++ -std=c++17 tests/selftest.cpp src/core/*.cpp -o selftest && ./selftest`

## Build
It uses no third-party libraries, only Windows itself. With MinGW-w64, run `build.bat` (Windows) or `./build_mingw.sh` (Linux).
