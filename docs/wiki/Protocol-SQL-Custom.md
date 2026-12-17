# SQL_CUSTOM Protocol

`SQL_CUSTOM` loads predefined, server-side SQL templates from an `.ini` file inside `@extDB4/intercept/sql_custom/`.

Because the SQL statements live on disk in C++ rather than in mission SQF, `SQL_CUSTOM` is the **most secure and maintainable** protocol for production Arma 3 servers—even if an attacker compromises mission SQF, they can only invoke your whitelisted templates with bound parameters.

---

## Registration

Both `"SQL_CUSTOM"` and `"SQL_CUSTOM_V2"` are accepted:

```sqf
private _customProto = getDatabaseRandomString 14;
"ExtDB_Profile1" setDatabaseProfileProtocol ["SQL_CUSTOM", _customProto, "example.ini"];
```

Relative filenames resolve automatically under `@extDB4/intercept/sql_custom/`.

---

## Calling Templates from SQF

### 1. Named Parameters via SQF `HashMap` (Recommended)
Cleanest, self-documenting, and impossible to mix up argument order:

```sqf
private _res = _customProto dbQuery [
    "upsertPlayer",
    createHashMapFromArray [
        ["steamid", getPlayerUID _unit],
        ["name", name _unit],
        ["aliases", [name _unit]],
        ["cash", 5000],
        ["bank", 100000],
        ["gear", getUnitLoadout _unit],
        ["admin", false],
        ["banned", false],
        ["alive", true],
        ["position", getPosATL _unit]
    ]
];
```

### 2. Positional Parameters via SQF `Array`
```sqf
private _res = _customProto dbQuery ["legacyGetPlayer", ["76561199242507277"]];
```

### 3. Non-Blocking Async with Callback
```sqf
_customProto dbAsync [
    "getPlayer",
    createHashMapFromArray [["steamid", getPlayerUID _unit]],
    {
        params ["_ok", "_rows", "_meta", "_player"];
        if (!_ok || { count _rows == 0 }) exitWith {};
        private _data = _rows select 0;
        // aliases, gear, and position are already parsed into native SQF Arrays!
        _player setUnitLoadout (_data get "gear");
    },
    _unit
];
```

### 4. Fire-and-Forget Write
```sqf
_customProto dbExecute [
    "updatePlayerMoney",
    createHashMapFromArray [["cash", 1200], ["bank", 50000], ["steamid", _uid]]
];
```

---

## Hot-Reloading Templates During Development

While extDB4 is unlocked, you can edit your `sql_custom/*.ini` file on disk and reload it live without restarting Arma 3:

```sqf
_lockKey setDatabaseLock false;
private _reloaded = dbReloadCustom _customProto;
_lockKey setDatabaseLock true;
```

See [[sql_custom.ini|sql_custom.ini]] for the complete template file reference, output transforms, and multi-statement transactions.
