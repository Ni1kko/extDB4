# `sql_custom.ini` Reference

`SQL_CUSTOM` template files live under `@extDB4/intercept/sql_custom/`. extDB4 v2 supports **clean modern `:named` syntax**, **multi-line indented SQL**, **atomic `Transaction = true`**, **column-name output transforms**, AND **100% backward compatibility with classic extDB3 `.ini` files**.

---

## `[Default]` Section

Sets file-wide defaults (any call section below can override them individually):

```ini
[Default]
Version = 2
Return Mode = Map
Prepared Statement = true
Retries = 2
Null As Empty = false
Strip Chars = ""
Strip Chars Mode = 0
Input SQF Parser = false
```

| Key | Default | Description |
|---|---|---|
| `Version` | `1` | Template schema version (`1` or `2`). |
| `Return Mode` | `Array` | Default native row format: `Map` (SQF `HashMap` keyed by column name) or `Array` (indexed array). |
| `Prepared Statement` | `true` | Uses real MariaDB `MYSQL_STMT` prepared statements (strongly recommended). |
| `Retries` *(alias: `Number of Retrys`)* | `1` | Automatic retry count on transient server disconnect or InnoDB deadlock (`ER_LOCK_DEADLOCK`). |
| `Null As Empty` | `false` | When `true`, turns SQL `NULL` into `""` instead of `objNull` when output transforms apply. |
| `Strip Chars` | *(empty)* | Optional characters checked by the `strip` transform. |
| `Strip Chars Mode` | `0` | `0` = strip silently, `1` = strip + log warning, `2` = reject query with error + log warning. |
| `Input SQF Parser` | `false` | Legacy string mode only: parses `"callname:[arg1,arg2]"` as an SQF array instead of splitting on `:`. |

---

## Modern Call Sections (Recommended)

### Single Query with `:named` Parameters & Indented Multi-Line SQL

Indent continuation lines with spaces or tabs—even if the continuation contains `=`, the native INI parser joins them cleanly:

```ini
[getPlayer]
SQL = SELECT id, steamid, name, aliases, cash, bank, gear, admin, banned, alive, position, last_seen
    FROM players
    WHERE steamid = :steamid
Return Mode = Map
Output = aliases-sqf, gear-sqf, position-sqf, admin-bool, banned-bool, alive-bool
```

### Insert / Upsert Returning `AUTO_INCREMENT` ID

```ini
[insertVehicle]
SQL = INSERT INTO vehicles (owner_pid, classname, side, plate, color, inventory, fuel, damage, active)
    VALUES (:owner_pid, :classname, :side, :plate, :color, :inventory, :fuel, :damage, :active)
Return InsertID = true
```

> In native mode (`dbQuery`), `insertId` is always included in `_meta get "insertId"` (64-bit safe string) and `_meta get "insertIdNum"`. `Return InsertID = true` / `Return InsertID String = true` also enable legacy `[1,[insertId, rows]]` wrapping.

### Atomic Multi-Statement Transaction

Set `Transaction = true` with `SQL1`, `SQL2`, ... (or `SQL1_1`, `SQL2_1`, ...):

```ini
[transferFunds]
Transaction = true
SQL1 = UPDATE players SET bank = bank - :amount WHERE steamid = :from AND bank >= :amount
SQL2 = UPDATE players SET bank = bank + :amount WHERE steamid = :to
```

All statements run sequentially on one pooled connection inside `START TRANSACTION` → `COMMIT`. If any statement fails, MariaDB automatically executes `ROLLBACK`.

### Positional `?` Without `SQL1_INPUTS` Boilerplate

If your query uses `?` and does not need custom input transforms, you can omit `INPUTS` / `SQL1_INPUTS` completely—extDB4 binds array arguments 1-to-1 automatically:

```ini
[getBankBalance]
SQL = SELECT bank FROM players WHERE steamid = ?
```

---

## Classic extDB3 Compatibility Syntax

Existing extDB3 templates continue to work out of the box:

```ini
[legacyGetPlayer]
SQL1_1 = SELECT name, aliases, cash, bank
SQL1_2 = FROM players
SQL1_3 = WHERE steamid = ?
SQL1_INPUTS = 1
Return Mode = Array
Output = 2-sqf
```

Legacy raw SQL mode (`Prepared Statement = false` with `$CUSTOM_1$`, `$CUSTOM_2$`, and `mysql_escape`) is also supported for migration, though prepared statements should be preferred for all new queries.

---

## Input & Output Transforms

Target parameters or columns either **by name** (`gear-sqf`, `payload-json`, `admin-bool`) or **by 1-based index** (`1-string`, `2-sqf`, `3-bool`). Multiple transforms can be chained with `-` (e.g. `1-strip-beguid`).

Specify input transforms with `Inputs = ...` or `SQL1_INPUTS = ...`, and output transforms with `Output = ...` or `SQL1_OUTPUT = ...`.

| Transform | Input Behavior | Output Behavior |
|---|---|---|
| `sqf` *(alias: `parse_sqf`)* | Serializes SQF Array/Map into safe SQF literal string | **Safely parses** SQF data literal string back into native SQF `Array` (never executes code!) |
| `json` | Serializes native SQF Array/Map/Scalar/Bool into RFC 8259 JSON string | Keeps JSON string verbatim |
| `bool` | Converts bool/number/`"true"`/`"1"` → `TINYINT` `0`/`1` | Converts `0`/`1`/`"true"` → native SQF `true`/`false` |
| `null` | Converts empty string `""` / nil → SQL `NULL` | Preserves SQL `NULL` as `objNull` |
| `time` *(alias: `datetime`)* | Parses `[Y,M,D,H,M,S]` or `"YYYY-MM-DD HH:MM:SS"` → `MYSQL_TIME` | *(Automatic for `DATE`/`TIME`/`DATETIME`/`TIMESTAMP` columns)* |
| `beguid` | Converts SteamID64 string → 32-char BattlEye GUID (MD5) | Converts SteamID64 column → 32-char BattlEye GUID |
| `int` *(alias: `bigint`)* | Coerces input to 64-bit integer | Coerces output to integer (or string if `> 16,777,216`) |
| `number` *(aliases: `double`, `float`)* | Coerces input to `DOUBLE` | Coerces output to SQF `Scalar` |
| `string` | Wraps with `"` in legacy mode / forces string | Forces value to SQF `String` (e.g. keep numeric IDs as strings) |
| `string2` | Wraps with `'` in legacy mode | Forces string |
| `strip` | Strips `Strip Chars` (respects `Strip Chars Mode`) | Strips `Strip Chars` (respects `Strip Chars Mode`) |
| `add_escape_quotes` | Replaces `"` with `""` | Replaces `"` with `""` |
| `remove_escape_quotes` | Replaces `""` with `"` | Replaces `""` with `"` |
| `remove_quotes` | Removes `"` and `'` | — |
| `mysql_escape` | Escapes via `mysql_real_escape_string` (raw non-prepared mode only) | — |
