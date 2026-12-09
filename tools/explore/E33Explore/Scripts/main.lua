-- E33Explore: a throwaway UE4SS Lua script for mapping the game's menus. Not shipped.
-- Output goes to ue4ss\UE4SS.log, every line prefixed with [E33Explore].
--
-- What it logs:
--   * each new UserWidget class the first time one is created (which menus exist)
--   * every focus change: the focused widget, its class, its owning user widget, and the
--     visible text under it (whether keyboard or controller moved the focus)
--   * every hover change on buttons (some UIs drive controller navigation through hover)
--   * Ctrl+Shift+D: all visible text in every on-screen user widget
--   * once, at the main menu: UE4SS's C++ header SDK and a .usmap (see the end of this file)

local TAG = "[E33Explore] "
local function log(msg) print(TAG .. msg .. "\n") end

local function safe(fn, ...)
    local ok, result = pcall(fn, ...)
    if ok then return result end
    return nil
end

local function valid(obj)
    return obj ~= nil and safe(function() return obj:IsValid() end) == true
end

local function class_name(obj)
    return safe(function() return obj:GetClass():GetFName():ToString() end) or "?"
end

local function full_name(obj)
    return safe(function() return obj:GetFullName() end) or "?"
end

-- Text of a single widget if it is a text-bearing one.
local function own_text(w)
    local t = safe(function() return w.Text:ToString() end)
    if t and t ~= "" then return t end
    return nil
end

-- Depth-first walk collecting visible text under a widget, in tree (usually reading) order.
local function collect_text(w, out, depth)
    if depth > 40 or not valid(w) then return end
    if safe(function() return w:IsVisible() end) == false then return end
    local t = own_text(w)
    if t then out[#out + 1] = t end
    -- A UserWidget's children live in its WidgetTree.
    local root = safe(function() return w.WidgetTree.RootWidget end)
    if valid(root) then collect_text(root, out, depth + 1) end
    -- Panels expose their children by index.
    local n = safe(function() return w:GetChildrenCount() end)
    if n and n > 0 then
        for i = 0, n - 1 do
            collect_text(safe(function() return w:GetChildAt(i) end), out, depth + 1)
        end
    end
    -- Content widgets (Border, Button, SizeBox...) have a single child.
    local c = safe(function() return w:GetContent() end)
    if valid(c) then collect_text(c, out, depth + 1) end
end

local function text_under(w)
    local parts = {}
    collect_text(w, parts, 0)
    return table.concat(parts, " | ")
end

-- The nearest enclosing UserWidget: Outer chain is WidgetTree -> UserWidget.
local function owner_widget(w)
    local o = safe(function() return w:GetOuter() end)
    for _ = 1, 6 do
        if not valid(o) then return nil end
        local cn = class_name(o)
        if cn ~= "WidgetTree" then return o end
        o = safe(function() return o:GetOuter() end)
    end
    return nil
end

local function describe(w)
    local owner = owner_widget(w)
    return string.format("%s (%s) owner=%s (%s) text=[%s]",
        full_name(w), class_name(w),
        owner and full_name(owner) or "-", owner and class_name(owner) or "-",
        text_under(w))
end

---------------------------------------------------------------------------------------------
-- New widget classes.
local seen_classes = {}
NotifyOnNewObject("/Script/UMG.UserWidget", function(obj)
    local cn = class_name(obj)
    if not seen_classes[cn] then
        seen_classes[cn] = true
        log("new widget class: " .. cn .. "  " .. full_name(obj))
    end
end)

---------------------------------------------------------------------------------------------
-- Focus and hover polling, every 250 ms ON THE GAME THREAD.
-- Do not go back to LoopAsync + ExecuteInGameThread: LoopAsync runs on its own thread, and
-- handing closures between that thread and the game thread corrupted UE4SS's Lua state and
-- crashed the game three times (2026-12-07; crash dumps all inside UE4SS's Lua VM).
local last_focus, last_hover = nil, nil

local function is_default_object(w)
    local n = full_name(w)
    return n:find("Default__", 1, true) ~= nil
end

local function poll()
    local focused, hovered = nil, nil
    local widgets = FindAllOf("Widget") or {}
    for _, w in ipairs(widgets) do
        if valid(w) and not is_default_object(w) then
            if not focused and safe(function() return w:HasAnyUserFocus() end) == true then
                focused = w
            end
            if not hovered and safe(function() return w:IsHovered() end) == true then
                local cn = class_name(w)
                if cn:find("Button") then hovered = w end
            end
            if focused and hovered then break end
        end
    end
    local fname = focused and full_name(focused) or nil
    if fname ~= last_focus then
        last_focus = fname
        log("FOCUS -> " .. (focused and describe(focused) or "(none)"))
    end
    local hname = hovered and full_name(hovered) or nil
    if hname ~= last_hover then
        last_hover = hname
        if hovered then log("HOVER -> " .. describe(hovered)) end
    end
end

local poll_errors = 0
LoopInGameThreadWithDelay(250, function()
    local ok, err = pcall(poll)
    if not ok then
        poll_errors = poll_errors + 1
        if poll_errors <= 5 then log("poll error: " .. tostring(err)) end
    end
end)

---------------------------------------------------------------------------------------------
-- Screen dump: every on-screen user widget and its text. Runs on the game thread already
-- (key binds are dispatched there), so no ExecuteInGameThread.
local function screen_dump()
    log("==== screen dump ====")
    for _, w in ipairs(FindAllOf("UserWidget") or {}) do
        if valid(w) and not is_default_object(w) and safe(function() return w:IsInViewport() end) == true then
            log(string.format("%s (%s) text=[%s]", full_name(w), class_name(w), text_under(w)))
        end
    end
    log("==== end dump ====")
end

-- Ctrl+Shift+D (F10 belongs to UE4SS's ConsoleEnabler).
RegisterKeyBind(Key.D, { ModifierKey.CONTROL, ModifierKey.SHIFT }, function()
    local ok, err = pcall(screen_dump)
    if not ok then log("screen dump error: " .. tostring(err)) end
end)

---------------------------------------------------------------------------------------------
-- One-time class dump. Fifteen seconds after the main menu first appears, ask UE4SS for its
-- C++ header SDK (all classes, Blueprint ones included, with offsets) and a .usmap. A flag file
-- stops it repeating on later launches; delete the flag to dump again after a game update.
local FLAG = "ue4ss/Mods/E33Explore/dump_done.txt"
local function file_exists(p)
    local f = io.open(p, "r")
    if f then f:close() return true end
    return false
end

---------------------------------------------------------------------------------------------
-- Focus hooks. The game moves focus through its own BP_UINavigationComponent rather than Slate
-- focus, and many buttons are CommonUI (WBP_BaseButton : UCommonButtonBase). Hook both and log
-- what each call carries. Class paths are resolved at runtime from a live instance, because
-- RegisterHook needs the Blueprint's full asset path.
local hooked = {}

local function param_object(p)
    local v = safe(function() return p:get() end)
    if v == nil then return nil end
    -- TScriptInterface params may come back as the object or as a struct holding it.
    if valid(v) then return v end
    local o = safe(function() return v.ObjectPointer end) or safe(function() return v:GetObject() end)
    if valid(o) then return o end
    return nil
end

local function hook_function(class_obj_name, fn_name, describe_args)
    local inst = FindFirstOf(class_obj_name)
    if not valid(inst) then return false end
    local cls_path = safe(function() return inst:GetClass():GetPathName() end)
    if not cls_path then return false end
    local path = cls_path .. ":" .. fn_name
    if hooked[path] then return true end
    local ok, err = pcall(RegisterHook, path, function(self, ...)
        local args = { ... }
        local msg = fn_name .. " on " .. full_name(self:get())
        local ok2, extra = pcall(describe_args, args)
        log("HOOK " .. msg .. (ok2 and extra or (" (describe error: " .. tostring(extra) .. ")")))
    end)
    hooked[path] = ok
    log((ok and "hooked " or ("hook failed (" .. tostring(err) .. ") ")) .. path)
    return ok
end

local function element_arg(args)
    local o = args[1] and param_object(args[1])
    if not o then return " element=?" end
    return " element=" .. describe(o)
end

local function self_only(args) return "" end

local function install_focus_hooks()
    hook_function("BP_UINavigationComponent_C", "FocusNavigableElement", element_arg)
    hook_function("BP_UINavigationComponent_C", "UnfocusNavigableElement", element_arg)
    hook_function("BP_UINavigationComponent_C", "ActivateNavigationElement", element_arg)
    hook_function("WBP_BaseButton_C", "BP_OnFocusReceived", self_only)
    hook_function("WBP_BaseButton_C", "BP_OnHovered", self_only)
    hook_function("WBP_BaseButton_C", "BP_OnSelected", self_only)
end

-- Ctrl+Shift+H: (re)try installing hooks, e.g. after reaching a new screen.
RegisterKeyBind(Key.H, { ModifierKey.CONTROL, ModifierKey.SHIFT }, function()
    local ok, err = pcall(install_focus_hooks)
    if not ok then log("install hooks error: " .. tostring(err)) end
end)

local hooks_scheduled = false
NotifyOnNewObject("/Script/UMG.UserWidget", function(obj)
    if hooks_scheduled or class_name(obj) ~= "WBP_MM_MainMenu_C" then return end
    hooks_scheduled = true
    ExecuteInGameThreadWithDelay(5000, function()
        local ok, err = pcall(install_focus_hooks)
        if not ok then log("install hooks error: " .. tostring(err)) end
    end)
end)

local dump_scheduled = false
NotifyOnNewObject("/Script/UMG.UserWidget", function(obj)
    if dump_scheduled or file_exists(FLAG) then return end
    if class_name(obj) ~= "WBP_MM_MainMenu_C" then return end
    dump_scheduled = true
    log("main menu seen; class dump in 15 s")
    ExecuteInGameThreadWithDelay(15000, function()
        log("GenerateSDK starting")
        local ok, err = pcall(GenerateSDK)
        log("GenerateSDK " .. (ok and "finished" or ("failed: " .. tostring(err))))
        ok, err = pcall(DumpUSMAP)
        log("DumpUSMAP " .. (ok and "finished" or ("failed: " .. tostring(err))))
        local f = io.open(FLAG, "w")
        if f then f:write("delete me to dump again\n") f:close() end
    end)
end)

log("loaded")
