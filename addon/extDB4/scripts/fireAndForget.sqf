/*

	Filename: 	fireAndForget.sqf
	Project: 	extDB4
	Author:		Fallox Labs
	Web:		https://github.com/Ni1kko/extDB4

*/

params [
    ["_query", "", ["", []]],
    ["_profileKey", "", [""]]
];

if (_profileKey isEqualTo "") exitWith { false };
private _protocol = [_profileKey, "protocolname"] call ExtDB4_fnc_getProtocolKey;
if (_protocol isEqualTo "") exitWith { false };

_protocol dbExecute _query
