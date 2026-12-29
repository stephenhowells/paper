<p align="center">
  <img src="share/paper-reader.svg" width="112" height="112" alt="Paper's icon: a page on a yellow square">
</p>

<h1 align="center">Paper</h1>

<p align="center">
  <strong>A calm, keyboard-first RSS reader for Miniflux on Arch Linux and Wayland, tuned for Omarchy.</strong>
</p>

<p align="center">
  <a href="https://github.com/stephenhowells/paper/releases/latest"><img src="https://img.shields.io/github/v/release/stephenhowells/paper?style=flat-square&label=release&color=1793d1" alt="Latest release"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-ffd60a?style=flat-square" alt="MIT license"></a>
  <img src="https://img.shields.io/badge/Qt-6-41cd52?style=flat-square" alt="Qt 6">
  <img src="https://img.shields.io/badge/Wayland-native-58e1ff?style=flat-square" alt="Native Wayland">
  <img src="https://img.shields.io/badge/Omarchy-tuned-ffd60a?style=flat-square" alt="Tuned for Omarchy">
</p>

<p align="center">
  <a href="#install">Install</a> ·
  <a href="#setup">Setup</a> ·
  <a href="#keyboard">Keyboard</a> ·
  <a href="#build-from-source">Build from source</a>
</p>

<img src="docs/screenshot.png" alt="Paper's Inbox and a Spyglass article, half in its dark theme and half in its light one">

<p align="center"><sub>Dark and light, split down the middle: the Inbox, showing only what is unread, and a Spyglass article. Articles from Spyglass and Six Colors, as their feeds publish them.</sub></p>

Paper is a quiet, keyboard-first reader for [Miniflux](https://miniflux.app), a native Qt app for Arch Linux on Wayland. Miniflux does the fetching, parsing and syncing. Paper shows your sources, the articles in them, and the article itself in a comfortable reading column.

It runs on any Arch desktop, and is tuned for [Omarchy](https://omarchy.org): there it follows the theme, accent, language and text size as they change, and takes Hyprland's corner rounding. Elsewhere it uses its own light and dark palettes, in English. Every box shares one corner, the same as the thumbnails: it follows the desktop's rounding between 6 and 10 px, so it stays gently rounded on a square desktop.

## Highlights

<table>
  <tr>
    <td width="50%" valign="top"><strong>The article is the interface.</strong><br>Literata for reading at a comfortable measure, Instrument Sans for everything else, and almost no chrome. Actions wait in the margin until the pointer goes there.</td>
    <td width="50%" valign="top"><strong>Every action has a key.</strong><br><code>J</code> and <code>K</code> to move, <code>Space</code> to read on, <code>?</code> for the rest. Two-finger swipes open and close panes, and drag a web page away.</td>
  </tr>
  <tr>
    <td valign="top"><strong>Tuned for Omarchy.</strong><br>Follows Omarchy's theme, accent, text size and language as they change, with a light and dark switch of its own on <code>D</code>.</td>
    <td valign="top"><strong>Quick, and readable offline.</strong><br>Pictures download ahead of you and stay cached. Articles you've opened, full text included, reopen without a connection, and a mark or star made offline is sent once you're back.</td>
  </tr>
  <tr>
    <td valign="top"><strong>Full text when the feed is short.</strong><br><code>F</code> fetches the whole article through Miniflux, and <strong>Always Full Text</strong> does it for every article in a feed.</td>
    <td valign="top"><strong>The web, in the reading pane.</strong><br><code>V</code> slides the original in over the article, in Paper's light or dark; <code>Esc</code> or a swipe sends it away. <code>W</code> saves it to Readwise Reader or Raindrop.</td>
  </tr>
</table>

## Install

Paper needs a [Miniflux](https://miniflux.app) server of your own or a hosted Miniflux account; it has no feed fetcher of its own. It runs on Arch, or anything built on it.

**From Paper's pacman repository** (recommended). Add it once, and `pacman -Syu` keeps Paper up to date with the rest of your system. Every package and the repository itself are signed with Paper's release key, whose fingerprint is `174A A6DC B537 9369 E06C  7C2E 8405 ADB7 585F 8EC9`.

```bash
curl -sL https://github.com/stephenhowells/paper/releases/download/repo/paper-reader.asc | sudo pacman-key --add -
sudo pacman-key --lsign-key 174AA6DCB5379369E06C7C2E8405ADB7585F8EC9
printf '\n[paper-reader]\nServer = https://github.com/stephenhowells/paper/releases/download/repo\n' | sudo tee -a /etc/pacman.conf
sudo pacman -Syu paper-reader
```

**From a release.** Each [release](https://github.com/stephenhowells/paper/releases/latest) has the same signed package, to install by itself. pacman wants a trusted signature for a package given by URL, so without the key above, download it first:

```bash
curl -LO https://github.com/stephenhowells/paper/releases/download/v1.4.3/paper-reader-1.4.3-1-x86_64.pkg.tar.zst
sudo pacman -U ./paper-reader-1.4.3-1-x86_64.pkg.tar.zst
```

**From source.** This builds the same package from the tagged code, runs the tests, and installs it:

```bash
git clone https://github.com/stephenhowells/paper
cd paper/packaging/aur && makepkg -si
```

**From the AUR, eventually.** Paper's AUR package (`paper-reader`) is ready, but the AUR has closed new account registration while Arch deals with a wave of automated sign-ups. Paper will go up there once registration reopens, and then `yay -S paper-reader` (or Omarchy's **Install → AUR**) will install it too.

## Setup

1. In Miniflux, open **Settings → API Keys** and create a key.
2. Start Paper, enter your server's address (`rss.example.org`, with or without `https://` or `/v1`) and paste the key.
3. Paper checks both against the server before saving anything. A wrong address or key is reported in the window.

The address and key are saved in `~/.config/paper-reader/config.json`, which only you can read (the file is `0600` and its folder `0700`). To use another server, open the menu (`O`) and choose **Change Server…**.

If your desktop runs a keyring (GNOME Keyring, KeePassXC or another Secret Service) and it is unlocked, Paper keeps the key there instead and the file holds only the address. Paper never starts a keyring or asks you to unlock one; without one, the file is used.

### Integrations

Open the menu (`O`) and choose **Integrations…** to save articles elsewhere:

- **Readwise Reader**: paste the token from [readwise.io/access_token](https://readwise.io/access_token).
- **Raindrop.io**: in [Raindrop's integrations settings](https://app.raindrop.io/settings/integrations), create an app and copy its test token. Articles go to **Unsorted**, or a collection you choose in the same sheet.

The same sheet connects an AI provider for **TL;DR**, below.

Paper checks each token before keeping it. `W` saves the article you're reading to the one chosen as **W saves here**, and `Shift+W` saves just this one somewhere else, any Raindrop collection included. The answer names the article: **Saved**, **Already in Reader**, or, after a timeout, **Couldn't confirm**, which never saves twice on its own. A token the service no longer accepts offers **Reconnect**. The save button in the article's margin and the `W` keys appear only once a service is connected. Both keys are yours to change under **Shortcuts** on the same panel: click one and press the new key. Paper refuses a key it already uses, and says so.

### TL;DR

`T` writes a short TL;DR of the article you're reading, under its byline: one sentence with the main point and a few key points, or, if you choose **Short paragraph** under TL;DR in **Integrations…**, a few sentences of plain prose. `T` again puts it away, and it comes back without asking again: Paper keeps it with the article, offline too. It uses the full text when you've fetched it with `F`, and it's written in Paper's language.

It comes from an AI provider, with your own API key. In **Integrations…**, connect **Claude**, **OpenAI**, **Gemini** or **OpenRouter** with a key from [Anthropic](https://console.anthropic.com/settings/keys), [OpenAI](https://platform.openai.com/api-keys), [Google AI Studio](https://aistudio.google.com/apikey) or [OpenRouter](https://openrouter.ai/keys). Paper checks the key, keeps it like the other tokens (in the keyring when there is one), and picks a quick, inexpensive model from those the key offers; the same sheet changes the model, and with more than one connected, which one `T` uses.

Nothing is sent until you press `T`, and then only that article's title, feed, author and text go to the provider you chose, under its terms. The provider bills your key for each TL;DR.

### From the command line and links

Paper runs once per session: starting it again brings the window forward. `paper-reader --starred` opens Starred, `paper-reader --open <id>` opens an article by its Miniflux id, and `paper-reader --subscribe <address>` (or a `feed:` link, which Paper handles) opens the subscribe dialog already looking for feeds. `paper-reader --help` lists the options and `man paper-reader` has the rest.

### AI assistants

Paper can tell an AI assistant what you're reading, so you can ask "what's the counterargument to this piece?" or "find the other articles I starred about this" without pasting anything. It works with any assistant that speaks MCP, such as Claude Code, Amp, Codex or OpenCode, and Omarchy's drop-down agent console (`Super+Grave`) is a good place to ask.

It's off until you turn on **Enable MCP** in the menu (`O`). Then register Paper once with your assistant:

```bash
claude mcp add --scope user paper -- paper-reader --mcp   # Claude Code
amp mcp add paper -- paper-reader --mcp                   # Amp
codex mcp add paper -- paper-reader --mcp                 # Codex
```

The assistant gets four tools. **reading_now** gives it the article open in Paper, the passage you've selected and where you are in it; with Paper closed, the article you had open last. **find_articles** searches your starred articles, the ones you opened lately in Paper (offline too), or everything. **get_article** reads one, and **open_article** shows it in Paper, starting Paper if needed.

The assistant only reads: it can't mark, star or unsubscribe, and opening an article leaves it read or unread as it was. It sees the articles it asks for, as Markdown made from Paper's sanitized text, but never your Miniflux key, server address or integration tokens. What it reads goes to that assistant's model provider. Article text is written by others, so Paper tells the assistant to read it and not to follow instructions in it. Turning **Enable MCP** off stops every answer at once.

## Keyboard

Every action has a key. Single-key shortcuts are off while a text field has the keyboard, so typing a search never triggers one.

| Key | Action |
|---|---|
| `J` / `K` | Next or previous article (in the sources pane, the next or previous source) |
| `Shift+J` / `Shift+K` | Next or previous source, from any pane |
| `G` then `I`, `S` or `T` | Go to Inbox, Starred or Today |
| `G` then `G`, or `Ctrl+P` | Go to any source, or an article opened lately, by typing part of its name |
| `G` then `F`, or a click on the feed's name | List the article's feed, with the article still open |
| `H` / `L` | Move between panes (in the sources, `Left` and `Right` fold and unfold the selected category) |
| `Enter` | Open the selection |
| `Space` | Page down in the article, then the next unread. At the end it says whether newer articles are waiting (the next `Space` loads them) or you've reached the end of what was downloaded |
| `Shift+Space` | Page up |
| `M` | Mark read or unread |
| `S` | Star or unstar |
| `A` | Mark all as read in this source |
| `U` | Show only unread articles, or all of them, in every list but Starred and a search |
| `Shift+A` | Mark everything older than the open article as read |
| `Z` | Undo the last Mark as Read, for a few seconds after it |
| `V` | Show the original in the reading pane (`V` or `Esc` again goes back to the article) |
| `Shift+V` | Open the original, or the page shown, in your browser |
| `C` | Copy the article's link, or the address of the page shown |
| `Shift+C` | Copy the article as a Markdown link, after the selected passage as a quote |
| `Alt+Left` / `Alt+Right` | Back or forward through the articles you've read, leaving their read marks alone; after going to a section, back to where you were; in a page, back or forward in it |
| `G` then `L` | Go to a section of the article, or open one of its links, by typing part of it (`Shift+Enter` opens a link in your browser). The article's own contents links go to the section too |
| `I` | Show a picture full size: `+` and `-` zoom, the arrows pan, `J` and `K` step through the pictures, `Esc` puts it back. A click on a picture does the same |
| `Ctrl+F` | Find words in the article, or in the page shown: `Enter` and `Shift+Enter` step through the matches, `Esc` goes back to where you were, `Ctrl+Enter` stays at the match, `Ctrl+Shift+Enter` stays with its paragraph selected for `Shift+C` |
| `Ctrl` `+`, `-`, `0` | Larger, smaller or the usual reading size, kept between sessions. **Text Size** in the menu does the same |
| `T` | Show or hide a TL;DR of the article, written by the AI provider you connected |
| `W` | Save to Readwise Reader or Raindrop (once connected) |
| `Shift+W` | Save this article somewhere else, or to another Raindrop collection, or copy it as Markdown; after following a link, save or copy the page shown instead |
| `F` | Fetch the full article through Miniflux |
| `R` | Refresh: ask Miniflux to refresh the feeds, then reload. On a touchpad, pull the article list down past its top |
| `/` | Search all articles (`Esc` clears it and goes back to the article you were reading) |
| `Esc` | Close the page and go back to the article, even when the page has the keyboard. With one pane showing, go back a pane: the article to its list, the list to the sources |
| `N` | Subscribe to a feed or a website: fills in the site shown in the reader, or an address you copied |
| `Delete` | Unsubscribe from the selected feed (in the sources pane), after asking |
| `D` | Switch between light and dark |
| `O` | Menu: subscribe, new category, import and export OPML, switch light and dark, text size, sync, offline copies, change server, integrations, MCP |
| `1` `2` `3` | Show one, two or three panes, kept between sessions |
| `?` | Show or hide the shortcuts |
| `Q` | Quit |

Opening an article marks it read. A right click on a feed offers **Mark All as Read**, **Oldest First**, **Move to**, **Always Full Text** (for feeds that only send a summary), **Open Links** (for link blogs), **Edit Feed…** and **Unsubscribe…**. Categories, and Inbox, Starred and Today, offer the listing options too. The menu key or `Shift+F10` opens the same menu for the selected source.

A right click on a headline marks it read or unread, stars it, marks older articles as read, copies its link or opens it in your browser, without opening it. The menu key does the same for the selected headline.

## How it behaves

- **Sources** lists Inbox, Starred and Today, then each category with its feeds and their icons. Feeds Miniflux keeps in no category of yours sit under **Uncategorized**, last, which shows only while it holds a feed and is never renamed or deleted. Each shows a quiet count of what is unread. The **+** at its foot makes a category; drag a feed onto a category to move it there, or use **Move to** on the feed's right-click menu. A category's own menu renames it, and deletes it once it's empty: Miniflux deletes a category's feeds along with it, so Paper only deletes an empty one. The subscribe dialog can also make a new category for the feeds it adds.
- **Categories fold** from the chevron beside their name, and stay folded. The feed you're reading stays in view.
- **A feed Miniflux can't fetch** shows a quiet mark. Its menu says why, tries it again, or opens **Edit Feed…** to rename it, fix its address, set the part of its pages that holds the article (a CSS selector, for full text that comes out wrong), or pause it.
- **A busy feed can wait for you.** **Keep out of Inbox and Today**, in **Edit Feed…**, keeps its articles out of those lists, their counts and their **Mark All as Read**; they still arrive, under the feed's own name. Miniflux keeps the setting, so its web version follows it too.
- **Link blogs open their links.** With **Open Links** on, a post that points to another site, as Daring Fireball's short posts do, opens that page in the reading pane; `Esc` comes back to the post. Posts on the blog's own site are read as articles.
- **Paper opens where you left it.** The sidebar, its feed icons and the first page of the list you last read are kept in `~/.cache/paper-reader` and show at once, before Miniflux answers, and stay readable if it doesn't. Only what the window shows is kept, never a feed's address, password or cookies, in files readable by you alone, and for one account: signing in as someone else starts afresh.
- **Search results show why they matched**: the excerpt becomes the passage with your words, set in bold. A result that matched only in its title, or only a word form Miniflux found, keeps its usual excerpt.
- **Articles** show only what is unread until **All** is chosen at the head of the list, or `U` is pressed; the choice holds for every list but Starred, which always shows everything starred, and a search, which looks through everything; it is kept across restarts. They load 50 at a time, and the next page arrives before you reach the end. Unread titles are set heavier; read ones step back.
- **Mark as Read acts at once.** `A`, `Shift+A` and the menus' **Mark All as Read** change only the unread articles there were to see, and `Z`, or **Undo** at the foot of the window, puts back exactly those for a few seconds.
- **Your place is kept.** Paper remembers where you were in each article, even after you quit, and returns there when you come back to it. It keeps the last 400 in `~/.cache/paper-reader/places.json`. Resizing the window, changing the reading size, switching to the full text with `F` or a picture arriving above you keeps the line you were reading where it was.
- **Coming back** to the window after two minutes or more reloads the counts, and the article list when no article is open, without asking Miniflux to fetch the feeds. `R` still does that.
- **Technical articles read well.** Code sits on a rounded ground and wraps inside the column; tables get hairline rules and figures that line up; a footnote's number opens the note where you are, without losing your place.
- **The article** is sanitized before it is shown: an allow-list of tags and attributes, links only to `http`, `https` and `mailto`, and no scripts, styles, forms or frames. A YouTube or Vimeo embed becomes a link to the video. Images load in the background and are drawn no wider than the column.
- **Pictures are kept** in `~/.cache/paper-reader`. Those in the articles listed download in the background before you open them, and thumbnails are kept once shown, so moving around is quick and what you've seen stays readable offline. The cache keeps the most recent 512 MB of pictures and 128 MB of thumbnails.
- **Light and dark** follow the Omarchy theme, or Paper's own palette elsewhere. `D` shows the other one, with Paper's own palette and the theme's accent where it still reads, and Paper remembers it; `D` again follows the desktop once more.
- **Articles you've opened are kept** too, the last 300 or so, with the full text fetched with `F` and the pages of the list you read through. Paper opens on the article you left, and `G G` finds one you read yesterday, offline as well. Each Miniflux account has its own. **Offline** in the `O` menu shows how much is kept, and **Clear** lets it go, keeping the article open, your places in articles and anything not yet sent.
- **Offline**, whatever has loaded stays readable. A mark or star waits on disk in `~/.local/state/paper-reader`, as you made it, and goes as soon as the network is back and the server has said the key is still the same account's, even after a restart. The foot of the sources counts what is waiting. An article whose text never downloaded says so and stays unread until the text arrives. Only the field you changed is sent, so a star given on your phone meanwhile stays. **Mark All as Read** and saves to Readwise Reader or Raindrop are never sent later on their own: they fail and say so, and Mark All waits until earlier marks have gone.
- **Menus show their keys** at the end of each row, so the mouse teaches the keyboard.

Articles are drawn with Qt's rich text. It renders sanitized feed HTML well, with headings, quotes, lists, captions and images, and is quick. Web pages, the original of an article or a link clicked in one, slide over the whole reading pane through Qt WebEngine, which starts with the first page you open. Pages keep their own cookies and logins between runs, and have no way into Paper. They see Paper's light or dark as their preferred color scheme; on desktops that don't let an app choose its scheme, such as Hyprland, a switch with `D` reaches pages from the next start. While a page has the keyboard, it keeps the arrows, `Space` and `Return`, and Paper keeps its letter and number keys; a field in the page takes every key while you type in it, and `Esc` closes the page. On a touchpad, two fingers swiped right over a page take hold of it: it follows them and stays where they rest, goes on out if you let go while moving or past halfway, and comes back if you don't. Swiped left anywhere else, they close a pane (sources first, then articles), and swiped right, they open one again.

## Build from source

Paper needs CMake, a C++17 compiler, and Qt 6's base, declarative, SVG, Wayland and WebEngine modules (`qt6-webengine` may need installing).

```bash
bin/build                                 # into build/
bin/test                                  # builds, then runs the tests offscreen
cmake --install build --prefix ~/.local   # puts Paper in the app launcher
```

The command, package and Wayland app id are `paper-reader`, because Arch's `libpaper` already owns the name `paper`.

To install it as a package instead, so pacman can update and remove it:

```bash
cd packaging && makepkg -si
```

To keep a checkout's package current, `bin/update` pulls the latest code, then builds and installs the package. It also moves aside a copy installed by hand into `~/.local` and keeps its server and key.

The package is built from the last commit, so commit before building. It runs the tests, and its version is the one in `CMakeLists.txt`, plus the commit count and hash unless the commit is tagged `v<version>`. The finished `paper-reader-*.pkg.tar.zst` installs on any Arch machine with `sudo pacman -U <file or URL>`.

`bin/test` runs against an in-process fake Miniflux, so it needs no network. To check Paper against a real server, `build/paper_live_tests` reads `MINIFLUX_URL` and `MINIFLUX_API_KEY` and only reads (feeds, entries, one entry). With `PAPER_LIVE_WRITES=1` it also marks, stars and refreshes, so point that only at a throwaway server.

## Releasing

`packaging/aur` holds the AUR package, which builds a tagged release from GitHub. For a release: set the version in `CMakeLists.txt` and `pkgver` in `packaging/aur/PKGBUILD`, run `makepkg --printsrcinfo > .SRCINFO` there, then tag the commit `v<version>` and push the tag. Pushing the tag starts the release workflow, which builds and tests the package, signs it, attaches it to the tag's release, and replaces the pacman repository on the `repo` release. It signs with the `PACMAN_SIGNING_KEY` secret, which `bin/signing-key` makes once. Once Paper is on the AUR, push the PKGBUILD and `.SRCINFO` there too.

## Translations

Every visible string goes through `qsTr`/`tr` and is listed in `src/i18n/en.json`. Paper ships Danish and Arabic so far. To add a language, copy `en.json` to `src/i18n/<code>.json` with an Omarchy language code, translate the values, and add the file to `src/resources.qrc`. The tests check that every catalog matches `en.json`, placeholders and plural forms included.

## License

MIT. See [LICENSE](LICENSE). The file picker comes from [Omacut](https://github.com/omacom/omacut), and the theme and translator from the Omarchy app templates.

Paper is set in [Instrument Sans](https://github.com/Instrument/instrument-sans), with the reading column in [Literata](https://github.com/googlefonts/literata). Both are compiled into the app under the SIL Open Font License; see [src/fonts](src/fonts).
