-- Run from tools/cinematic-ad with a stock Lua 5.4 interpreter, without the game.
-- Only the test chunk exposes the private scheduler. Never open the real audio pipe.
local dir = "E33_CinematicAD/Scripts/"
local manifest = dofile(dir .. "manifest.lua")
local clips, cues, sounds = 0, 0, {}
local function count(t)
    local n = 0
    for _ in pairs(t) do n = n + 1 end
    return n
end
for key, clip in pairs(manifest.sequences) do
    clips = clips + 1
    assert(manifest.resolve(key) == key)
    local last = -math.huge
    for _, cue in ipairs(clip.cues) do
        assert(cue.t >= last and cue.dur > 0 and cue.text:find("%S"))
        assert(cue.file:match("^audio/[%w_/%-]+%.ogg$") and not cue.file:find("//"))
        sounds[cue.file] = true
        last = cue.t
        cues = cues + 1
    end
    for _, block in ipairs(clip.freezes or {}) do
        assert(block.t >= 0 and #block.cues > 0)
        for _, i in ipairs(block.cues) do assert(clip.cues[i], "Missing cue in pause") end
    end
end
assert(clips == 79 and cues == 2000 and count(sounds) == 1996)
assert(not manifest.resolve("Unrelated_Test_Cinematic"))

local source = assert(io.open(dir .. "main.lua", "r"))
local body = source:read("a")
source:close()
local function simulate(missing)
    local commands = {}
    local pipe = { flush = function() return true end, close = function() end }
    function pipe:write(cmd)
        if self.broken and cmd:match("^PLAY ") then return nil, "disconnected" end
        commands[#commands+1] = cmd
        return self
    end
    local env = setmetatable({
        print = function() end,
        require = function() return nil end,
        dofile = function(path) return dofile(dir .. path:match("([^\\]+)$")) end,
        io = {open = function(name, mode)
            if mode == "w" then
                assert(name == [[\\.\pipe\e33_ad_audio]])
                if not pipe.off then return pipe end
            elseif mode == "rb" and not name:find(missing or "never-missing", 1, true) then
                return { close = function() end }
            end
        end},
        LoopInGameThreadWithDelay = function(_, f) assert(type(f)=="function") end,
        StaticFindObject = function() return nil end,
        FindFirstOf = function() return nil end,
        FindAllOf = function() return {} end,
    }, {__index = _G})
    local run = assert(load(body .. [[
return {state=State, due=fire_due_cues, reset=reset_state_fields, stop=end_member,
        cfg=config, sound=AudioClient, frozen=tick_frozen, start=start_sequence}
]], "@test/Scripts/main.lua", "t", env))
    return run(), commands, pipe
end
assert(simulate("e33_ad_player.exe")==nil)
assert(simulate("cue_001.ogg")==nil)
local api, commands, pipe = simulate()
local state = api.state
local pauses, plays = 0, 0
local player = {
    IsValid = function() return true end,
    GetAddress = function() return 42 end,
    GetCurrentTime = function() return 2 end,
    Pause = function() pauses = pauses + 1 end,
    Play = function() plays = plays + 1 end,
}
local function begin()
    api.reset()
    state.mode, state.player, state.raw_name, state.full_name = "PLAYING", player, "test", "test"
    state.entry = { cues = {
        {file="audio/test/first.ogg", t=1, dur=1},
        {file="audio/test/second.ogg", t=2, dur=1},
    }, freezes={{t=2, cues={2}}} }
    state.frozen_cue_set[2] = true
end
begin()
api.due(0)
assert(#commands==0)
api.due(1.25)
assert(#commands==3 and commands[3]:match('first%.ogg" 1%.000 250'))
api.due(1.4)
assert(#commands==3)
api.due(2)
assert(state.mode=="FROZEN" and pauses==1 and commands[#commands]:find("second.ogg",1,true))
api.stop("skip")
assert(plays==1 and commands[#commands]=="STOP_ALL\n" and state.freeze_state==nil)
local after_skip=#commands
begin()
api.due(10)
assert(#commands==after_skip and pauses==1)
api.cfg.extended_mode=false
begin()
api.due(2)
assert(commands[#commands]:find("second.ogg",1,true) and pauses==1)
api.cfg.extended_mode=true
begin()
pipe.broken=true
api.due(2)
assert(state.mode=="PLAYING" and plays==2 and not api.sound.pipe)
begin()
pipe.off=true
api.sound.last_connect_try=-10
api.due(2)
assert(pauses==2 and state.mode=="PLAYING")
-- A camera handover can reuse the same sequence object. A timer from an
-- earlier scene must not advance a new description.
pipe.off, pipe.broken = false, false
api.sound.last_connect_try = -10
begin()
api.due(2)
assert(state.mode=="FROZEN")
state.instance_id=state.instance_id+1
api.frozen()
assert(state.mode~="FROZEN" and state.freeze_state==nil)
-- Offline replay: no subtitles or media available, no early or repeated cues.
api.cfg.extended_mode = false
for _,clip in pairs(manifest.sequences) do
    begin()
    state.entry = clip
    for _,cue in ipairs(clip.cues) do
        api.due(cue.t)
        local sent = #commands
        api.due(cue.t)
        assert(#commands==sent)
    end
    for i in ipairs(clip.cues) do assert(state.fired[i]) end
end
print("79 scenes, 2000 cues, 1996 recordings. Timing, skip, overlap, missing files and pipe failure passed.")
