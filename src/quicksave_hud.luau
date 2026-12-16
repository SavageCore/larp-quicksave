--!strict
-- quicksave_hud.luau — toast UI for the Quicksave VISE plugin.
-- The plugin emits "quicksave:toast" host events; this script shows each
-- one as a native toast. Needs vise-luau + the GameUI bridge. Without them
-- it stays quiet and the plugin falls back to vise.log lines.

local last_id: number? = nil
local pending: string? = nil

local function toast(text: string)
    if type(vise.gameui) ~= "table" then
        vise.log("quicksave hud: no gameui bridge")
        return
    end
    if not vise.gameui.available() then
        vise.log("quicksave hud: " .. tostring(vise.gameui.status()))
        return
    end
    if last_id ~= nil then
        pcall(vise.gameui.cancel, last_id)
        last_id = nil
    end
    local secs = 4
    if text == "Saving..." then
        secs = 15 -- the engine may take a while before the confirm lands
    end
    local id, why = vise.gameui.notice("toast", "Quick save", text, nil, secs)
    if type(id) == "number" then
        last_id = id
    else
        vise.log("quicksave hud: notice refused: " .. tostring(why))
    end
end

vise.events.on("quicksave:toast", function(data: any)
    local text = "Quick saved"
    if type(data) == "table" then
        local t = (data :: any).text
        if type(t) == "string" and #t > 0 then
            text = t
        end
    elseif type(data) == "string" and #data > 0 then
        text = data
    end
    pending = text
end)

-- GameUI calls belong on the script tick thread, not script load.
vise.on_tick(function(_dt)
    if pending ~= nil then
        toast(pending)
        pending = nil
    end
end)

vise.on_unload(function(_reason: string)
    if last_id ~= nil and type(vise.gameui) == "table" then
        pcall(vise.gameui.cancel, last_id)
        last_id = nil
    end
end)
