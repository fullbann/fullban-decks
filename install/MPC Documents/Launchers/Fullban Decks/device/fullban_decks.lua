-- Fullban Decks - Made by Fullban - built with Claude
-- A controller script with no controller: the MPC runs it at every start (Enhancements > Unverified Controller Scripts on).
-- It loads fullban_decks.so (next to this file) into the running MPC. Nothing restarts. The add-in does nothing until Decks is opened.
local function here()
    if debug and debug.getinfo then
        local s = debug.getinfo(1, "S").source
        if s and s:sub(1, 1) == "@" then local d = s:sub(2):match("(.*/)"); if d then return d end end
    end
    return "/nvme/MPC Documents/Devices/Fullban Decks/"
end
local r = "no loadlib"
if package and type(package.loadlib) == "function" then
    local fn, err = package.loadlib(here() .. "fullban_decks.so", "fullban_decks_start")
    if type(fn) == "function" then local ok, e = pcall(fn); r = ok and "in" or ("error " .. tostring(e)) else r = "not loaded: " .. tostring(err) end
end
if print then pcall(print, "[fullban-decks] " .. tostring(r)) end
if fullban_decks ~= nil then
    function fullban_decks.OnLoad() end
    function fullban_decks.OnUnload() end
end
return "fullban-decks"
