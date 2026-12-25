# zone-tools

CLI and GUI tools for working with LEGO Universe zone files (LUZ/LVL).

## Tools

### zone2json / json2zone (CLI)

Convert a full zone (LUZ + all referenced LVL scenes) to and from a single JSON file.

```bash
# Zone → JSON (reads LUZ and all LVL scenes automatically)
zone2json <input.luz> [output.json]
zone2json nd_avant_gardens.luz                    # outputs nd_avant_gardens.json

# JSON → Zone (writes LUZ + all LVL scenes into output directory)
json2zone <input.json> <output_dir>
json2zone nd_avant_gardens.json output/           # writes LUZ + LVLs into output/
```

`zone2json` resolves scene LVL paths relative to the LUZ file with case-insensitive matching (works on both Linux and Windows). `json2zone` recreates the original directory structure.

Both tools support `-h`/`--help`. Byte-identical round-trips verified across all client versions (0.179.12 through 1.10.64): 562 different LUZ files (versions 30 and 33 to 41) and 2003 CHNK-format LVL files. The older LVL layout without CHNK chunks (LUP property levels, alpha and beta clients) is read and written too. LUZ files of the alpha and beta clients are supported as well. Files still compressed as SD0, as the patcher downloads them, have to be unpacked first.

In the JSON, edit an object's `config` entries. `config_text` is only there when those entries do not give the original text back exactly; if both are there and disagree, `json2zone` stops with an error instead of dropping one of them.

### zone_editor (GUI)

![Avant Gardens in the zone editor](docs/images/zone-editor.png)

Qt6-based visual editor for LUZ/LVL zone data.

```bash
zone_editor [client_dir]
```

Pass a client directory on the command line, or use File → Open Client. The last-used directory is remembered between sessions.

**Client loading:**
- Reads CDClient database (FDB is auto-converted to SQLite via lu-assets) and locale XML for zone/object display names
- Falls back to scanning for `.luz` files if no database is found
- Case-insensitive path resolution for cross-platform compatibility

**Zone browser:**
- Searchable zone list with localized display names (e.g. "Avant Gardens")
- Filters as you type

**Zone hierarchy tree:**
- Zone properties (world ID, spawn position/rotation, name, description)
- Scenes with environment editing (lighting blend time/position, skydome filenames)
- Objects with LOT name lookup, node type enum, position/rotation/scale, LDF config table
- Particles with effect names, position/rotation, LDF config table
- Paths with type-specific editors:
  - Spawner: spawned LOT, respawn time, max/maintain counts, spawner object ID
  - Property: price, rental, display name/description, type, limits, max build height
  - Camera: next path, rotate player
  - Moving Platform: time-based movement flag or travel sound
  - Fields the file's version does not store are not shown
- Waypoints with the fields their path type stores (rotation; platform speed, wait and sounds; camera spline values; racing planes; rail speed; key-value config table)
- Boundaries (normal, point, spawn location)
- Transitions (name, width, per-point scene/layer IDs and positions)

**Editing:**
- Type-appropriate property widgets (spin boxes, combo boxes for enums, LOT name lookup, Vec3/Quat editors, checkboxes)
- LDF config table editor with add/remove and type selection
- Full undo/redo with dockable Edit History panel
- Context menu add/remove for objects, paths, waypoints. A new object gets an ID that no other object in the zone has
- A scene whose file name you change is saved under the new name; the old file stays
- Numbers keep their exact stored value until you change them
- Unsaved-changes prompt on close, before opening another zone or client, and before a JSON import

**File operations:**
- Save to binary (LUZ and LVL scenes that were changed); Save As writes the whole zone to another directory
- Export entire zone (LUZ + all scenes) to a single JSON file
- Scenes that cannot be read are listed when the zone opens. Save As copies their files unchanged; a JSON export leaves them out, after asking
- Import JSON to overwrite the currently loaded zone

## Building

Requires CMake 3.25+ and a C++20 compiler. Qt6 is optional — without it, only the CLI tools are built.

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
```

Dependencies are fetched automatically via CMake FetchContent:
- [lu-assets](https://github.com/LU-Rebuilt/lu-assets) — LUZ/LVL readers, writers, JSON serialization, CDClient FDB→SQLite conversion
- [tool-common](https://github.com/LU-Rebuilt/tool-common) — shared Qt widgets (file browser, LDF table, Vec3/Quat editors)

## Testing

```bash
QT_QPA_PLATFORM=offscreen ./build/zone_tools_edit_tests
LU_CLIENT_DIR=/path/to/client QT_QPA_PLATFORM=offscreen ./build/zone_tools_tests
```

`zone_tools_edit_tests` builds its own small zone; with `LU_CLIENT_DIR` set it also edits copies of five 1.10.64 zones. `zone_tools_tests` needs a client directory it can write to, because opening a client converts its FDB database to SQLite next to it.

## License and credit

Copyright (C) 2026 [the LU-Rebuilt contributors](https://github.com/LU-Rebuilt). Free software under the [GNU Affero General Public License, version 3](LICENSE): use it, change it and pass it on, but keep the copyright line and the license, say what you changed, and offer the source code, also to people who only use it over a network. What you make with it is yours; the license is about the program, not about your mods.

You do not have to name us anywhere else. If you would like to:

> Made with [LU Zone Tools](https://github.com/LU-Rebuilt/zone-tools) by the LU-Rebuilt contributors

The libraries in it have licenses of their own: [THIRD_PARTY_NOTICES](THIRD_PARTY_NOTICES).

LEGO and LEGO Universe are trademarks of the LEGO Group. This project is not affiliated with or endorsed by the LEGO Group, NetDevil or Gazillion Entertainment. The game's own files are not covered by this license.
