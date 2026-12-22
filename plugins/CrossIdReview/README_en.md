# Cross-ID Review Plugin Manual (English)

[Bilingual index](README.md) | English | [中文](README_zh_CN.md)

## 1. Purpose and the three working modes

The plugin steps through entries, centres the corresponding star, and shows the target designation, current mapping, selected star name and notes so that historical catalogue numbers can be checked against HIP/Gaia identifiers.

| Mode | Trigger | Data source | Writable? |
| --- | --- | --- | --- |
| Mapping only | Mapping file has data rows, no coordinate catalogue set | Mapping list | Yes: R to overwrite/fill in, Ctrl+S to save |
| Mapping + coordinate catalogue | Mapping file has data rows and a coordinate catalogue is set | Mapping list + catalogue JSON | Mapping only; the catalogue is never modified |
| Catalogue only | Mapping file empty/missing/no data rows and a coordinate catalogue is set | All tables in the catalogue JSON | Read-only; the catalogue must not be changed |

“Empty mapping file” means the path is empty, the file does not exist, or it contains no data rows (only comments/blank lines). If a coordinate catalogue is set, the plugin automatically switches to the third mode.

## 2. Opening the window and UI layout

- Plugin id: `CrossIdReview`; displayed name: `Cross-ID Review`.
- Action id: `actionShow_CrossIdReview`; default shortcut: `Ctrl+Shift+K`.
- A toolbar button lives in the plugins group; its highlight state follows the window visibility exactly.
- At startup the plugin only loads data: it does **not** select the first star or move the view. Reviewing starts when the window is opened for the first time (the current entry is selected, but the view is not forced to move; press F to centre).
- Window contents, top to bottom:
  - Mapping file: path, Import…, Clear.
  - Coordinate catalogue: path, Browse…, Clear; a line below shows index/mode information.
  - Progress: `Progress: current / total`, plus a “Go to entry” spin box and button.
  - Current entry: target designation (large), current mapping, current star name, notes, status, location message.
  - Buttons: Previous (W/A), Next (S/D), Centre (F), Catalogue position (X).
  - Buttons: Copy ID (C), Overwrite/fill from selected star (R), Save (Ctrl+S), Reload (L).
  - Checkboxes: take over single-key shortcuts; write component on R.
  - A collapsible “Usage & shortcuts” button.

## 3. Mapping review file: construction and format

### 3.1 General rules

- Encoding: UTF-8 (with or without BOM). CSV output gets a UTF-8 BOM.
- Delimiter: auto-detected from the first data line; `|`, Tab and `,` are supported. Use one delimiter consistently per file.
- Comments: lines starting with `#` and blank lines are ignored. Comments before the first data line are kept as the file header; anything after data is kept as the trailing “change archive”.
- Header row: if the first line contains recognisable column names, it is treated as a header and skipped. Column order is arbitrary; extra columns are ignored.
- Surrounding spaces in cells are trimmed.

### 3.2 Column layouts without a header

| Columns | Interpretation |
| --- | --- |
| 2 | `target | StarId` |
| 3 | `target | HIP n / Gaia n | note` |
| 4 | `target | StarId | key type | note` |
| ≥5 and column 4 looks like a component | `target | StarId | key type | component | note` |
| ≥5 and column 4 does not look like a component | `target | StarId | key type | note` (remaining columns ignored) |

“Looks like a component” means the cell is empty, a single letter A–Z, or a number 0–26. For a double star sharing one HIP, the component column says which member the number belongs to.

### 3.3 Recognised header names

Header cells are trimmed and lower-cased before matching. Chinese names are literal strings matched by the parser (see `crossIdParseHeader()`); the English glosses in parentheses are translations only and are not themselves recognised as header names.

| Meaning | Recognised names |
| --- | --- |
| StarId | contains `starid`; or `主键` (primary key), `hip/gaia`, `gaia/hip`. Columns containing 前/旧/原 (previous/old/original) are skipped, e.g. `旧StarId` (old StarId) |
| Target | contains `gc`; or `编号` (number), `目标` (target), `目标编号` (target number), `target`, `targetid` |
| Key type | `键类型` (key type), `键` (key), `类型` (type), `type`, `keytype` |
| Note | `备注` (note), `说明` (description), `note`, `remark` |
| Component | `分量` (component), `分量号` (component number), `component`, `comp`, `componentid`, `component_id` |

A line is treated as a header only when both a StarId column and a target column are found.

### 3.4 Target column

- The raw value is read into `targetRaw` and written back unchanged on save.
- If the cell is all digits and `CrossIdReview/target_prefix` is non-empty (default `GC`), the large label shows `<prefix> <digits>`, e.g. `GC 14857`.
- The prefix affects display only; the file is not changed.

### 3.5 StarId, key type and component

- The StarId cell may be a bare number or carry a prefix: `HIP 482`, `Gaia DR3 123456...`, `Gaia 123456...`. The prefix determines the key type.
- It may also be `482 B` / `482B`; the trailing letter becomes the component when no dedicated component column exists.
- Without a prefix or key-type column, the type is inferred from the number: `<= 120416` → HIP, otherwise Gaia.
- Non-HIP keys (Gaia) always get component 0, because a Gaia source_id is unique.
- Component values: empty or `0` means the whole system/primary; `A`–`Z` or `1`–`26` means the Nth component.
- On save: a dedicated component column is used if present; otherwise the letter is appended to the StarId cell as `number letter`.

### 3.6 Change archive

Pressing R records an in-memory line `# [timestamp] target: old -> new`. On Ctrl+S these lines are appended to the trailing archive area; all start with `#` and are ignored when reloading. Each save also creates a backup named `original.bak_yyyyMMdd_HHmmss` in the same directory.

### 3.7 Examples

Four pipe-separated columns (GC list style used in this project):

```text
# GC cross-id manual review list
# Format: GC number | current StarId | key type | note
14857 |52800|HIP| flagged by user
22114 |80521|HIP| near HIP 80521 (2.96")
```

Five pipe-separated columns with a component (illustrative):

```text
# Format: GC number | current StarId | key type | component | note
4659 | 22686 | HIP | A | primary of a double star
4659 | 22685 | HIP | B | companion of a double star
```

Three columns with the type embedded in the StarId cell:

```text
43 | HIP 492 | V=7.90
68 | Gaia 4706625037851229056 | V=6.91
```

CSV with a header (column order arbitrary, extra columns ignored):

```text
target,StarId,type,component,note,ignored
14857,52800,HIP,,flagged by user,ignored
```

## 4. Coordinate catalogue JSON

### 4.1 Catalogue-only mode (read-only)

Clear the mapping file and pick a starcatalog JSON under “Coordinate catalogue” (for example `starcatalog/景祐星表数据1034.json`). The plugin enters read-only review mode:

- Every table in the top-level JSON array is read, and every row in each `data` array becomes an entry.
- A row must have a non-empty `name`; the large label is `name` plus `id_star` (when present), e.g. `name id_star`. If `id_star` is empty, only `name` is shown.
- The `HIP` field is read: normally an array, but a scalar number/string is accepted. **All HIPs are shown** in “Current mapping”, e.g. `HIP 63125, 63121`.
- Only the **first HIP** is used to centre the view via `findAndSelect("HIP <first>")`. Rows without HIP are still listed but cannot be centred.
- Notes show table id, mansion and raw coordinates, using the plugin's literal Chinese labels: `表: <id>；宿: <mansion>；坐标: <x>, <y>` (Table: <id>; Mansion: <mansion>; Coordinates: <x>, <y>).
- R/G/Ctrl+S are disabled; Copy ID (C) copies the whole HIP string. X re-centres on the first HIP of the current entry.

### 4.2 Auxiliary positioning (mapping + catalogue)

When the mapping file has data, the coordinate catalogue is only used to locate entries with no primary key or with a key not found in the local star catalogue:

- Target names are matched after normalisation: whitespace removed and upper-cased (`Boss 1153` ↔ `boss1153`).
- String `x`/`y` values (e.g. `00h08m05.127s`, `+14°37'39.16"`) are parsed with the same rules as `SearchDialog` and converted to radians.
- If `use_epoch` is true, `epoch` (`J1900.0`, `B1950.0`, `JD...`) is honoured; otherwise J2000 is assumed.
- `coordinate_system` = `equatorialJ2000` is treated as J2000; other values are converted from the equinox-of-date frame with `equinoxEquToJ2000()`.
- Numeric `equatorial_cn` x/y values are not indexed for this fallback; catalogue-only mode does not depend on this index and still lists and checks all HIPs.

## 5. Keyboard shortcuts

| Key | Action |
| --- | --- |
| W / A | Previous entry |
| S / D | Next entry |
| F | Re-centre current entry |
| C | Copy current primary key (all HIPs in catalogue-only mode) |
| R | Overwrite/fill in from the selected star |
| G | Same as R but without a component |
| T | Toggle “write component on R” |
| X | Go to catalogue position; in catalogue-only mode re-centre on the first HIP |
| L | Reload file |
| O | Show/hide window |
| Ctrl+S | Save mapping file |

Single keys are intercepted only while the window is visible and shortcut takeover is enabled. Closing the window releases them back to Stellarium. When there are no entries, the plugin does not intercept keys, so S/D/F etc. behave normally in Stellarium.

Overwriting requires a selected star whose ID looks like `HIP ...` or `Gaia DR3 ...`. If a HIP component is absent from the local catalogue, the primary star is selected and a warning is shown. Centring uses a 0.001 s move duration (visually instantaneous).

## 6. Configuration keys

Stored in Stellarium's `config.ini`:

| Key | Default | Meaning |
| --- | --- | --- |
| `CrossIdReview/list_path` | `stars/hip_gaia3/gc_review_list.txt` | Mapping file path (relative paths resolved under the writable data directory) |
| `CrossIdReview/target_prefix` | `GC` | Display prefix for all-digit target numbers |
| `CrossIdReview/override_hotkeys` | `true` | Take over single-key shortcuts |
| `CrossIdReview/write_component` | `true` | Write component on R |
| `CrossIdReview/fallback_catalog` | empty | Coordinate catalogue JSON path |
| `CrossIdReview/last_index_path` | — | File path associated with the last review position |
| `CrossIdReview/last_index` | — | Last 0-based entry index |

The default `stars/hip_gaia3/gc_review_list.txt` may not exist in the current working tree; use Import… to pick your own list. Ready examples in this project include `temp/4A12.3GC星表/gc_review_list.txt`, `gc_review_round2.txt` and `gc_class1_gaia_review.txt`.

## 7. Quick reference for AI / automation tools

- Sources: `plugins/CrossIdReview/src/CrossIdReview.cpp` (parsing and logic), `src/gui/CrossIdReviewDialog.cpp` (UI).
- Parser entry points: `CrossIdReview::loadList()` (mapping), `CrossIdReview::loadCatalogEntries()` (catalogue-only).
- Delimiter detection: `crossIdDetectDelimiter()`; header detection: `crossIdParseHeader()`; component detection: `crossIdLooksLikeComponent()`.
- Writing: `CrossIdReview::saveFile()`; overwrite: `CrossIdReview::assignSelectedStarImpl()`.
- Mode flag: `catalogOnly == true` means catalogue-only mode; all write operations are rejected.
- Position memory keys: `CrossIdReview/last_index_path` + `CrossIdReview/last_index`; a path mismatch restarts from entry 0.
