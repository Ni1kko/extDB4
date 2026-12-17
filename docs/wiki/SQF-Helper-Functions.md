# SQF Helper Functions (`extDB4.pbo`)

`extDB4.pbo` automatically compiles helper functions into `missionNamespace` during server `preInit` (safely skipped in 3DEN Editor, main menu, and on clients) and sets `ExtDB4_var_isReady = true`.

Wait for `ExtDB4_var_isReady` in `initServer.sqf` before connecting:

```sqf
waitUntil { missionNamespace getVariable ["ExtDB4_var_isReady", false] };
```

---

## `ExtDB4_fnc_setupConnection`

Connects a profile from `extdb4-conf.ini`, generates a random protocol key, attaches the requested protocol, locks extDB4, and stores the protocol key in `uiNamespace` via `compileFinal`.

```sqf
// Syntax: [_profileName, _protocolType, _protocolInit, _optionalAlias] call ExtDB4_fnc_setupConnection
private _sqlOk    = ["ExtDB_Profile1", "SQL", "TEXT2", "sql"] call ExtDB4_fnc_setupConnection;
private _customOk = ["ExtDB_Profile1", "SQL_CUSTOM", "example.ini", "custom"] call ExtDB4_fnc_setupConnection;
```

- `_optionalAlias` lets you register multiple protocols (`SQL` and `SQL_CUSTOM`) against the same profile (`ExtDB_Profile1`) under separate lookup keys (`"sql"` and `"custom"`).

---

## `ExtDB4_fnc_getProtocolKey`

Retrieves the generated protocol key for an alias/profile (or `"lock"` to retrieve the database lock code).

```sqf
private _customProto = ["custom", "protocolname"] call ExtDB4_fnc_getProtocolKey;
private _lockKey     = ["lock"] call ExtDB4_fnc_getProtocolKey;
```

---

## `ExtDB4_fnc_query`

Wrapper around `dbQuery` / `dbQueryMap` returning `[ok, rows, meta]`.

```sqf
// Syntax: [_queryOrArray, _profileAlias, _asMap] call ExtDB4_fnc_query
private _res = [["getPlayer", createHashMapFromArray [["steamid", _uid]]], "custom", true] call ExtDB4_fnc_query;
```

---

## `ExtDB4_fnc_asyncRequest`

Supports **both** callback mode (non-blocking via `dbAsync`/`dbAsyncMap`) and scheduled `waitUntil` mode (via `dbAsyncQuery` + `dbFetch`).

```sqf
// Scheduled mode (inside spawn — returns rows array directly)
private _rows = [["getPlayer", [_uid]], "custom", true] call ExtDB4_fnc_asyncRequest;

// Callback mode (non-blocking — invokes code on main thread)
[
    ["getPlayer", createHashMapFromArray [["steamid", _uid]]],
    "custom",
    true,
    {
        params ["_ok", "_rows", "_meta", "_ctx"];
        diag_log format ["Callback %1: %2 rows", _ctx, count _rows];
    },
    "MyTag"
] call ExtDB4_fnc_asyncRequest;
```

---

## `ExtDB4_fnc_fireAndForget`

Wrapper around `dbExecute` for non-blocking writes.

```sqf
[["updatePlayerMoney", createHashMapFromArray [["cash", 500], ["bank", 10000], ["steamid", _uid]]], "custom"] call ExtDB4_fnc_fireAndForget;
```

---

## `ExtDB4_fnc_log`

Writes a formatted `[extDB4] ...` line to the server RPT log.

```sqf
["Loaded player economy data"] call ExtDB4_fnc_log;
```
