/*

	Filename: 	asyncRequest.sqf
	Project: 	extDB4
	Author:		Fallox Labs
	Web:		https://github.com/Ni1kko/extDB4

*/

params [
    ["_query", "", ["", []]],
    ["_profileKey", "", [""]],
    ["_asMap", false, [false]],
    ["_callback", {}, [{}]],
    ["_context", nil]
];

if (_profileKey isEqualTo "") exitWith { [] };
private _protocol = [_profileKey, "protocolname"] call ExtDB4_fnc_getProtocolKey;
if (_protocol isEqualTo "") exitWith { [] };

if !(_callback isEqualTo {}) exitWith {
    private _sql = if (_query isEqualType []) then { _query select 0 } else { _query };
    private _params = if (_query isEqualType [] && { count _query > 1 }) then { _query select 1 } else { [] };
    private _payload = if (isNil "_context") then {
        [_sql, _params, _callback]
    } else {
        [_sql, _params, _callback, _context]
    };
    if (_asMap) then {
        _protocol dbAsyncMap _payload
    } else {
        _protocol dbAsync _payload
    }
};

private _ticketPayload = if (_query isEqualType []) then {
    [_query select 0, _query param [1, []], _asMap]
} else {
    [_query, [], _asMap]
};

private _ticket = _protocol dbAsyncQuery _ticketPayload;
if (_ticket isEqualTo "") exitWith { [] };

waitUntil { dbIsReady _ticket };

private _res = dbFetch _ticket;
if !(_res param [0, false]) exitWith {
    [format ["Async query error: %1", _res param [1, "Unknown error"]]] call ExtDB4_fnc_log;
    []
};

_res param [1, []]
