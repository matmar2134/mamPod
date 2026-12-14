# Features

[Back to the README](../README.md) · What's coming next is in the [roadmap](../README.md#roadmap).

## Common tasks

| To... | Do this |
| --- | --- |
| Add music | Drop files or folders onto **Library** or the iPod in the sidebar, or use **File → Add Songs…** (Ctrl+Shift+A) |
| Import an iTunes library or playlist files | Use **File → Import iTunes Library…** for an XML export or **File → Import Playlist…** for M3U, M3U8 and PLS files |
| Copy library songs to an iPod | Drag them onto the iPod or one of its playlists, or use **Edit → Add to iPod**. Formats the iPod can't play are converted. |
| Sync an iPod | **Device → Sync Settings…** to choose what goes on it, then **Sync iPod** to review and confirm |
| Play a song | Double-click it, or press Enter. Space pauses. |
| Edit song info | **F2** on a cell, or **Edit → Song Info…** (Ctrl+I) for several songs and artwork |
| Find missing covers | **Edit → Find Album Artwork…** finds covers for albums and singles in the library or on the iPod. Pick covers, then click **Apply**. |
| Fill in missing tags | **Edit → Look Up Album Info…** matches albums from the library or iPod on MusicBrainz and shows every change before saving it. |
| Identify songs with missing tags | Select songs in the library and choose **Edit → Identify by Sound…** in an official release build |
| Rate a song | Click a star in the **Rating** column |
| Make a playlist | **Playlist → New Playlist from Selection…** (Ctrl+Shift+N), or drag songs onto a playlist |
| Make a smart playlist | **Playlist → New Smart Playlist…** (Ctrl+Alt+N): songs that match rules, such as rating, plays or date added. Edit it later with **Edit Smart Playlist…** |
| Remove songs | **Shift+Delete**. Removing from the library keeps the files. Deleting from the iPod deletes them there. |
| Copy songs to the computer | **File → Copy Selected Songs to Computer…** or **Copy All Songs…** |
| Undo a change on the iPod | **Device → Backups…**, pick the backup from before the change, then **Restore…** |
| Change the theme, conversion and library folders | **Edit → Preferences…** |

## Browsing

Use **Albums** to browse covers and open an album in the grid or on a dedicated page. **Artists** and **Genres** show album details beside a searchable list. **Recently Added** shows albums with songs added in the past 90 days, or the latest 50 albums when fewer than 12 qualify. These views are available for the library and connected iPods.

The search box filters the current browse view. Use **View** to change the cover size, album order and how albums open. Album and track selections use the same actions and context menu as the song list.

## Music library

- Browse, search, play and edit the music on your computer, with playlists and album art.
- Add library folders and scan them in the background. Songs appear as the scan runs. Rescans read new and changed files, and keep missing songs visible in grey.
- Import songs, playlists, ratings and play history from an iTunes Library XML export, or import M3U, M3U8 and PLS playlist files.
- **File → Organize Library…** previews moves into artist and album folders before renaming files. **Keep library folder organized** in Preferences applies the layout after tag edits and is off by default.
- Edits to song tags are saved in the music files. Library ratings stay in mamPod's database. Removing songs from the library leaves their files on disk.
- Copy library songs to the iPod or to one of its playlists, from the sidebar or the Edit menu. A song that's already on the iPod goes into the playlist without being copied again.

## Sync

- **Manual** (the default) keeps songs you copied yourself up to date.
- **Everything** syncs the whole library.
- **Selected** chooses songs by playlist, artist, album or genre.
- Library playlists are copied to the iPod in the same order and kept up to date. Sync only changes playlists it made, and never playlists you made on the iPod.
- A preview shows what will be added, updated and removed, and the space needed, before anything changes.
- Sync saves in batches, so you can stop it and carry on later.
- Songs that aren't in your library are kept, unless you choose to remove them.
- Optionally, mamPod offers to sync when an iPod connects. It always asks first.
- **Plays, skips and ratings come back to the library.** When you plug in an iPod, plays and skips since the last sync are added to the library, and "last played" is updated. A rating changed on the iPod goes to the library, and one changed in the library goes to the iPod at the next sync. If both changed, the iPod wins. Each iPod is counted separately, so no play is counted twice.

## Device

- Detects iPods automatically when they're plugged in, and supports several at once.
- Shows the iPod's name, model, generation, model number, firmware, serial number, capacity and free space. This includes the real capacity of iPods with upgraded storage.
- Renames the iPod from the Device menu.
- Identifies iPods whose `SysInfo` file is empty by reading the device information directly over USB (Windows, read-only, no administrator rights needed). It remembers them, so the iPod is still recognized over Remote Desktop.
- Signs the database with the device-specific checksum that the iPod classic and nano 3G/4G require (hash58). Verified on a real iPod classic 6G.
- Detects iPods that appear to be formatted for Mac, and explains how to restore them for Windows.
- Safe eject (Windows).
- Opens a copied `iPod_Control` folder, such as a backup, as if it were an iPod.
- **iPod shuffle.** mamPod writes the shuffle's own database (`iTunesSD`) along with the usual one, and keeps settings iTunes made there, such as the volume limit. Plays recorded on the shuffle come back like on other iPods. Songs it can't play are converted: AIFF becomes Apple Lossless, and on the 1st and 2nd gen, Apple Lossless becomes AAC.
- **VoiceOver** for the iPod shuffle (3rd and 4th gen). Turn it on or off with **Enable VoiceOver** on the iPod's summary page. mamPod records each song's title and artist, and each playlist's name, with the computer's text-to-speech voice. After that, only new or renamed songs are recorded. The 4th gen needs VoiceOver to switch playlists.
- **Rebuild the database** from the music files on the iPod. This recovers from "No Music", a damaged database, or songs that take up space but don't show. It previews what it will change first, keeps playlists and play counts when the old database can still be read, and backs up the old database.

## Browsing and playback

- A fast, sortable, searchable song table that handles libraries of 20,000+ songs. Sorting by artist keeps albums together in track order, with natural number ordering.
- **Smart playlists** in the library, with match-any or match-all rules, sorting and limits. Supported iTunes smart playlists can be imported and synced as live smart playlists on the iPod.
- Playlists, smart playlists and the podcasts list in a sidebar. On-The-Go playlists are shown, and saved as regular playlists on the next database write.
- Album art for the selected or playing song.
- Plays songs from the library or directly from the iPod, with play/pause, previous/next, seeking, volume, shuffle and repeat. The **Controls** menu has all of these, plus **Play Recent** and **Go to Current Song** (Ctrl+L).
- **Up Next:** the queue button opens what's playing next, what played before, and the playing song's lyrics when they're saved in the file.
- **Possible Duplicates** lists songs with matching artist and title and lengths within three seconds. Different numbered positions on the same album are treated as different versions.
- In the library's **Possible Duplicates** list, choose **Edit → Remove Extra Copies…** to review groups, choose which copy to keep, and move the extras to the Recycle Bin. mamPod combines listening stats and transfers playlist entries and iPod links to the copy you keep.
- **Remove from Library** keeps files on disk and skips them on future scans. Explicitly adding the files or their folder restores them to the library.

## Managing music on the iPod

- **Add songs** from a menu or by dragging files and folders onto the window. Tags and embedded cover art are read automatically, and songs already on the iPod are skipped.
- **Save space with AAC.** In **Device → Sync Settings…**, choose to convert lossless songs to AAC when copying them to this iPod. The library keeps the originals. The sync preview lists replacements and estimates the space saved or needed. This also works in Manual mode for songs copied from the library. Turn it off and sync again to use the usual formats from Preferences.
- **Automatic conversion** of formats the iPod can't play (FLAC, Ogg Vorbis, Opus, WMA, APE, WavPack and more) to Apple Lossless or AAC. Hi-res files (above 48 kHz) become iPod-compatible files too.
- **Converted files are kept** (up to 5 GB by default), so adding a song again doesn't convert it again.
- **Edit song info** for one song or many at once: title, artist, album artist, album, genre, composer, comment, year, track and disc numbers, rating, compilation and artwork. With several songs selected, only the fields you change are applied. Most fields can also be edited in the table with F2.
- **Find album artwork:** **Edit → Find Album Artwork…** checks library album folders for covers (cover.jpg, folder.png and so on). Choose **All**, **Albums** or **Singles**, then click **Find Artwork** to search MusicBrainz and the Cover Art Archive. A song with no album name or an album name that matches its title gets its own row. Pick a cover per row, then apply. Covers are saved at up to 1000 × 1000 pixels and small images are marked as low resolution.
- **Look up album info:** **Edit → Look Up Album Info…** matches each album to a release on MusicBrainz and fills in what's missing: year, track and disc numbers, album artist and genre. Optionally it also corrects titles and artists that differ. Every change is listed per song before anything is written, and you can pick another release when the match is wrong.
- **Look up songs on the iPod:** select the iPod and use either lookup from **Edit**. For songs linked to the library, changes are saved there and the next sync updates the iPod without copying the songs again. For songs only on the iPod, mamPod backs up the database and saves changes directly to it. Lookups that save changes require a writable iPod.
- **Identify by sound:** Select songs in the library and choose **Edit → Identify by Sound…**, or use the song context menu. Official releases include this feature. mamPod fingerprints only the selected songs on your computer. It sends one AcoustID request at a time, at most three per second, and uses MusicBrainz to fill in release details. Matches and no-match results are saved in the library so repeat lookups can use the cache. Review the proposed title, artist, album, track number and year, then check the songs you want to update and click **Apply**. If AcoustID asks for a user key, copy it from your [AcoustID account](https://acoustid.org/api-key).
- **Delete songs** from the iPod, including their files and playlist entries.
- **Playlists**: create (empty or from a selection), rename, delete, add songs (by menu or drag and drop) and remove songs.
- **Automatic database backup before every change.** Backups are incremental (unchanged files are hard-linked), and any backup can be restored from **Device → Backups**.
- Stopping a long add partway keeps everything added so far.

## Getting music and data off the iPod

- Copy selected songs, or the whole iPod, to a folder on the computer, organized as `Artist/Album/01 Title.ext`.
- Export playlists as `.m3u8` files, together with their songs.
- Export plays recorded on the iPod as a `.scrobbler.log` file for Last.fm or ListenBrainz. mamPod offers to do this before a change would merge those plays into the total play counts.

## Interface

- Clickable stars in the Rating column. The song list keeps its selection and scroll position after edits.
- Light, dark or system theme, with a choice of accent color.
- Under **Edit → Preferences… → Performance**, **Songs processed at once** sets how many songs mamPod converts for the iPod, analyzes for volume, or fingerprints for Identify by Sound at a time. Automatic uses one song per physical core where available.
- Windows installer (MSI) of about 35 MB, with an FFmpeg built just for mamPod's formats.
- **Update notices.** mamPod can tell you when a new stable release is available. Open **Help → Check for Updates…** to check anytime. **Download** opens the release page in your browser.

## Sound Check

- mamPod reads track volume from ReplayGain or iTunes tags when you add songs.
- Use **Edit → Analyze Volume…** in the library to measure songs without volume information. Select songs to analyze them, or clear the selection to analyze all songs that need it. mamPod saves each result as it finishes.
- Sync sends the values to the iPod without copying the songs again. Turn on **Sound Check** in the iPod's settings to use them.
- **Edit → Preferences…** lets you turn off **Set Sound Check values on the iPod**.

## Planned

The [roadmap in the README](../README.md#roadmap) lists what's coming, roughly in order. The [library and sync design](library-and-sync.md#building-it-in-stages) describes how the library stages were built.
