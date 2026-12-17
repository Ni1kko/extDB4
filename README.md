# extDB4 v2.0 — Native Arma 3 Database Engine (Intercept + MariaDB)

**extDB4** is a modern, self-contained C++17 native Arma 3 Intercept database plugin for **MariaDB / MySQL** targeting **Windows x64** and **Linux x64**.

> **Documentation:** Browse the complete **[extDB4 GitHub Wiki](https://github.com/Ni1kko/extDB4/wiki)** (version-controlled in [`docs/wiki/`](docs/wiki/Home.md)) for installation guides, native SQF API reference, `SQL` / `SQL_CUSTOM` / `LOG` protocols, configuration reference, data types & 64-bit SteamID handling, legacy extDB3 migration, and troubleshooting.

### Repository Structure

```text
extDB4/
├── extension/              # C++17 native plugin & test suite source + CMake
│   ├── CMakeLists.txt
│   └── src/
│       ├── core/           # Value model, INI parser, logger, thread pool, MD5/BEGUID
│       ├── mariadb/        # Connection pool & dynamic prepared statement engine
│       ├── protocols/      # SQL_CUSTOM engine & unified protocol manager
│       ├── intercept/      # Arma 3 Intercept v2.22 bindings & SQF converters
│       └── tests/          # Standalone native unit + live MariaDB integration suite
├── addon/                  # Clean Arma 3 SQF addon source, default configs & SQL schema
│   ├── extDB4/             # Unpacked PBO source (config.cpp, fn_preInit.sqf, scripts/)
│   ├── config/             # Example extdb4-conf.ini & sql_custom/example.ini
│   └── sql/                # Ready-to-import test database schema
├── docs/
│   └── wiki/               # Full GitHub Wiki documentation source (auto-synced via Actions)
├── examples/
│   └── mpmissions/         # Sample Arma 3 test mission (template.Stratis)
├── release/
│   └── @extDB4/            # Ready-to-deploy Arma 3 mod folder (packed PBOs + DLLs + configs)
├── submodules/             # intercept (v2.22) & mariadb-connector-c (v3.4.12)
├── tools/
│   ├── BuildAndPack.ps1    # Build, strip // comments, pack PBO & deploy to Arma 3
│   └── PublishWiki.ps1     # Push docs/wiki/*.md directly to GitHub Wiki
└── CMakeLists.txt          # Root CMake entrypoint
```

---

### What Changed in v2.0
- **Zero `tbbmalloc.dll` / Zero Boost:** Removed Intel TBB4 and the 100+ submodule Boost tree completely. Uses native C++17 (`std::filesystem`, `std::thread`, `std::chrono`, `std::random`), a native INI parser, and statically linked **MariaDB Connector/C v3.4.12** (built-in auth plugins & OS Schannel/OpenSSL TLS). One single binary (`extDB4_x64.dll` / `extDB4_x64.so`) with no external runtime DLLs.
- **Native Intercept Types (No 10 KB Cap, No `call compile` RCE):** Accepts and returns real SQF `Array`, `HashMap` (allocated directly through Arma's own `createHashMapFromArray` / `keys` / `values` engine operators for full ABI safety across Arma 3 builds), `String`, `Scalar`, `Bool`, and `objNull`.
- **64-bit Precision Protection:** Automatically preserves `BIGINT` values beyond Arma 3's exact 32-bit float range (`> 16,777,216`, e.g. SteamID64) as strings so IDs never corrupt.
- **Overhauled `SQL_CUSTOM`:** Real `MYSQL_STMT` prepared statements with dynamic `LONGTEXT` / `MEDIUMTEXT` / `JSON` fetching, `:named` placeholders (plus `?` positional and legacy extDB3 `SQL1_1`/`SQL1_INPUTS` compatibility), column-name or index output transforms (`gear-sqf`, `admin-bool`, `steamid-beguid`), safe non-executing SQF literal parsing, and atomic multi-statement `Transaction = true`.
- **True Non-Blocking Async Callbacks:** `dbAsync` / `dbAsyncMap` run off the main thread and invoke your SQF callback on `on_frame` on the Arma main thread.

---

### Modern Native SQF Commands

| Command | Usage | Returns |
|---|---|---|
| `dbQuery` | `_proto dbQuery ["getPlayer", createHashMapFromArray [["steamid", _uid]]]` | `[true, rows, meta]` or `[false, err]` |
| `dbQueryMap` | `_proto dbQueryMap ["SELECT name, cash FROM players WHERE steamid = ?", [_uid]]` | `[true, [HashMap...], meta]` |
| `dbExecute` | `_proto dbExecute ["updatePlayerGear", createHashMapFromArray [["steamid", _uid], ["gear", _gear], ["position", _pos]]]` | `bool` (queued async) |
| `dbAsync` | `_proto dbAsync ["getPlayer", _params, { params ["_ok","_rows","_meta","_ctx"]; ... }, _ctx]` | `bool` (invokes callback on main thread) |
| `dbAsyncMap` | `_proto dbAsyncMap ["SELECT * FROM players", [], { params ["_ok","_rows","_meta"]; ... }]` | `bool` |
| `dbAsyncQuery` | `_ticket = _proto dbAsyncQuery ["getPlayer", [_uid]]` | `string` ticket ID |
| `dbIsReady` | `dbIsReady _ticket` | `bool` |
| `dbFetch` | `dbFetch _ticket` | `[]` if pending, or `[true, rows, meta]` |
| `dbTransaction` | `_proto dbTransaction [["UPDATE ...", [_a]], ["UPDATE ...", [_b]]]` | `[true, rows, meta]` or `[false, err]` |
| `dbPing` | `dbPing "ExtDB_Profile1"` | `bool` |
| `dbStats` | `dbStats "ExtDB_Profile1"` | `HashMap` (pool idle/active, queries, avgLatencyMs, uptime) |
| `dbReloadCustom` | `dbReloadCustom _customProto` | `bool` (hot-reload INI while unlocked) |
| `dbEscape` | `"ExtDB_Profile1" dbEscape _rawString` | `string` |
| `dbBeguid` | `dbBeguid "76561199242507277"` | `string` (32-char BattlEye GUID) |

All legacy extDB4 commands (`getDatabaseVersion`, `setDatabaseProfile`, `setDatabaseProfileProtocol`, `addDatabaseProtocol`, `setDatabaseLock`, `getDatabaseLock`, `resetDatabaseLock`, `databaseQuery`, `databaseQueryNew`, `databaseAsyncQuery`, `databaseFireAndForget`, `getDatabaseSinglePartMessage`, `getDatabaseMultiPartMessage`, `getDatabaseRandomString`, `getDatabaseUpTime`, `getDatabaseLocalTime`, `getDatabaseDateAdd`, `databaseShutdown`, `numberToOrdinal`) remain supported and bug-fixed.

---

### Building from Source

```bash
git clone --recurse-submodules https://github.com/Ni1kko/extDB4.git
cd extDB4
```

**Windows x64:**
```powershell
cmake -S . -B build-win64 -A x64
cmake --build build-win64 --config Release --parallel
# Or build + pack PBO + deploy to Arma 3 in one step:
.\tools\BuildAndPack.ps1 -DeployToArma
```

**Linux x64:**
```bash
cmake -S . -B build-linux64 -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux64 --parallel
# Output: build-linux64/bin/extDB4_x64.so & build-linux64/bin/extdb4_tests
```

**Run Automated Native + Live MariaDB Test Suite:**
```powershell
.\build-win64\bin\Release\extdb4_tests.exe --host 127.0.0.1 --port 3308 --user extdb4_dev --pass extdb4_local_dev --db extdb4_test
```
