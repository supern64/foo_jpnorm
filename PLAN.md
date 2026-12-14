# foo_jpnorm — Plan

A foobar2000 component: a Default UI panel that works like the built-in **Album List**, except
its **Filter** box matches Japanese text across hiragana, katakana, romaji, and kanji readings.
For example, `yoru ni kakeru`, `よるにかける`, `ヨルニカケル`, and `夜に駆ける` all find
「夜に駆ける」.

Component name `foo_jpnorm` and panel name "Album List (JP)" are working titles.

## Decisions so far

| Topic | Decision |
|---|---|
| Entry point | Own DUI panel that copies the built-in Album List: View pattern tree plus a Filter box |
| Kanji | Bundled morphological analyzer and dictionary (MeCab + IPADIC, UTF-8 build) |
| Reading storage | Outside the audio files, in the profile folder; tags are never written |
| Overrides | Two kinds, both edited from a context-menu dialog. **Phrase** overrides apply everywhere: 星街 is always read ほしまち. **Field** overrides apply to one track's one field: this song's title 黄金魂 is read おうごんソウル. A field override wins over a phrase override, which wins over MeCab |
| Matching | **Loose**: romaji systems, long vowels, width, case, spaces and punctuation are all collapsed |
| Dictionary delivery | Ships inside the `.fb2k-component` |
| Targets | foobar2000 2.x, **x64 only**, Default UI only (no Columns UI) |

## Architecture

```
 library_manager ──► LibraryIndex ◄── ReadingStore (SQLite, profile folder)
   (callbacks)          │   ▲            ├─ string → reading cache
                        │   │            ├─ phrase overrides (星街 → ほしまち)
                        │   │            └─ field overrides (one track's title)
                        │   └── Reader (MeCab + IPADIC) ── Normalizer
                        ▼
                     Matcher ◄── filter text (also run through Normalizer)
                        │
                        ▼
              AlbumListPanel (DUI element): view tree, actions, context menu
```

### 1. Normalizer (pure C++ with no fb2k dependency, so it can be unit-tested)

Each indexed string becomes a set of **keys**. A query goes through the same pipeline, so both
sides end up in the same canonical form.

1. **Unicode fold**: Win32 `NormalizeString(NormalizationKC)` turns halfwidth `ｶﾞ` into `ガ`
   and fullwidth `ＡＢＣ` into `ABC`. Then lowercase the text.
2. **Katakana → hiragana**: shift U+30A1–U+30F6 down by 0x60 and map `ヴ`→`ゔ`. Keep `ー`.
3. **Reading** (only for runs that contain kanji or kana): MeCab turns each token into two
   things, the *reading* (読み, feature 7) and the *pronunciation* (発音, feature 8). The
   pronunciation is what makes `は`→`wa`, `へ`→`e`, and `東京`→`トーキョー` work. Unknown
   tokens fall back to their surface text.
4. **Kana → loose romaji**: a deterministic table that writes Kunrei-style canonical forms
   (`shi`→`si`, `chi`→`ti`, `tsu`→`tu`, `fu`→`hu`, `ji/di`→`zi`, `du`→`zu`, `sha`→`sya`, …).
   `っ` doubles the next consonant. `ん` becomes `n`.
5. **Loose collapse**, applied to every romaji key, including what the user types:
   - Hepburn, Kunrei, Nihon-shiki and wāpuro spellings all map to the same canonical form, longest rule first (`tch`→`tty`, `sh`→`sy`, `ch`→`ty`, `j`→`zy`, `ts`→`t`, `f`→`h`, `m`+`b/m/p`→`n`, `n'`→`n`)
   - Runs of `n` collapse to one `n`, so `konnichiwa`, `konichiwa` and `konnnichiha` match
   - Long vowels: `ō ô ū â ê î` lose their accent, `ー` is dropped, and `ou oo uu aa ii ee` plus `oh` before a consonant or at the end collapse to one vowel
   - `v`→`b`, so ヴァイオリン matches バイオリン, `wo`→`o`, and `ha/wa` are handled by the pronunciation key
   - Spaces, punctuation and symbols (`・〜☆!?()` …) are stripped; letters and digits are kept
6. Every rule is a toggle in Preferences, and the loose set is on by default.

The keys stored for each field value are:
- `raw`: the folded original text after steps 1–2, so `夜に` and `Racing` still match literally
- `rd`: the romaji key built from the reading
- `pr`: the romaji key built from the pronunciation, stored only when it differs from `rd`

Each romaji key exists in two forms (implemented in milestone 2). The *segment* form
canonicalizes each word or token separately, so `uta` still finds "kono uta" after `ou`
collapses. The *whole* form canonicalizes the joined string, so `konouta` finds it too. A query
word matches if it is a substring of either form. Without MeCab, a run of kana is one segment.
So `uta` does not find "このうた" until milestone 3 supplies token boundaries.

### 2. Reader (MeCab wrapper)

*Done in milestone 3.*

- MeCab 0.996 (taku910/mecab @ 61b90ba) is built from unmodified source as a static library.
  `msvc_compat.h` and `win_shims.cpp` patch three MSVC build gaps upstream has. One shared
  `Model` and `Tagger` are used, with a new `Lattice` per call, so it is thread-safe.
- IPADIC 2.7.0 is compiled to UTF-8 by `tools\build-dict.ps1`. `sys.dic` is 49 MB and the
  whole package is 13.7 MB. It ships in `dict\` beside the DLL, found via
  `core_api::get_my_full_path()`, and is opened with an explicit `mecabrc`, so environment
  variables and the registry are never consulted.
- **Non-ASCII paths:** resolved. Built with `_UNICODE`, this MeCab version opens files through
  UTF-8 → UTF-16. This is tested both by a unit test and by running foobar2000 from a
  Japanese-named folder.
- **Crash risk:** MeCab calls `exit()` on some fatal errors, but only while compiling a
  dictionary or reading a corrupt one. Loading and parsing return errors instead.
- Plain romaji or ASCII text skips MeCab entirely.
- A っ at the end of one MeCab word carries into the next word (まっ|ちゃ → matcha).

### 3. ReadingStore (SQLite amalgamation, `<profile>/jpnorm/readings.db`)

- `reading_cache(text PRIMARY KEY, morphemes)` *(done in milestone 3)* stores MeCab's output
  (words with reading and pronunciation) for each unique string. Many tracks share the same
  album and artist, so this cache does most of the work. A `meta` row holds the dictionary and
  format id; when it changes, the cache is cleared.
- `phrase_overrides(phrase PRIMARY KEY, reading)` holds readings that apply wherever the phrase
  appears, in any indexed field of any track (星街 → ほしまち). Phrases are matched on
  width-folded text, longest match first. Applied by an `OverridingReader` that sits in front of
  the cached MeCab reader:
  - the text is split around the phrases
  - each phrase becomes one word with the user's reading
  - only the parts in between go to MeCab

  Because of that split, the MeCab cache never holds phrase readings and stays valid when phrases change. Editing a phrase re-indexes only the tracks whose fields contain it.
- `field_overrides(path, subsong, field, text, reading, PRIMARY KEY(path, subsong, field, text))`
  holds a reading for one field value of one track (the song 黄金魂 → おうごんソウル). It
  replaces the whole field's reading and skips both phrases and MeCab. The original `text` is
  part of the key for two reasons:
  - multi-value fields like several artists each get their own override
  - if the tag is edited later, the stale override stops applying instead of attaching to new text
- Readings may be kana, mixed kana and Latin (おうごんソウル), or romaji. They go through the same
  normalizer as everything else. An override replaces the automatic reading; the literal text
  still matches as typed.
- Field overrides follow moved or renamed files through
  `file_operation_callback::on_files_moved_sorted`.
- Preferences can export and import both kinds as TSV.

### 4. LibraryIndex and Matcher

*Done in milestone 4.* Differences from the sketch below:
- Fields are read as meta values (`title`, `artist`, `album artist`, `album`), with every value of
  a multi-value field indexed. Titleformat expressions come with the Preferences page.
- The core is `KeyIndex` in `src/normalize` (testable without foobar2000). It tests each query word
  once per *unique* field value, then combines per track.
- Benchmark (`tools\test.ps1 -Filter bench -Configuration Release`), 50k synthetic tracks of
  IPADIC words, about 59k unique values:
  - building the index takes 1.3 s with MeCab and an empty cache
  - each search takes 4–15 ms
- Cache writes are committed in chunks of 256 tracks, so a search typed during indexing waits
  for one chunk at most.

- After the library has finished initializing, a background thread runs over
  `library_manager::get_all_items()`. For each track it evaluates the indexed fields, which are
  configurable titleformat expressions. The defaults are `%title%`, `%artist%`,
  `%album artist%` and `%album%`, and multi-value fields are split. Each value is then
  normalized into keys.
- Keys are interned, so duplicate strings are stored once. Each entry holds a
  `metadb_handle_ptr` and the IDs of its keys.
- A `library_callback` handles added, removed and modified tracks incrementally.
- **Matching:** the query is split on whitespace. Every token must be a substring of at least
  one key of the track (AND). The query is normalized the same way: romaji goes straight to
  step 5, and kana or kanji go through MeCab.
  A linear `memmem` scan over about 50k tracks takes a few milliseconds, so no inverted index
  is needed at first.
- **Query-syntax fallback:** if the filter contains fb2k query operators (`HAS`, `IS`, `AND`,
  `OR`, `NOT`, `MISSING`, …) or starts with `=`, it is handed to
  `search_filter_manager_v2` instead. This keeps power users' Album List habits working.

### 5. AlbumListPanel (DUI element, a copy of Album List)

*Done in milestone 5.* Notes on what was built:
- The grouping lives in `TreeModel` (`src/normalize/tree_model.*`, unit-tested). Every path is
  sorted once, so each tree node is a contiguous run and its children are found only on expand.
  The pattern output is split on `|` as Album List does, so `$replace(%path%,\,|)` gives the folder view.
  `%<field>%` becomes `$meta(field,i)`, giving one path per value.
- The panel is also registered as a `library_viewer`. That gives it "Library > Album List (JP)"
  and an entry in Preferences > Media Library, and activating it opens the panel in its own window.
- Default actions (configurable in milestone 7):
  - double-click and Enter send the node to "Library Selection" and play it
  - middle-click adds it to the current playlist
- The context menu has those actions, the standard track menu, and "Panel options" (show filter,
  show view selector, "All Music" node, item counts), which are stored per panel.
- After a library change, expanded nodes and the selection are restored by their label path.
- Verified in foobar2000 2.25.9 with a 15-track test library: filter results, query syntax, the
  actions, the context menu and incremental updates. The hover tooltip is untested.

Use `foo_sample`'s DUI element (`ui_element_impl_withpopup`) as the template, with WTL and
libPPUI.

- **Bottom bar** (as in Album List): a View selector (combo) and a Filter edit box, each of which can be hidden. The
  filter waits about 150 ms after typing before it runs, and Esc clears it.
- **Tree:** a Win32 TreeView whose child nodes are created lazily on `TVN_ITEMEXPANDING`, so
  libraries with 100k+ tracks stay fast. An optional root node shows "All Music (N)", and item
  counts are optional too.
- **Views:** named titleformat patterns separated by `|`, edited in Preferences, with the same
  defaults as Album List ("by artist/album", "by album", "by genre", "by year", "by folder"…).
  `%<field>%` is expanded per value, like Album List does. Sort order uses natural sort on each
  level's string.
- **When the filter is active:** only matching tracks are in the tree. Results are not expanded
  automatically unless Preferences sets an auto-expand limit (default 0 = off).
- **Actions**, the same as Album List and configurable:
  - double-click, middle-click and Enter each do one of: send to the "Library Selection" playlist, add to the active playlist, or send and play
  - optionally, auto-send to the playlist when the selection changes
- **Integration:**
  - `ui_selection_holder`, so Properties and other panels follow the selection
  - the standard track context menu via `contextmenu_manager`
  - dragging items out to playlists (`create_dataobject_ex`)
  - type-ahead find
- **Look:** DUI fonts and colors from `query_font_ex` and `query_std_color`. Dark mode comes from
  `fb2k::CCoreDarkModeHooks`.
- **Hover tooltip:** shows the reading and romaji key the index uses for the node, which helps
  spot wrong readings.

### 6. Reading editor (override UI)

*Done in milestone 6.* Notes on what was built:
- **Storage:** `Overrides` (`src/store/overrides.*`) keeps both kinds in memory and writes each
  change through to `phrase_overrides` / `field_overrides` in readings.db. A dictionary change
  clears only the reading cache, never the overrides.
- **Phrases:** `OverridingReader` sits in front of the cached MeCab reader as designed. Phrase
  morphemes carry `Morpheme::overridden`, so their reading is used even on Latin text
  (BUMP → バンプ). `Reader::overrides()` lets the normalizer send non-Japanese text to the reader
  when a phrase applies. Editing a phrase re-keys only the unique field values that contain it
  (`KeyIndex::rekey`).
- **Field overrides:** a value with an override is indexed as `text<US>reading` (US = 0x1F). The raw key
  comes from the text and the romaji keys from the reading, and identical pairs are still
  interned once.
- **Editor:** a modeless dialog with Fields and Phrases tabs that saves and re-indexes on every
  change, with no OK/Cancel. Identical field values of the selected tracks are merged into one row.
  Set and Reset apply to every selected row. A "Romaji" column shows Hepburn for each reading.
- **Dark mode:** foobar2000's dark-mode hooks replace list views with their own list control,
  which does not answer list-view messages. The editor therefore leaves its two list views out of
  the hooks and themes them itself (`DarkMode_Explorer`, plus header custom draw).
- **Move tracking:** `file_operation_callback::on_files_moved_sorted` moves field overrides and
  re-indexes the moved files.
- **TSV:** Import and Export are buttons in the editor; the format is described in overrides.h.
  Export writes a UTF-8 BOM so spreadsheets read it correctly.
- **Verified in foobar2000 2.25.9:**
  - phrases 星街 → ほしまち and 米津 → yonezu (`hoshimachi` and `yonezu` now match)
  - field override 黄金魂 → おうごんソウル on one track's title (`ougonsouru`)
  - Reset
  - overrides kept across a restart
  - clean exit with the editor open

  Not exercised in foobar2000 (covered by unit tests only): TSV import/export through the file
  dialogs, and moving files.

Original plan:

- Context menu item **"Edit Japanese readings…"** (`contextmenu_item_simple`), available in our
  panel and on any playlist.
- **Field tab:** one row for each indexed field value of each selected track. Columns:
  - original text
  - current reading (hiragana), with its source (MeCab, phrase or field override)
  - editable override
  - live romaji-key preview

  Each row has a "Reset" button, and there is a bulk "Apply same override to all selected".
- **Phrase tab:** the global phrase list (phrase, reading, number of tracks affected), with
  add, edit and remove. To add a phrase from a selected track, select part of a field's text
  (e.g. 星街 in 星街すいせい) and choose "Always read this as…".
- Saving writes to the store and re-indexes the affected tracks right away.

### 7. Preferences page

*Done in milestone 7.* Two pages under Media Library:
- **Album List (JP):**
  - the views list (name and pattern, with new, remove, move and restore defaults)
  - double-click, middle-click and Enter actions (send and play, send, add to current playlist, expand/collapse or nothing)
  - the name of the playlist the Send actions use
  - the auto-expand limit
  - "send to the playlist when a node is selected", which only reacts to mouse and keyboard selections, not to tree rebuilds
- **Matching and readings** (child page):
  - the indexed meta fields
  - the six matching rules
  - status of the dictionary, the reading database, the overrides and the index
  - Edit phrases, Import, Export, Rebuild index and Clear reading cache
- **Settings storage:** global settings live in `src/config.*` (cfg vars). The matching rules are
  stored as "differs from default" bits, so rules added later start at their defaults.
- **Re-indexing:** changing the fields or rules re-indexes the whole library on Apply. The fields
  and rules travel with the Reset job, so the index and the query parser always use the same rules.
- **Per-panel settings stay per panel:** filter box, view selector, "All Music" node and counts
  are set from each panel's right-click menu.
- **Verified in foobar2000 2.25.9:**
  - both pages render in dark mode
  - unchecking "Ignore long vowels" makes `tokyo` stop matching 東京 until it is turned back on
  - adding or removing a view updates an open panel's view list
  - Clear reading cache and Edit phrases work
  - clean exit

  The action combos, playlist name, auto-expand limit and auto-send were not exercised in
  foobar2000.

Later changes (after milestone 7):
- **Multiple selection:** the tree control selects one item (the caret); Ctrl+click,
  Shift+click and Shift+arrow keys set TVIS_SELECTED on other visible items, which the tree
  draws as selected. The selection is the visible items with that state, in tree order; its
  tracks (each once) go to the selection manager, Enter, the context menu and drags. A plain
  click selects one node unless it starts a drag of a selected node. Collapsing a node drops
  its hidden descendants from the selection.
- **Default views = Album List's patterns** (by album, by artist, by artist/album, by genre,
  by year). Stored views still equal to an earlier default are moved to the new pattern; edited
  views are left alone.
- **%relative_path%** (titleformat hook in the panel): the path below the Media Library folder,
  from `library_manager::get_relative_path`. "by folder structure" is
  `$replace(%relative_path%,\,|)`, so its first level is the folders inside the library folder.
- **Enter / Shift+Enter:** Enter defaults to "Replace current playlist and play", a new action
  (plain "Replace current playlist" is also offered). Shift+Enter always adds to the current
  playlist. The tree and the filter answer WM_GETDLGCODE with DLGC_WANTMESSAGE for Enter and
  Escape: foobar2000's message loop runs dialog navigation over the main window, which otherwise
  swallows Enter before the tree sees it. The Enter setting moved to a new config key, so earlier
  saved values don't override the new default.
- **"All Music":**
  - its count is the number of first-level nodes (albums, artists, folders, depending on the view)
  - it has no expand button and cannot be collapsed
- **Digits in field values** get an extra key with their Sino-Japanese reading (`numbers.*`):
  3枚目 is found by さんまいめ. Queries are not expanded, so `4` does not find every `yon`.
  Counter sound changes (さんぼん, いっぽん) are not produced.
- **Tooltip on a track node:** shows the reading of the title only, not the whole label with its
  track number. A field override on the title is shown.
- **Clear button:** a ✕ inside the right end of the filter box (a `ClearButton` child of the
  edit, which gets WS_CLIPCHILDREN and a right margin), shown only while the box has text.
  Clicking it clears the filter like Escape and leaves the caret in the box.
- **Reading tooltip** can be turned off: Preferences > Album List (JP) > "Show readings in
  tooltips" (on by default).
- **'|' in tag values** (an album named "||:Caesura of Despair") no longer splits tree levels.
  Before compiling a view pattern, each unquoted '|' is replaced by U+E000
  (`TreeModel::mark_levels`), and the output is split on that mark only. A literal '|' in a
  pattern is written quoted: `'|'`.
- **Reading editor, Fields tab:** a *Field* combo (All fields, or one field with its row count;
  the choice is remembered) and a *Find* box that uses the panel's matching on the text and any
  track reading. Rows are mapped to the full row list through `shown_`.

Original plan:

- Views list editor and indexed-fields list
- Matching-rule toggles
- Panel options (actions, counts, root node, auto-expand threshold)
- Dictionary info and version
- "Rebuild index" and "Clear reading cache" buttons
- Export and import of phrase and field overrides

## Repository layout

```
sdk/                    foobar2000 SDK 2026-12-03 (vendored, unmodified)
third_party/wtl/        WTL 10 headers
third_party/mecab/      MeCab source (unmodified) + static-lib .vcxproj + MSVC shims
third_party/mecab-ipadic/  IPADIC 2.7.0 sources (EUC-JP)
third_party/sqlite/     SQLite 3.55.0 amalgamation
src/
  main.cpp, engine.cpp  component declaration; shared reader (MeCab + cache) setup
  normalize/            fold, kana_romaji, romaji_canon, normalizer, Reader interface
  reader/               MecabReader
  store/                ReadingStore (SQLite), CachedReader, Overrides + OverridingReader
  index/                LibraryIndex (+ move tracking for field overrides)
  config.*              global settings (fields, rules, actions)
  ui/                   albumlist_panel, views, reading_editor, prefs_page (+ foo_jpnorm.rc)
tests/                  console test runner (normalize, reader, store; no fb2k)
tools/                  build-dict.ps1, test.ps1, package.ps1, mecab-dict-index project
_build/dict/ipadic/     compiled dictionary (generated; shipped as dict\)
foo_jpnorm.sln
```

## Milestones

1. **Scaffold:** set up the VS2022 solution referencing the SDK projects (pfc, SDK,
   component_client, shared x64, libPPUI). An empty component should load in a portable
   fb2k 2.x x64. The packaging script produces an installable `.fb2k-component`, and the
   archive layout for x64-only components is verified.
2. **Normalizer + tests (no MeCab yet):** width, case, kana, romaji, and loose rules, checked
   against a golden table (below).
3. **MeCab + IPADIC:** static build, UTF-8 dictionary, fix for wide paths, Reader, and the
   SQLite reading cache. Extend the golden table with kanji cases.
4. **LibraryIndex + Matcher:** background build, incremental updates, and query-syntax
   fallback. Benchmark on a library of about 50k tracks, with a target under 100 ms from
   keystroke to result.
5. **Album List panel:** views, lazy tree, filter, actions, context menu, selection holder,
   drag-out, dark mode, and tooltips.
6. **Reading editor + overrides:** phrase and field override tables, `OverridingReader`,
   the editor dialog with its two tabs, move tracking, and TSV export/import.
7. **Preferences, polish, packaging:** license notices for MeCab (BSD) and IPADIC, a README, and
   a release build.

## Golden test table (excerpt)

Each row's inputs must all produce the same key and match each other:

| Inputs | Exercises |
|---|---|
| 東京 · とうきょう · トーキョー · ﾄｳｷｮｳ · tokyo · toukyou · Tōkyō · TOKYO · tohkyoh | long vowels, width, macrons |
| 新聞 · しんぶん · shimbun · shinbun · sinbun | m/n before b, Kunrei |
| こんにちは · konnichiwa · konichiwa (and `konnichiha` finds こんにちは) | は as wa, n runs |
| ヴァイオリン · バイオリン · vaiorin · baiorin | v/b |
| 抹茶 · まっちゃ · matcha · maccha · mattya | sokuon + ch |
| 夜に駆ける · よるにかける · yoru ni kakeru · yorunikakeru | kanji reading, spaces |
| ちぢみ · chijimi · tidimi / つづき · tsuzuki · tuduki | ぢ/づ |

The table also has **negative** cases (`hana` ≠ `wana`, `kita` ≠ `kitta` unless loose sokuon is
added later) to catch over-collapsing.

## Open points (defaults chosen; easy to change)

- **Field-override identity:** path + subsong + field + original text, with files followed
  across fb2k-driven moves. The alternative is a tag hash (artist/album/title), which survives
  external moves but breaks when tags are edited.
- **Field override replaces the automatic reading.** Once 黄金魂 is set to おうごんソウル,
  `ougonkon` no longer finds that song; the kanji still match as typed. The alternative is to
  keep the MeCab reading as an extra key, so both spellings match.
- **Phrase splitting changes MeCab's context.** The text between phrases is analyzed on its own,
  which can very occasionally change the reading of a word right next to a phrase.
- **Dictionary:** IPADIC is used for size and stability. NEologd would know more artist and song
  names, but it is hundreds of MB and unmaintained. A MeCab user-dictionary hook could come later.
- **Nice-to-haves (not planned):**
  - a `metadb_display_field_provider` exposing `%jp_reading_title%` and similar fields for the built-in search, autoplaylists and Facets
  - an optional romaji or kana display mode for the tree
  - an `l`→`r` loose rule
