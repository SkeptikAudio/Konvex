# Installing Konvex

Konvex is a Windows plugin (64-bit **VST3**, for Windows 10 and 11). It is
distributed as a plain `.zip` file — there's no installer. This guide walks
through placing the plugin file in the right folder.

*A Mac version is not available yet.*

## Windows

1. Unzip the download. You should see a folder named `Konvex.vst3`.
2. Copy the whole `Konvex.vst3` folder into:
   ```
   C:\Program Files\Common Files\VST3\
   ```
   You'll need administrator rights to copy into this folder — if Windows
   asks for permission, allow it.
3. Open your DAW and rescan your plugins if it doesn't pick up Konvex
   automatically (usually somewhere under Options/Preferences → Manage
   Plugins → Rescan or Verify).

To uninstall, delete the `Konvex.vst3` folder from the same place.

## If something goes wrong

**Windows shows a warning about an unknown publisher.** Konvex isn't
digitally signed yet, so Windows is being cautious about software it
doesn't recognise. The plugin itself is safe. If a warning appears, choose
**More info → Run anyway**.

**Your DAW doesn't load it, or it says the file is blocked.** Windows marks
files from the internet as "blocked". Right-click the downloaded `.zip`
**before** unzipping → **Properties** → tick **Unblock** at the bottom →
**OK**, then unzip and copy again. If it still won't load, check your
antivirus settings and allow the plugin folder.

**The plugin window opens but stays completely blank.** Your system is
missing the Microsoft Edge WebView2 Runtime, which Konvex's interface runs
on. Most up-to-date Windows 10/11 machines already have it. If not, install
it free from Microsoft here, then reopen the plugin:
https://go.microsoft.com/fwlink/p/?LinkId=2124703

## Still stuck?

Contact Skeptik Audio and we'll help you get it running, or open an issue at
https://github.com/SkeptikAudio/Konvex/issues.

## License

Konvex is free and open source software under the GNU Affero General Public
License v3.0 (see `LICENSE`), provided without warranty. Third-party licences
are in `THIRD_PARTY_NOTICES.txt`.
