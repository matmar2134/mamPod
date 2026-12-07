# Troubleshooting

[Back to the README](../README.md)

## Installing and starting

- **"Windows protected your PC".** mamPod is not code-signed yet. Click **More info → Run anyway**.
- **"Bad Image … libwinpthread-1.dll (or another DLL) is either not designed to run on Windows … Error status 0xc0e90002".** The files are fine. This is Windows 11's **Smart App Control** refusing to load files that aren't code-signed, and mamPod's aren't yet. Smart App Control has no per-app exception. To run mamPod, open **Windows Security → App & browser control → Smart App Control settings** and turn it **Off**. This lowers Windows' protection against unknown apps for every program, not just mamPod.
- **"mamPod is already running."** Only one copy runs at a time, so two copies can't change the same iPod at once. Look for it in the taskbar.
- **I'd rather not install anything.** Download the `.zip` from the same release instead, unzip it anywhere and run `mamPod\mamPod.exe`. Keep the files together: `mamPod.exe` needs the DLLs next to it. To remove it, delete the folder.

## The iPod

- **The iPod doesn't appear.** Check for it in File Explorer, or try another USB port or cable.
- **mamPod says the iPod appears to be formatted for Mac.** Windows can't read HFS+. To use the iPod on Windows, restore it with iTunes or Apple Devices on Windows. Restoring **erases everything on the iPod**, so copy your music off it on a Mac first.
- **"Read-only: …" in the bottom-right corner.** mamPod shows why it won't change this iPod, for example a model it can't sign the database for yet. Browsing, playback and copying songs off still work.
- **Over Remote Desktop the iPod shows "Unknown model" and no album art, and is read-only.** Windows doesn't let programs in a Remote Desktop session read the iPod's device details. Open mamPod once while signed in at the computer itself, with the iPod connected. mamPod then remembers that iPod and works with it normally over Remote Desktop too.
- **Adding songs is slow.** Songs the iPod can play are copied as they are. The time is mostly USB writing, and older iPods, nanos especially, write slowly. Formats the iPod can't play are converted first. Converted copies are kept, so adding the same song again is faster.
- **A song's extension doesn't match its contents.** A download named `.mp3` may contain AAC or WebM audio. mamPod reads the audio inside the file and uses the correct extension on the iPod. It converts formats the iPod can't play, such as WebM, at the normal AAC bitrate. If mamPod still can't read the song, check that it plays on your computer or download a fresh copy.

## Fixing problems

- **Something looks wrong after a change made with mamPod.** Open **Device → Backups…**, choose the backup from before the change, and click **Restore…**.
- **The iPod shows "No Music", mamPod says it can't read the database, or songs are missing but the iPod is still full.** The music files are usually still on the iPod. Only its database is damaged or out of date. Choose **Device → Rebuild Database…**. mamPod first shows what it found and what it will do. Then it backs up the old database and rebuilds it from the files:
  - If the database can still be read, it adds songs that are on the iPod but missing from the list, and removes entries whose file is gone. Playlists, play counts and ratings are kept.
  - If it can't be read, mamPod builds a new one. Song details and artwork come from the files' own tags. Playlists, play counts and ratings can't be recovered.
- **A song I removed is still on disk.** **Remove from Library** leaves the file in place and skips it on later scans. To bring it back, explicitly add the file or its folder again.
- **I want to free space used by duplicate songs.** Select the library's **Possible Duplicates** list and choose **Edit → Remove Extra Copies…**. Review the copy to keep in each group before you proceed. If Windows cannot move an extra to the Recycle Bin, the song stays in the library and appears in the summary.
- **Library songs are greyed out.** mamPod could not find their files. Reconnect the drive or put the files back, then rescan under **Edit → Preferences… → Library Folders**.

## Data and uninstalling

mamPod checks api.github.com for updates at most once every 24 hours after startup. Turn off **Check for updates automatically** under **Edit → Preferences…** if you prefer to check manually.

mamPod keeps its data in `%LOCALAPPDATA%\mamPod`:

| Folder or file | What it holds |
| --- | --- |
| `library.sqlite` | The library, its playlists and ratings, and what each iPod syncs |
| `library-backups` | The last five copies of the library database. mamPod makes one copy a day when it opens the library, and another before each database upgrade. |
| `backups` | iPod database backups, one folder per iPod |
| `devices` | Each iPod's device details (model and artwork formats), so it is recognized over Remote Desktop |
| `covers` | Cached library album thumbnails. mamPod removes older thumbnails as the cache fills. You can delete this folder to rebuild the thumbnails. |
| `conversions` | Converted copies of songs. **Clear** beside **Keep converted files** in Preferences frees this space. |

Uninstall from **Settings → Apps**. Installing a newer version replaces the old one and keeps this data. To remove the saved data and preferences too, delete `%LOCALAPPDATA%\mamPod` and the registry key `HKEY_CURRENT_USER\Software\mamPod`.
