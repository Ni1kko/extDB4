# Legacy extDB3 / extDB4 v1 Compatibility

If you are migrating an existing Altis Life, Exile, or custom mission from extDB3 or extDB4 v1, you can migrate incrementally: all legacy extDB4 string commands remain available and bug-fixed alongside the new native API.

---

## Legacy Command Reference

| Legacy Command | Equivalent Modern Native Command |
|---|---|
| `_proto databaseQuery _sql` | `_proto dbQuery _sql` *(returns native `[ok, rows, meta]` instead of `"[1,[...]]"`)* |
| `_proto databaseQueryNew _sql` | `_proto dbQuery _sql` |
| `_proto databaseFireAndForget _sql` | `_proto dbExecute _sql` |
| `_proto databaseAsyncQuery _sql` | `_proto dbAsync [_sql, [], _callback]` or `_proto dbAsyncQuery _sql` |
| `getDatabaseSinglePartMessage _id` | `dbFetch _id` *(single-shot, no 10 KB cap)* |
| `getDatabaseMultiPartMessage _id` | *(Not needed — native API has no multipart limit)* |

---

## Converting an Altis Life `DB_fnc_asyncCall`

### Old extDB3 Pattern (10 KB Limit + `call compile` Risk)
```sqf
private _key = "extDB3" callExtension format ["2:%1:%2", _protocol, _query];
_key = (call compile _key) select 1;
private _result = "";
waitUntil {
    _result = "extDB3" callExtension format ["4:%1", _key];
    _result != "[3]"
};
if (_result == "[5]") then {
    _result = "";
    while { true } do {
        private _pipe = "extDB3" callExtension format ["5:%1", _key];
        if (_pipe == "") exitWith {};
        _result = _result + _pipe;
    };
};
_result = call compile _result; // Dangerous if DB string contains SQF!
```

### Modern extDB4 Replacement (5 Lines, Unlimited Size, Zero `call compile`)
```sqf
private _ticket = _protocol dbAsyncQuery [_query, _params];
waitUntil { dbIsReady _ticket };
private _res = dbFetch _ticket;
if !(_res param [0, false]) exitWith { diag_log (_res param [1, "DB Error"]); [] };
_res param [1, []]
```

Or even better—eliminate the scheduled `spawn` / `waitUntil` completely using `dbAsync` with a main-thread callback:

```sqf
_protocol dbAsync [_query, _params, {
    params ["_ok", "_rows", "_meta"];
    if (!_ok) exitWith { diag_log format ["DB Error: %1", _rows]; };
    // Use _rows directly as native SQF Arrays/HashMaps!
}];
```

---

## Legacy `sql_custom.ini` Files

Your existing extDB3 `sql_custom.ini` files (`Version = 1`, `SQL1_1`, `SQL1_2`, `SQL1_INPUTS = 1, 2-strip`, `OUTPUT = 1-string, 2-bool`) work directly in extDB4 v2. You can gradually convert hot queries to `:named` parameters, `Return Mode = Map`, and `col-sqf` transforms at your own pace.
