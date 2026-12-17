# extDB4 v2.0 — Native Arma 3 Database Engine (Intercept + MariaDB)

**extDB4** is a modern, self-contained C++17 native Arma 3 Intercept database plugin for **MariaDB / MySQL** targeting **Windows x64** and **Linux x64**.

### What Changed in v2.0
- **Zero `tbbmalloc.dll` / Zero Boost:** Removed Intel TBB4 and the 100+ submodule Boost tree completely. Uses native C++17 (`std::filesystem`, `std::thread`, `std::chrono`, `std::random`), a clean native INI parser, and statically linked **MariaDB Connector/C v3.4.12** (with built-in auth plugins & OS Schannel/OpenSSL TLS). One single binary (`extDB4_x64.dll` / `extDB4_x64.so`) with no external runtime DLLs.
- **Native Intercept v2.22 Types (No 10 KB Cap, No `call compile` RCE):** Queries accept and return real SQF `Array`, `HashMap`, `String`, `Scalar`, `Bool`, and `objNull` values directly—eliminating extDB3's 10 KB string buffer ceiling, multipart chunk loops, colon-splitting breakage, and `call compile` code-injection vectors.
- **64-bit Precision Protection:** Automatically preserves `BIGINT` values beyond Arma 3's exact 32-bit float range (`> 16,777,216`, e.g. SteamID64) as strings so IDs never corrupt.
- **Overhauled `SQL_CUSTOM`:** Real `MYSQL_STMT` prepared statements with dynamic `LONGTEXT` / `MEDIUMTEXT` / `JSON` fetching, `:named` placeholders (plus `?` positional and legacy `SQL1_1`/`SQL1_INPUTS` extDB3 compatibility), column-name or index output transforms (`gear-sqf`, `admin-bool`, `steamid-beguid`), safe non-executing SQF literal parsing, and atomic multi-statement `Transaction = true`.
- **True Non-Blocking Async Callbacks:** `dbAsync` / `dbAsyncMap` execute on the C++ worker pool and invoke your SQF callback cleanly on `on_frame` on the Arma main thread.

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

**Windows x64 (MSVC 2022):**
```powershell
cmake -S . -B build-win64 -G "Visual Studio 17 2022" -A x64
cmake --build build-win64 --config Release --parallel
# Output: build-win64/bin/Release/extDB4_x64.dll & extdb4_tests.exe
```

**Linux x64 (GCC / Clang):**
```bash
cmake -S . -B build-linux64 -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux64 --parallel
# Output: build-linux64/bin/extDB4_x64.so & extdb4_tests
```

**Run Automated Native + Live MariaDB Test Suite:**
```powershell
.\build-win64\bin\Release\extdb4_tests.exe --host 127.0.0.1 --port 3308 --user extdb4_dev --pass extdb4_local_dev --db extdb4_test
```
