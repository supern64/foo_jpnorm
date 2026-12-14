# foo_jpnorm

## Disclaimer

This is AI slop of the very highest degree. I have not read, nor do I understand what half of this code is doing. *EVERY* line of code is AI-generated, and the only reason I made this was because I don't see any other component that does this, and I wanted it for myself. I am intentionally leaving the license up in the air. Please feel free to make an alternative that is more stable, more usable, better-maintained, and I will gladly switch to it.  
If you are still willing to use this, please keep in mind that I am not responsible for any data loss, or anything else that may happen to your fb2k instance after this. No support should be expected. You have been warned.

## Information

foobar2000 2.x (x64 only) component: an Album List style panel whose filter matches Japanese text across
hiragana, katakana, romaji and kanji readings. See [PLAN.md](PLAN.md) for the design.

## Using it

- **Install:** open `foo_jpnorm.fb2k-component` in foobar2000 2.x (64-bit).
- **Add the panel:** in Layout Editing Mode, add **Album List (JP)** to your layout. Or open it
  in its own window from **Library > Album List (JP)**.
- **Filter:** type kana, romaji or kanji in the box under the tree. `tokyo`, `とうきょう`,
  `トーキョー` and `東京` all find 東京. Digits in tags also match their reading: `さんまいめ`
  or `sanmaime` finds 3枚目の地図. Text with foobar2000 query operators in upper case
  (`%genre% IS anime`), or starting with `=`, is passed to foobar2000's own search.
  The ✕ at the right of the box, or Escape, clears it.
- **Selecting:** Ctrl+click adds or removes a node, Shift+click and Shift+arrow keys select a
  range. Enter, the right-click menu and dragging act on all selected nodes.
- **Views:** the defaults are Album List's own patterns. *by folder structure* starts at the
  folders inside your Media Library folder; view patterns can use `%relative_path%` (the
  path below the library folder) for that.
- **Keys:**
  - **Enter** replaces the current playlist with the selected nodes and starts playing them.
  - **Shift+Enter** adds the selected nodes to the current playlist.
  - Enter, double-click and middle-click can be changed in Preferences.
- **Fix a reading:** right-click tracks and choose **Edit Japanese readings...**.
  - The *Fields* tab sets a reading for one track's title, artist or album.
    Pick a field (e.g. only *Album artist*) in **Field**, and type in **Find** to narrow the list;
    Find matches like the panel filter (kana, romaji or kanji).
  - The *Phrases* tab sets a reading for a word everywhere (星街 → ほしまち).
- **Settings:** Preferences > Media Library > **Album List (JP)** has the views, the
  double-click, middle-click and Enter actions, and whether hovering a node shows its reading.
  Its child page **Matching and readings** has the indexed fields, the matching rules,
  import/export of readings, and index maintenance.
- **Data location:** readings and the reading cache are stored in
  `<profile>\jpnorm\readings.db`.

## Building

Requirements: Visual Studio 2022 or 2026 with the C++ desktop workload, the **v143** build tools,
and **C++ ATL for v143 build tools (x86 & x64)**. v143 matches the VC runtime foobar2000 ships.

```powershell
.\tools\package.ps1
```

This builds `foo_jpnorm.sln` (x64 Release), compiles the IPADIC dictionary to UTF-8 if needed
(`tools\build-dict.ps1`, output in `_build\dict\ipadic`), and writes
`_dist\foo_jpnorm.fb2k-component` (about 14 MB, most of it the dictionary).
Use `-Configuration Debug` for a debug package with the .pdb, or `-NoBuild` to only repack.

Tests for the normalizer, MeCab reader and reading cache (no foobar2000 needed):

```powershell
.\tools\test.ps1
```

Optional: `-Filter golden` runs only matching test cases, `-Configuration Release`.

The toolset is forced for every project, including the unmodified SDK projects, by
`Directory.Build.props` + `toolset.props`. It defaults to `v143`; override with
`msbuild foo_jpnorm.sln /p:JpnormToolset=v145` (not recommended: newer than foobar2000's runtime).

## Layout

| Path | What |
|---|---|
| `src/` | component source and `foo_jpnorm.vcxproj` |
| `src/normalize/` | text normalizer static library (fold, kana→romaji, loose keys, matching); no fb2k dependency |
| `src/reader/` | `MecabReader`: words + kanji readings from MeCab |
| `src/store/` | `ReadingStore` (SQLite, `<profile>\jpnorm\readings.db`), `CachedReader`, `Overrides` + `OverridingReader` |
| `src/index/` | `LibraryIndex`: background index of the Media Library |
| `src/ui/` | the panel, the reading editor, the Preferences pages (`foo_jpnorm.rc`) |
| `src/config.*` | global settings |
| `src/engine.cpp` | opens the bundled dictionary and the cache inside foobar2000 |
| `tests/` | console test runner for normalize, reader and store |
| `jpnorm.props` | build settings shared by our projects |
| `sdk/` | foobar2000 SDK 2026-12-03, vendored unmodified |
| `third_party/wtl/` | WTL 10 headers (the SDK needs them on the include path) |
| `third_party/mecab/` | MeCab 0.996 source (unmodified) + project, `msvc_compat.h` / `win_shims.cpp` for MSVC gaps |
| `third_party/mecab-ipadic/` | IPADIC 2.7.0 dictionary sources (EUC-JP) |
| `third_party/sqlite/` | SQLite 3.55.0 amalgamation |
| `licenses/` | third-party license texts, shipped in the package |
| `tools/` | `package.ps1` (build + pack), `test.ps1`, `build-dict.ps1`, `mecab-dict-index` project |
