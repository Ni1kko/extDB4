/*

	Filename: 	getProtocolKey.sqf
	Project: 	extDB4
	Author:		Fallox Labs
	Web:		https://github.com/Ni1kko/extDB4

*/

params [
    ["_profileName", "", [""]],
    ["_keyType", "protocolname", [""]]
];

if (_profileName isEqualTo "lock") exitWith {
    private _lockFn = uiNamespace getVariable ["extdb_var_database_lock", { "" }];
    if (_lockFn isEqualType {}) then { call _lockFn } else { _lockFn }
};

if (_profileName isEqualTo "") exitWith { "" };

private _varName = ["extdb_var_database", _keyType, _profileName] joinString "_";
private _stored = uiNamespace getVariable [_varName, { "" }];
if (_stored isEqualType {}) then { call _stored } else { _stored }
