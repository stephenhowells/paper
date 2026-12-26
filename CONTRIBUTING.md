# Contributing to Paper

Thank you for helping. Paper stays small on purpose: the article is the interface, there is almost no chrome, and every action has a key. A change that adds a button, a badge or a setting needs a strong reason. A change that makes reading calmer rarely does.

## Reporting a bug

Open an issue at <https://github.com/stephenhowells/paper/issues> with:

- What you did, what you expected, and what happened instead.
- `paper-reader --version`, your desktop (Omarchy, or which compositor), and your Miniflux version.
- A screenshot if the problem is something you see. Leave out your feeds' names and articles if they are private.

Never paste your Miniflux API key, a Readwise or Raindrop token, or your `~/.config/paper-reader/config.json`.

## Building and testing

You need Arch Linux (or a distribution built on it) with `base-devel cmake qt6-base qt6-declarative qt6-svg qt6-wayland qt6-webengine qt6-tools`.

```sh
bin/build
dbus-run-session -- bin/test
```

The tests run offscreen against a fake Miniflux, so they never touch a real server. Window tests load the real `Main.qml` and fail on any QML warning. Run `qmllint` on each QML file you change. CI builds every change twice: on Arch as it is today, and on Arch as it was when the last release was built.

## Translating

Paper follows the language chosen in Omarchy under Setup > Region > Language. Each language is one flat JSON file in `src/i18n/`, named by Omarchy's language code (`da.json`, `pt-BR.json`). Each key is the English text exactly as it appears in the code, and each value is your translation:

```json
{
  "Mark All as Read": "Markér alle som læst",
  "Opened · %1": "Åbnet · %1"
}
```

- Keep every placeholder (`%1`, `%2`, `%n`). Their order may change to suit your language.
- A counted string has an object of CLDR plural forms instead of a single string: `{"one": "%n artikel", "other": "%n artikler"}`.
- Leave shortcut names such as `Shift+W` and product names such as Readwise Reader as they are.
- Start from `en.json`, which lists every string, and add your file to `src/resources.qrc` beside the others.

The test `englishCatalogListsEveryString` fails when a string in the code is missing from `en.json`, and other tests check that every catalog has the same placeholders as English. Run `bin/test` before opening a pull request. Check your language in the window too: right-to-left languages mirror the whole layout, and longer words must still fit their buttons.

## Pull requests

Keep each pull request to one change, with a commit message that says what the reader now gets. Add a test only when it checks something a user relies on, through Paper's own interface, that a plausible later change could break.
