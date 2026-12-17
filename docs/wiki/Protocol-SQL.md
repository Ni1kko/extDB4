# SQL Protocol

The `SQL` protocol lets your server execute ad-hoc SQL queries directly from SQF—supporting **inline parameterized prepared statements** (both `?` positional and `:named` HashMap placeholders) as well as raw SQL strings.

---

## Registration & Init Options

```sqf
private _sqlProto = getDatabaseRandomString 14;
"ExtDB_Profile1" setDatabaseProfileProtocol ["SQL", _sqlProto, "TEXT2"];
```

Init options are hyphen-separated (`"TEXT2-MAP"`, `"TEXT-NULL"`, etc., case-insensitive):

| Option | Effect |
|---|---|
| `TEXT` | Legacy string mode: wraps `VARCHAR`/`TEXT` values in double quotes (`"..."`) |
| `TEXT2` | Legacy string mode: wraps `VARCHAR`/`TEXT` values in single quotes (`'...'`) |
| `RAW` | Legacy string mode: leaves string values unquoted |
| `NULL` | Returns SQL `NULL` as `objNull` instead of `""` in legacy string mode |
| `MAP` | Makes `dbQuery` / `dbAsync` return rows as **SQF `HashMap`s** by default |

> When using the modern native API (`dbQuery`, `dbQueryMap`, `dbAsync`), strings are returned as real SQF `String` values automatically—`TEXT`/`TEXT2` only affect legacy string commands (`databaseQuery`, `databaseQueryNew`).

---

## Inline Parameterized Prepared Statements (Recommended)

Whenever you pass parameters as an `Array` or `HashMap`, extDB4 automatically prepares and caches a real MariaDB `MYSQL_STMT` on the connection and binds your values in binary form—**100% immune to SQL injection**.

### Positional Parameters (`?`)
```sqf
private _res = _sqlProto dbQueryMap [
    "SELECT steamid, name, cash, bank FROM players WHERE steamid = ?",
    [getPlayerUID _player]
];
```

### Named Parameters (`:name` + SQF `HashMap`)
```sqf
private _res = _sqlProto dbQuery [
    "UPDATE players SET cash = :cash, bank = :bank WHERE steamid = :uid",
    createHashMapFromArray [
        ["cash", 2500],
        ["bank", 95000],
        ["uid", getPlayerUID _player]
    ]
];
```

### Passing SQF Arrays Directly
Any SQF `Array` parameter (such as `getUnitLoadout _unit` or `getPosATL _unit`) is automatically serialized as a safe SQF literal string before binding.

---

## Raw Queries (No Parameters)

Passing a plain string executes via `mysql_real_query`:

```sqf
private _res = _sqlProto dbQueryMap "SELECT COUNT(*) AS total FROM players";
private _count = ((_res select 1) select 0) get "total";
```

> **Security Warning:** Never concatenate untrusted player input (names, chat, gear) into a raw SQL string. Always pass parameters via `[sql, params]` or use [[SQL_CUSTOM|Protocol-SQL-Custom]].
