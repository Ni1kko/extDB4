class CfgPatches
{
    class extDB4
    {
        name = "extDB4 Native Database Engine";
        author = "Fallox Labs";
        url = "https://github.com/Ni1kko/extDB4";
        units[] = {};
        weapons[] = {};
        requiredVersion = 2.10;
        requiredAddons[] = { "Intercept_Core" };
        version = 2.0;
    };
};

class Intercept
{
    class ExternalDatabase
    {
        class extDB4
        {
            pluginName = "extDB4";
        };
    };
};

class CfgFunctions
{
    class ExtDB4
    {
        class Root
        {
            file = "\extDB4";
            class preInit { preInit = 1; };
        };
    };
};
