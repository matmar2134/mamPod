# Privacy

[Back to the README](../README.md)

mamPod only goes online for the features below. Apart from the update check, which you can turn off, each one runs only when you use it.

- **GitHub update checks.** mamPod requests the latest release and sends its version in the request's user agent. By default, it checks at startup at most once every 24 hours. Turn off **Check for updates automatically** under **Preferences → General → Updates**. **Help → Check for Updates…** still checks on request.
- **MusicBrainz album info.** Opening **Look Up Album Info…** starts a search that sends album titles and, when applicable, artist names. There is no separate switch for this online lookup. To avoid these requests, leave the dialog closed.
- **AcoustID sound identification.** **Identify by Sound…** sends a fingerprint and duration for each selected song that needs a lookup. The audio stays on your computer. mamPod can send the matching recording and release IDs to MusicBrainz to fill in tags. If AcoustID requests a user key, mamPod saves the key in your settings and includes it in future AcoustID requests.
- **MusicBrainz and Cover Art Archive artwork.** **Find Album Artwork…** searches MusicBrainz for album titles and, when applicable, artist names, then sends matching release-group IDs to Cover Art Archive to fetch covers. The search starts when the dialog opens. **Also search online (MusicBrainz and Cover Art Archive)** is on by default and can be turned off in that dialog for future searches.
- **External links.** When you choose a help, release, or MusicBrainz link, mamPod opens the requested page in your browser. MusicBrainz result links include the selected release or release-group ID.

Online lookup requests include the mamPod version in the user agent. The services also receive your IP address as part of the connection. Play history exports for Last.fm and ListenBrainz are saved locally for you to import.
