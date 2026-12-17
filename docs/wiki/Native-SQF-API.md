# Native SQF API

All modern extDB4 v2 commands exchange native Arma 3 SQF types directly via Intercept—with **no 10 KB string ceiling**, **no multipart chunking**, and **no `call compile`**.

---

## Standard Return Shape

Every synchronous query, transaction, async callback, and `dbFetch` returns a uniform native SQF Array:

### On Success
```sqf
[true, _rows, _meta]
```
- `_rows` (`Array`) — Either an array of row arrays (`[[col0, col1, ...], ...]`) or an array of **SQF `HashMap`s** keyed by column name (`[HashMap, ...]`) when using `dbQueryMap` / `dbAsyncMap` or `Return Mode = Map`.
- `_meta` (`HashMap`) — Execution metadata:
  - `"affectedRows"` (`Number`) — Number of inserted/updated/deleted rows
  - `"insertId"` (`String`) — 64-bit safe `AUTO_INCREMENT` ID string (`"0"` if none)
  - `"insertIdNum"` (`Number` or `String`) — Numeric ID if `<= 16,777,216`, otherwise string
  - `"rowCount"` (`Number`) — `count _rows`
  - `"columns"` (`Array` of `String`) — Ordered column names from MariaDB metadata
  - `"durationMs"` (`Number`) — Query execution time in milliseconds

### On Failure
```sqf
[false, _errorMessage]
```

---

## Synchronous Queries

### `dbQuery`
Runs a synchronous query on an `SQL`, `SQL_CUSTOM`, or `LOG` protocol.

```sqf
// Raw string or 0-arg SQL_CUSTOM call
private _res = _proto dbQuery "SELECT id, name FROM players LIMIT 10";

// Parameterized prepared SQL (positional ?)
private _res = _proto dbQuery ["SELECT name, cash, bank FROM players WHERE steamid = ?", [_uid]];

// Parameterized SQL or SQL_CUSTOM with named HashMap parameters
private _res = _proto dbQuery [
    "getPlayer",
    createHashMapFromArray [["steamid", _uid]]
];
```

### `dbQueryMap`
Identical to `dbQuery`, but forces every returned row to be an **SQF `HashMap`** keyed by column name (even on `SQL` protocols or `Return Mode = Array` templates):

```sqf
private _res = _sqlProto dbQueryMap [
    "SELECT steamid, name, cash, bank FROM players WHERE steamid = ?",
    [_uid]
];
_res params ["_ok", "_rows", "_meta"];
if (_ok && { count _rows > 0 }) then {
    private _p = _rows select 0;
    diag_log format ["%1 has %2 cash and %3 bank", _p get "name", _p get "cash", _p get "bank"];
};
```

---

## Non-Blocking Asynchronous Execution

> **Best Practice:** Use `dbAsync`, `dbAsyncMap`, or `dbExecute` during live gameplay so database I/O never stalls the server's simulation frame.

### `dbExecute` (Fire-and-Forget)
Queues a query on the C++ worker pool and returns `true` immediately without waiting for a result. Errors are logged to `@extDB4/intercept/logs/`.

```sqf
_customProto dbExecute [
    "updatePlayerGear",
    createHashMapFromArray [
        ["steamid", getPlayerUID _unit],
        ["gear", getUnitLoadout _unit],
        ["position", getPosATL _unit]
    ]
];

// Also works with raw SQL string
_sqlProto dbExecute "DELETE FROM audit_logs WHERE created_at < NOW() - INTERVAL 30 DAY";
```

### `dbAsync` / `dbAsyncMap` (Main-Thread SQF Callbacks)
Executes the query on a background C++ worker thread and invokes your SQF `Code` callback safely on the Arma 3 main thread via `on_frame` when finished. Stale callbacks are automatically dropped on mission end.

**Accepted parameter arrays:**
- `[sqlOrCall, callbackCode]` *(zero parameters shorthand)*
- `[sqlOrCall, params, callbackCode]`
- `[sqlOrCall, params, callbackCode, extraContext]` *(passes `_ctx` as the 4th callback argument)*

```sqf
_customProto dbAsync [
    "getVehicles",
    createHashMapFromArray [["steamid", getPlayerUID _player]],
    {
        params ["_ok", "_rows", "_meta", "_unit"];
        if (!_ok || { isNull _unit }) exitWith {};
        diag_log format ["Fetched %1 vehicles for %2 in %3ms", count _rows, name _unit, _meta get "durationMs"];
    },
    _player
];
```

Use `dbAsyncMap` to force `HashMap` rows regardless of protocol defaults.

### `dbAsyncQuery` + `dbIsReady` + `dbFetch` (Pollable Tickets)
For scheduled (`spawn`) scripts that prefer `waitUntil` over callbacks—still with **zero 10 KB chunking**:

```sqf
// Syntax: _proto dbAsyncQuery [sqlOrCall, params, optionalForceMap]
private _ticket = _customProto dbAsyncQuery ["getPlayer", [_uid], true];
waitUntil { dbIsReady _ticket };

private _res = dbFetch _ticket; // Returns [] while pending, or [ok, rows, meta] once ready
```

---

## Atomic Multi-Statement Transactions

### `dbTransaction`
Runs an array of statements sequentially on a single connection inside `START TRANSACTION` → `COMMIT`, automatically issuing `ROLLBACK` if any statement fails. Accepts a protocol name **or** profile name on the left.

```sqf
private _res = _sqlProto dbTransaction [
    ["UPDATE players SET bank = bank - ? WHERE steamid = ? AND bank >= ?", [25000, _fromUid, 25000]],
    ["UPDATE players SET bank = bank + ? WHERE steamid = ?", [25000, _toUid]],
    ["INSERT INTO audit_logs (steamid, event_type, payload) VALUES (?, ?, ?)", [_fromUid, "transfer", str [_toUid, 25000]]]
];

if !(_res select 0) then {
    diag_log format ["Transfer rolled back: %1", _res select 1];
};
```

---

## Diagnostics & Utilities

| Command | Syntax | Returns | Description |
|---|---|---|---|
| `dbPing` | `dbPing "ExtDB_Profile1"` | `Bool` | Pings a connected profile (or protocol) and verifies DB connectivity |
| `dbStats` | `dbStats "ExtDB_Profile1"` | `HashMap` | Live metrics: `version`, `configLoaded`, `locked`, `uptimeSeconds`, `workerThreads`, `pendingTasks`, `pendingTickets`, `pendingCallbacks`, `profileCount`, `protocolCount`, `poolIdle`, `poolActive`, `poolMax`, `queriesTotal`, `queriesFailed`, `avgLatencyMs` (pass `""` for aggregate across all profiles) |
| `dbReloadCustom` | `dbReloadCustom _customProto` | `Bool` | Hot-reloads a `SQL_CUSTOM` `.ini` file from disk while unlocked |
| `dbEscape` | `"ExtDB_Profile1" dbEscape _str` | `String` | Escapes a string with `mysql_real_escape_string` using the connection charset |
| `dbBeguid` | `dbBeguid "76561199242507277"` | `String` | Computes the 32-char BattlEye GUID (`MD5("BE" + LE64(steamid))`) |
