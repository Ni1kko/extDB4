/*

	Filename: 	log.sqf
	Project: 	extDB4
	Author:		Fallox Labs
	Web:		https://github.com/Ni1kko/extDB4

*/

params [["_message", "", [""]]];
if (_message isEqualTo "") exitWith { false };
diag_log format ["[extDB4] %1", _message];
true
