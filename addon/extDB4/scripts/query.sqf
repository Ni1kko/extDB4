/*

	Filename: 	query.sqf
	Project: 	extDB4
	Author:		Fallox Labs
	Web:		https://github.com/Ni1kko/extDB4

*/

params [
    ["_query", "", ["", []]],
    ["_profileKey", "", [""]],
    ["_asMap", false, [false]]
];

if (_profileKey isEqualTo "") exitWith { [false, "Missing profile key"] };
private _protocol = [_profileKey, "protocolname"] call ExtDB4_fnc_getProtocolKey;
if (_protocol isEqualTo "") exitWith { [false, "Profile not connected"] };

if (_asMap) exitWith {
    _protocol dbQueryMap _query
};

_protocol dbQuery _query
