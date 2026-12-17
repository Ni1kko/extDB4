/*

	Filename: 	initServer.sqf
	Project: 	extDB4
	Author:		Fallox Labs
	Web:		https://github.com/Ni1kko/extDB4

*/

[] spawn {
    waitUntil { missionNamespace getVariable ["ExtDB4_var_isReady", false] };

    private _sqlOk = ["ExtDB_Profile1", "SQL", "TEXT2", "sql"] call ExtDB4_fnc_setupConnection;
    private _customOk = ["ExtDB_Profile1", "SQL_CUSTOM", "example.ini", "custom"] call ExtDB4_fnc_setupConnection;

    if (!_sqlOk || !_customOk) exitWith {
        diag_log "[extDB4 Demo] Connection setup failed — verify extdb4-conf.ini and MariaDB server.";
    };

    private _customProto = ["custom", "protocolname"] call ExtDB4_fnc_getProtocolKey;
    private _sqlProto = ["sql", "protocolname"] call ExtDB4_fnc_getProtocolKey;

    diag_log format ["[extDB4 Demo] Connected! Version=%1 Ping=%2 Stats=%3",
        getDatabaseVersion,
        dbPing "ExtDB_Profile1",
        dbStats "ExtDB_Profile1"
    ];

    private _uid = "76561199242507277";

    // Native SQL_CUSTOM named-parameter query returning SQF HashMap rows
    private _res = _customProto dbQuery ["getPlayer", createHashMapFromArray [["steamid", _uid]]];
    _res params [["_ok", false], ["_rows", []], ["_meta", createHashMap]];

    if (_ok && { count _rows > 0 }) then {
        private _playerRow = _rows select 0;
        systemChat format [
            "[extDB4] Loaded %1 | Cash: %2 | Bank: %3 | Admin: %4 | Aliases: %5 (in %6ms)",
            _playerRow get "name",
            _playerRow get "cash",
            _playerRow get "bank",
            _playerRow get "admin",
            _playerRow get "aliases",
            _meta get "durationMs"
        ];
    };

    // Non-blocking async query with native SQF callback (zero waitUntil, zero 10KB cap)
    _customProto dbAsync [
        "getPlayer",
        createHashMapFromArray [["steamid", _uid]],
        {
            params ["_cbOk", "_cbRows", "_cbMeta", "_tag"];
            if (_cbOk) then {
                systemChat format ["[extDB4 Async:%1] Rows=%2 Duration=%3ms", _tag, count _cbRows, _cbMeta get "durationMs"];
            } else {
                diag_log format ["[extDB4 Async:%1] Error: %2", _tag, _cbRows];
            };
        },
        "StartupCheck"
    ];

    // Direct parameterized SQL prepared statement
    private _direct = _sqlProto dbQueryMap ["SELECT steamid, name, cash, bank FROM players WHERE steamid = ?", [_uid]];
    diag_log format ["[extDB4 Demo] Direct prepared SQL: %1", _direct];
};
