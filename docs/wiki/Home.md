# Welcome to the extDB4 Wiki

**extDB4 v2.0** is a modern, self-contained C++17 native **Arma 3 Intercept** database plugin for **MariaDB / MySQL**, built for **Windows x64** and **Linux x64** with **zero `tbbmalloc.dll`**, **zero Boost**, and **zero 10 KB string limits**.

Unlike legacy `callExtension` plugins (extDB2 / extDB3), extDB4 hooks directly into Arma 3's engine via Intercept to exchange native SQF `Array`, `HashMap`, `String`, `Scalar`, `Bool`, and `objNull` values—eliminating multipart chunking loops, colon-escaping bugs, and `call compile` code-injection risks.

---

## Quick Example

```sqf
// Connect profile & load SQL_CUSTOM templates once on server startup
["ExtDB_Profile1", "SQL_CUSTOM", "example.ini", "custom"] call ExtDB4_fnc_setupConnection;
private _db = ["custom", "protocolname"] call ExtDB4_fnc_getProtocolKey;

// Non-blocking async query with named parameters -> native SQF HashMap rows
_db dbAsync [
    "getPlayer",
    createHashMapFromArray [["steamid", getPlayerUID _player]],
    {
        params ["_ok", "_rows", "_meta", "_unit"];
        if (!_ok || { count _rows == 0 }) exitWith {};
        private _row = _rows select 0;
        diag_log format ["Loaded %1 | Bank: %2 | Gear items: %3 (%4ms)",
            _row get "name",
            _row get "bank",
            count (_row get "gear"),
            _meta get "durationMs"
        ];
    },
    _player
];
```

---

## Wiki Contents

### Getting Started
- [[Installation]] — Deploying `@extDB4` on Windows & Linux servers and setting up MariaDB/MySQL
- [[Building from Source|Building-from-Source]] — Compiling `extDB4_x64.dll` / `extDB4_x64.so` and running the 54-test suite
- [[Changes from extDB3|Changes-from-extDB3]] — Side-by-side comparison and why `tbbmalloc` & 10 KB limits are gone

### API Reference
- [[Native SQF API|Native-SQF-API]] — `dbQuery`, `dbQueryMap`, `dbAsync`, `dbAsyncMap`, `dbExecute`, `dbTransaction`, `dbPing`, `dbStats`, and more
- [[System Commands|System-Commands]] — Profiles, protocols, locking, reset, uptime, local time, and random tokens
- [[SQF Helper Functions|SQF-Helper-Functions]] — Built-in `ExtDB4_fnc_*` wrappers in `extDB4.pbo`

### Protocols
- [[SQL Protocol|Protocol-SQL]] — Direct raw & inline parameterized prepared statements
- [[SQL_CUSTOM Protocol|Protocol-SQL-Custom]] — Predefined prepared templates, named parameters, transforms, and transactions
- [[LOG Protocol|Protocol-LOG]] — Safe per-protocol custom audit logging

### Configuration & Data Types
- [[extdb4-conf.ini|extdb4-conf.ini]] — Main settings, connection pool tuning, `utf8mb4`, and TLS/SSL
- [[sql_custom.ini|sql_custom.ini]] — Modern `:named` syntax, multi-statement transactions, output transforms & extDB3 compatibility
- [[Data Types & DateTime|Data-Types-and-DateTime]] — Type mapping, 64-bit SteamID protection, `LONGTEXT`, and safe SQF literal parsing

### Migration & Operations
- [[Legacy extDB3 Compatibility|Legacy-extDB3-Compatibility]] — Porting existing Altis Life / RP scripts cleanly
- [[Troubleshooting & Tips|Troubleshooting-and-Tips]] — Security hardening, Eden MP testing, logs, and common issues
