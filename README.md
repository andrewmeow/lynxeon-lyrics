# Lynxeon Lyrics

[Русская инструкция](docs/README.ru.md) · **0.4.0 Public Beta** · Windows · Winamp x86

Follow a song line by line in a dockable Winamp panel. Search LRCLIB, select a different recording or open your own LRC or TXT file. The panel remembers its position, size and language.

![Lyrics panel showing a demo track](docs/images/lyrics.png) ![Artist and title search fields](docs/images/search.png)

The screenshots use an original demo verse. The download includes no Winamp executable, skin pack or song files.

## Compatibility

Tested with Winamp 5.9.2 build 10042 on Windows. The classic skin is the main target. Basic checks with Winamp Modern, Bento and Big Bento covered opening the panel, cached lyrics, zoom and timing. Window docking depends on the skin. This independent beta is unsigned.

## Install or update

1. Download **LynxeonLyrics-0.4.0-beta-x86.zip** from [Releases](https://github.com/andrewmeow/lynxeon-lyrics/releases/tag/v0.4.0-beta) and close Winamp.
2. Extract the archive. Copy only `gen_lyrics.dll` into the player's `Plugins` folder. If a DLL with that name already exists, back it up outside Plugins first. Windows may ask for administrator rights.
3. Restart Winamp, select a song and open **Lyrics** from the main player’s context menu.

To uninstall, close Winamp and move the DLL out of Plugins. Restore an earlier backup if needed. Your preferences and cache remain in the Winamp profile.

## Listen

Open Lyrics from the main Winamp context menu or press Ctrl+Alt+L in the classic player. Leave it open to restore it on startup. Close the panel to stop automatic lookups. Right-click a footer button to choose English or Russian. Hover over buttons for help.

- SEARCH edits the artist and title. FIND searches LRCLIB. Select a different recording from the list if necessary.
- FILE opens plain TXT or timed LRC up to 500,000 bytes. Use UTF-8, Windows-1251 or UTF-16LE with BOM.
- AUTO follows timed lines. Minus decreases the delay and plus increases it in 0.5 second steps. Click the value to reset. Ctrl + mouse wheel changes text size.

## Privacy and cache

While open, the panel sends artist and title to LRCLIB for online searches and a record ID for downloads. Automatic lookup resumes when the panel reopens. Audio is never uploaded. The service may log your IP, client version and request URL. Avoid private search terms. See the [LRCLIB privacy policy](https://lrclib.net/privacy). Availability and timing depend on the recording. If rate limited, wait and retry with FIND.

CACHE is off on fresh profiles. When enabled it stores lyrics, selection and delay locally under LynxeonLyrics/cache next to winamp.ini. Entries are keyed by file path, unencrypted, without expiry. Turning CACHE off stops reads and writes but keeps files. Right-click CACHE and confirm Clear automatic cache to remove automatic downloads and their timing adjustments. Manual selections and imported files are kept. Close Winamp and move the cache folder elsewhere to remove all entries from the profile.

See the [LRCLIB API documentation](https://lrclib.net/docs.txt) for service details. This project is independent of Winamp and LRCLIB.

## Build from source

Use 64-bit Windows, PowerShell, Visual Studio Build Tools with the MSVC x86/x64 C++ toolchain and a Windows 10 or 11 SDK in their standard locations. The source includes the JSON header. No Winamp installation or network download is needed for the default build.

```powershell
.\build.ps1
```

The script verifies the vendored header, runs the unit tests and simulated offline checks, and verifies the 32-bit DLL and its Winamp entry point. The installable files are in `out\package`. Copy the DLL as described above.

The optional command `.\out\tests.exe online` sends a Coldplay / Yellow lookup to LRCLIB. The default tests use fixtures.

## License and dependencies

The plug-in code is available under the [MIT License](LICENSE). The vendored nlohmann/json header is pinned to [3.11.3](https://github.com/nlohmann/json/releases/tag/v3.11.3) under MIT. Its notice is in `vendor/LICENSE.json.txt` in the source tree and `LICENSE.json.txt` in the binary package.

Winamp, skin artwork, third-party trademarks and lyrics retrieved by users are outside the scope of the plug-in license. The panel reads artwork from the installed player or active skin at runtime.
