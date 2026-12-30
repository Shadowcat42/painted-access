-- E33_CinematicAD/Scripts/main.lua
-- Optional UE4SS companion for Clair Obscur: Expedition 33 cinematic audio descriptions.
-- Standalone: no dependency on a particular screen reader or navigation mod.
-- Audited for UE4SS v4.0.0 Experimental (SandFall-Win64-Shipping.exe).

local UEHelpers = nil
pcall(function() UEHelpers = require("UEHelpers") end)

local function get_mod_root()
    local info = debug.getinfo(1, "S")
    local src = info and info.source or ""
    if src:sub(1, 1) == "@" then
        src = src:sub(2)
    end
    local root = src:match("^(.*)[/\\]Scripts[/\\][^/\\]+$")
    return root or "."
end

local MOD_ROOT = get_mod_root()

-- Do not hook the game, slow down a scene or launch anything on a partial install.
local function load_table(name)
    local ok, result = pcall(dofile, MOD_ROOT .. "\\Scripts\\" .. name)
    if ok and type(result) == "table" then return result end
    print("[E33_CinematicAD] Could not load " .. name .. "\n")
end

local config = load_table("config.lua")
if not config or not config.enabled then return end
local manifest = load_table("manifest.lua")
if not manifest or type(manifest.resolve) ~= "function" or not next(manifest.sequences or {}) then return end

local function present(name)
    local file = io.open(MOD_ROOT .. "\\" .. name, "rb")
    if not file then
        print("[E33_CinematicAD] Missing " .. name .. ". Descriptions off.\n")
        return false
    end
    file:close()
    return true
end
if not present("bin\\e33_ad_player.exe") then return end
local checked = {}
for _, clip in pairs(manifest.sequences) do
    for _, cue in ipairs(clip.cues) do
        if not checked[cue.file] then
            if not present(cue.file) then return end
            checked[cue.file] = true
        end
    end
end
if not present("audio\\ui\\extended_on.ogg") or not present("audio\\ui\\extended_off.ogg") then return end
checked = nil

-- ============================================================================
-- Safe UObject helpers
-- ============================================================================
local function is_valid_obj(obj)
    if not obj then return false end
    local ok, v = pcall(function() return obj:IsValid() end)
    return ok and v == true
end

local function obj_addr(obj)
    if not is_valid_obj(obj) then return nil end
    local ok, a = pcall(function() return obj:GetAddress() end)
    return ok and a or nil
end

local function same_obj(a, b)
    if not a or not b then return false end
    local aa, bb = obj_addr(a), obj_addr(b)
    if aa and bb then return aa == bb end
    return a == b
end

-- ============================================================================
-- Diagnostic Sequence Logger (always safe, never throws)
-- ============================================================================
local function log_seq(event_name, detail)
    if not config.debug_log then return end
    pcall(function()
        local path = MOD_ROOT .. "\\" .. (config.log_file or "e33_ad_sequences.log")
        local f = io.open(path, "a")
        if f then
            local ts = os.date("%Y-%m-%d %H:%M:%S")
            f:write(string.format("[%s] %-14s | %s\n", ts, tostring(event_name), tostring(detail or "")))
            f:close()
        end
    end)
end

local function log_console(msg)
    pcall(function()
        print("[E33_CinematicAD] " .. tostring(msg) .. "\n")
    end)
end

-- ============================================================================
-- Out-of-Process Audio helper (named pipe)
-- ============================================================================
local AudioClient = {
    pipe = nil,
    next_slot = 0,
    last_connect_try = -10.0,
    last_err_log = -60.0,
}

-- No game discovery, shell command or executable launch in the mod.
-- The independent player owns the audio session and listens on its local pipe.
function AudioClient.connect()
    if AudioClient.pipe then return true end
    local now = os.clock()
    if (now - AudioClient.last_connect_try) < 2.0 then
        return false
    end
    AudioClient.last_connect_try = now

    local ok, f = pcall(io.open, config.pipe_name or "\\\\.\\pipe\\e33_ad_audio", "w")
    if ok and f then
        local ready = pcall(function()
            assert(f:write(string.format("SET_VOL %.3f\n", config.volume or 1.0)))
            assert(f:write(string.format("DUCK %.3f\n", config.duck_ratio or 0.65)))
            assert(f:flush())
        end)
        if not ready then
            pcall(function() f:close() end)
            return false
        end
        AudioClient.pipe = f
        log_seq("PIPE_OK", tostring(config.pipe_name))
        return true
    end
    return false
end

function AudioClient.send(cmd)
    if not AudioClient.pipe then
        if not AudioClient.connect() then
            return false
        end
    end
    local ok, err = pcall(function()
        assert(AudioClient.pipe:write(cmd .. "\n"))
        assert(AudioClient.pipe:flush())
    end)
    if not ok then
        pcall(function() AudioClient.pipe:close() end)
        AudioClient.pipe = nil
        local now = os.clock()
        if (now - AudioClient.last_err_log) >= 10.0 then
            AudioClient.last_err_log = now
            log_seq("PIPE_ERR", tostring(err))
        end
        return false
    end
    return true
end

function AudioClient.play(rel_path, vol, offset_ms)
    local slot = AudioClient.next_slot
    AudioClient.next_slot = (AudioClient.next_slot + 1) % (config.max_slots or 8)
    local full_path = MOD_ROOT .. "\\" .. tostring(rel_path):gsub("/", "\\")
    local cmd = string.format('PLAY %d "%s" %.3f %d', slot, full_path, vol or 1.0, math.floor(offset_ms or 0))
    return AudioClient.send(cmd)
end

function AudioClient.pause_all()  AudioClient.send("PAUSE_ALL") end
function AudioClient.resume_all() AudioClient.send("RESUME_ALL") end
function AudioClient.stop_all(reason)
    AudioClient.send("STOP_ALL")
    -- Every narration stop is logged so a cut-off can be traced to its caller.
    log_seq("STOP_ALL", "reason=" .. tostring(reason or "unspecified"))
end
function AudioClient.set_vol(v)   AudioClient.send(string.format("SET_VOL %.3f", v)) end

-- ============================================================================
-- UE5 sequence time and pause helpers
-- ============================================================================
local PauseCache = {
    gs = nil,
    pc = nil,
    last_wt = nil,
    last_wt_wall = 0.0,
}

local function is_world_paused()
    local paused = false
    pcall(function()
        if not is_valid_obj(PauseCache.gs) then
            PauseCache.gs = StaticFindObject("/Script/Engine.Default__GameplayStatics")
        end
        if not is_valid_obj(PauseCache.pc) then
            PauseCache.pc = nil
            local pcs = FindAllOf("PlayerController")
            if pcs then
                for _, pc in ipairs(pcs) do
                    if is_valid_obj(pc) and not tostring(pc:GetFullName()):find("Default__", 1, true) then
                        PauseCache.pc = pc
                        break
                    end
                end
            end
        end
        if is_valid_obj(PauseCache.gs) and is_valid_obj(PauseCache.pc) then
            if PauseCache.gs:IsGamePaused(PauseCache.pc) == true then
                paused = true
                return
            end
            local wt = PauseCache.gs:GetTimeSeconds(PauseCache.pc)
            if type(wt) == "number" and wt > 0 then
                local now = os.clock()
                if PauseCache.last_wt and wt == PauseCache.last_wt then
                    if (now - PauseCache.last_wt_wall) >= ((config.freeze_pause_ms or 150) / 1000.0) then
                        paused = true
                    end
                else
                    PauseCache.last_wt = wt
                    PauseCache.last_wt_wall = now
                end
            end
        elseif UEHelpers then
            local gs = UEHelpers.GetGameplayStatics()
            local world = UEHelpers.GetWorld()
            if is_valid_obj(gs) and is_valid_obj(world) then
                if gs:IsGamePaused(world) == true then
                    paused = true
                end
            end
        end
    end)
    return paused
end

-- Convert an FQualifiedFrameTime (GetCurrentTime / GetStartTime) to seconds.
-- Returns true ONLY when the game's explicit pause flag is set (menu pause),
-- ignoring GetTimeSeconds() stalls caused by our own in-world time dilation.
local function is_game_explicitly_paused()
    local paused = false
    pcall(function()
        if not is_valid_obj(PauseCache.gs) then
            PauseCache.gs = StaticFindObject("/Script/Engine.Default__GameplayStatics")
        end
        if not is_valid_obj(PauseCache.pc) then
            PauseCache.pc = FindFirstOf("PlayerController")
        end
        if is_valid_obj(PauseCache.gs) and is_valid_obj(PauseCache.pc) then
            paused = (PauseCache.gs:IsGamePaused(PauseCache.pc) == true)
        end
    end)
    return paused
end

-- Convert a UE5 FTimespan (Ticks in 100 ns units) or numeric seconds to seconds.
local function timespan_to_s(ts)
    if ts == nil then return nil end
    if type(ts) == "number" then return ts end
    local ticks = nil
    pcall(function() ticks = ts.Ticks end)
    if type(ticks) == "number" then return ticks / 10000000.0 end
    return nil
end

local function qualified_to_s(qft)
    if qft == nil then return nil end
    if type(qft) == "number" then return qft end
    local frame_num, sub_frame, num, den = 0, 0.0, 0, 1
    local ok = pcall(function()
        if qft.Time then
            if qft.Time.FrameNumber then
                frame_num = qft.Time.FrameNumber.Value or 0
            end
            sub_frame = qft.Time.SubFrame or 0.0
        end
        if qft.Rate then
            num = qft.Rate.Numerator or 0
            den = qft.Rate.Denominator or 1
        end
    end)
    if not ok or num <= 0 then return nil end
    return (frame_num + sub_frame) * (den / num)
end

-- Playback-range start. Some sequences (MCS_MyFlower_P2) begin at a non-zero
-- time, and some (MCS_MyFlower_P1) begin before zero, so GetCurrentTime() is
-- not clip time until this start is subtracted.
local function get_sequence_start_s(player)
    local ok, qft = pcall(function() return player:GetStartTime() end)
    if not ok or qft == nil then return nil end
    return qualified_to_s(qft)
end

local function get_sequence_time_s(player)
    local ok, qft = pcall(function() return player:GetCurrentTime() end)
    if not ok or not qft then return nil end
    return qualified_to_s(qft)
end

local function get_sequence_duration_s(player)
    local ok, qft = pcall(function() return player:GetDuration() end)
    if not ok or not qft then return 0.0 end
    local frame_num, num, den = 0, 0, 1
    pcall(function()
        if qft.Time and qft.Time.FrameNumber then
            frame_num = qft.Time.FrameNumber.Value or 0
        end
        if qft.Rate then
            num = qft.Rate.Numerator or 0
            den = qft.Rate.Denominator or 1
        end
    end)
    if num <= 0 then return 0.0 end
    return frame_num * (den / num)
end

local function get_sequence_name(player)
    local ok, seq = pcall(function() return player:GetSequence() end)
    if not ok or not is_valid_obj(seq) then return nil, nil end
    local ok2, full = pcall(function() return seq:GetFullName() end)
    if not ok2 or not full or full == "" then return nil, nil end
    local short = full:match("([^./\\]+)$") or full
    return short, full
end

-- ============================================================================
-- Playback State Machine: IDLE -> PLAYING <-> PAUSED -> WAITING -> PLAYING
-- Multi-sequence clips chain a clip clock across ordered member sequences.
-- ============================================================================
local State = {
    mode = "IDLE",          -- "IDLE" | "PLAYING" | "PAUSED" | "WAITING"
    pause_reason = nil,
    player = nil,
    seq_key = nil,
    raw_name = nil,
    full_name = nil,
    entry = nil,
    last_t = 0.0,           -- last local GetCurrentTime() of the current member
    last_clip = 0.0,
    fired = {},
    last_advance_wall = os.clock(),
    seen_sequences = {},
    member_index = nil,
    member_count = 1,
    member_offset = 0.0,
    offset_mode = "single",
    win_start = 0.0,
    win_end = nil,
    multi = false,
    range_start = 0.0,      -- playback-range start subtracted from GetCurrentTime()
    range_mode = "zero",
    camera_driven = false,
    cam_elapsed = 0.0,
    cam_last_wall = 0.0,
    confirmed = false,
    frozen_cue_set = {},    -- cue_idx -> true if owned by an extended-mode freeze block
    fired_freezes = {},     -- freeze_idx -> true
    freeze_state = nil,     -- active freeze descriptor while mode == "FROZEN"
    freeze_kind = "sequence", -- "sequence" | "mediaplayer" | "inworld"
    freeze_method = "Pause",
    saved_play_rate = 1.0,
    clip_no_freeze = false,   -- runtime per-clip overlap fallback if MediaPlayer not found or clock didn't stop
    frozen_media_players = {},
    frozen_vo_comps = {},
    self_suspending = false,
    self_resuming = false,
    instance_id = 0,          -- monotonic per-sequence-start id; cues/freezes belong strictly to one instance
    offset_unknown = false,   -- true if member idx > 1 has no measured offset and no chain history (stay silent, never replay member 1)
}

local next_instance_id = 0
local ChainHistory = {}       -- clip_key -> { offsets, played, ended_wall, last_index, fired, fired_freezes }
local LastEnded = { addr = nil, name = nil, wall = -100.0 }
local CompletedCameraClips = {}

-- Safety tracker for Path 3 (in-world time dilation): guarantees we NEVER leave the world dilated.
local WorldDilated = {
    active = false,
    saved = 1.0,
    world_name = "",
}

local FreezeDiag = {
    checked = false,          -- Path 1 (LevelSequence) checked
    media_checked = false,    -- Path 2 (MediaPlayer) checked
    inworld_checked = false,  -- Path 3 (In-world time dilation) checked
    method = "Pause",         -- Path 1 primary: MovieSceneSequencePlayer:Pause()/Play(); fallback: SetPlayRate(0)
    can_freeze = true,        -- Path 1 enabled
    media_ok = true,          -- Path 2 enabled
    inworld_ok = true,        -- Path 3 enabled
    pending = nil,
}

local Chain = {
    active = false,
    key = nil,
    entry = nil,
    offsets = {},
    played = {},
    ended_wall = nil,
    last_index = nil,
}

local function clear_chain()
    Chain.active = false
    Chain.key = nil
    Chain.entry = nil
    Chain.offsets = {}
    Chain.played = {}
    Chain.ended_wall = nil
    Chain.last_index = nil
    Chain.fired = nil
    Chain.fired_freezes = nil
end

local function member_index_of(entry, short_name)
    if not entry or not entry.members or not short_name then return nil end
    local low = string.lower(short_name)
    for i, name in ipairs(entry.members) do
        if string.lower(name) == low then return i end
    end
    return nil
end

local function known_offset(entry, i)
    if not entry or not entry.member_offsets or not i then return nil end
    local v = entry.member_offsets[i]
    if type(v) == "number" and v >= 0 then return v end
    return nil
end


local PlayStamp = { name = nil, wall = -100.0 }

local function is_ignored_sequence(full_name)
    if not full_name then return false end
    local f = full_name:gsub("\\", "/")
    if f:find("/Game/Gameplay/", 1, true) ~= nil
        or f:find("/Game/Animations/BattleTurn/", 1, true) ~= nil
        or f:find("/Characters/Enemies/", 1, true) ~= nil then
        return true
    end
    -- Level ambience such as MovingBell_Idle lives under /Game/Levels/.
    -- After Phase 15 those sequences no longer match a clip, but they still
    -- started as unmatched sequences and stopped the cinematic that was playing.
    if f:find("/Game/Levels/", 1, true) ~= nil then
        local short = f:match("([^./]+)%.[^./]+$") or f:match("([^/]+)$") or f
        local key, entry = manifest.resolve(short)
        if key and entry and manifest.is_declared_sequence and manifest.is_declared_sequence(entry, short) then
            return false
        end
        return true
    end
    return false
end

-- Decide the playback-range start for this player.
-- Prefer GetStartTime(). If that is missing, or it reports 0 while the first
-- sample is clearly not near 0, use the first sample when we are within ~1 s of Play.
local function resolve_range_start(player, short_name, raw_t)
    local start = get_sequence_start_s(player)
    local near_play = (PlayStamp.name == short_name) and ((os.clock() - PlayStamp.wall) <= 1.0)
    local raw = raw_t or 0.0
    local suspicious = (raw > 1.0) or (raw < -0.5)
    if start ~= nil then
        if math.abs(start) < 0.05 and suspicious and near_play then
            return raw, "first_sample"
        end
        return start, "getstart"
    end
    if near_play then
        return raw, "first_sample"
    end
    return 0.0, "zero"
end

local function local_time_of(raw_t)
    return (raw_t or 0.0) - (State.range_start or 0.0)
end

local function clip_time_of(local_t)
    return (State.member_offset or 0.0) + (local_t or 0.0)
end

local function cue_in_window(cue)
    if not State.multi and State.offset_mode ~= "sequence" then return true end
    if cue.t < (State.win_start or 0.0) - 0.05 then return false end
    if State.win_end and cue.t >= State.win_end then return false end
    return true
end

local function log_member(event_name, extra)
    log_seq(event_name, string.format(
        "seq=%s clip=%s member=%s/%s offset=%.2f mode=%s clip_time=%.2f local_t=%.2f%s",
        tostring(State.raw_name), tostring(State.seq_key),
        tostring(State.member_index or 1), tostring(State.member_count or 1),
        State.member_offset or 0.0, tostring(State.offset_mode or "single"),
        State.last_clip or 0.0, State.last_t or 0.0,
        extra and (" " .. extra) or ""
    ))
end

local function reset_state_fields()
    State.mode = "IDLE"
    State.pause_reason = nil
    State.player = nil
    State.seq_key = nil
    State.raw_name = nil
    State.full_name = nil
    State.entry = nil
    State.last_t = 0.0
    State.last_clip = 0.0
    State.fired = {}
    State.member_index = nil
    State.member_count = 1
    State.member_offset = 0.0
    State.offset_mode = "single"
    State.win_start = 0.0
    State.win_end = nil
    State.multi = false
    State.camera_driven = false
    State.cam_elapsed = 0.0
    State.confirmed = false
    State.frozen_cue_set = {}
    State.fired_freezes = {}
    State.freeze_state = nil
    State.clip_no_freeze = false
    State.frozen_media_players = {}
    State.frozen_vo_comps = {}
    State.self_suspending = false
    State.self_resuming = false
    State.offset_unknown = false
end

local function transition_idle(reason)
    local was_matched = (State.seq_key ~= nil)
    if State.mode == "FROZEN" then
        AudioClient.stop_all("transition_idle_frozen")
        thaw_sequence(reason)
    end
    if State.mode ~= "IDLE" and State.mode ~= "WAITING" then
        AudioClient.stop_all("transition_idle")
        log_member("STOP", "reason=" .. tostring(reason))
    elseif State.mode == "WAITING" then
        log_seq("CHAIN_END", string.format("clip=%s reason=%s", tostring(Chain.key), tostring(reason)))
    end
    if was_matched then
        clear_chain()
    end
    reset_state_fields()
end

local LastStory = { key = nil }
local restore_world_dilation
local thaw_sequence
local CamWatch
local player_ignored
local ClipLatch = {}


local function end_member(reason)
    if State.mode == "FROZEN" then
        AudioClient.stop_all("end_member_frozen")
        thaw_sequence(reason)
    end
    restore_world_dilation(nil)
    if State.mode == "IDLE" or State.mode == "WAITING" then return end
    if reason == "range_end" and State.raw_name then
        LastEnded.addr = obj_addr(State.player)
        LastEnded.name = State.raw_name
        LastEnded.wall = os.clock()
    end
    if State.camera_driven and State.seq_key then
        CompletedCameraClips[State.seq_key] = true
    end
    if State.seq_key and not State.camera_driven then
        LastStory.key = State.seq_key
        local tok = tostring(obj_addr(State.player)) .. ":" .. tostring(State.raw_name)
        ClipLatch[State.seq_key] = { token = tok, closed = true, reason = reason }
    end
    AudioClient.stop_all("end_member")
    State.freeze_state = nil
    if State.multi and State.member_index and State.seq_key then
        local played = State.last_t or 0.0
        local now = os.clock()
        Chain.played[State.member_index] = math.max(Chain.played[State.member_index] or 0.0, played)
        Chain.ended_wall = now
        Chain.last_index = State.member_index
        Chain.fired = State.fired
        Chain.fired_freezes = State.fired_freezes
        Chain.active = true
        local ch = ChainHistory[State.seq_key]
        if not ch then
            ch = { offsets = {}, played = {} }
            ChainHistory[State.seq_key] = ch
        end
        ch.offsets[State.member_index] = State.member_offset or 0.0
        ch.played[State.member_index] = math.max(ch.played[State.member_index] or 0.0, played)
        ch.ended_wall = now
        ch.last_index = State.member_index
        ch.fired = State.fired
        ch.fired_freezes = State.fired_freezes
        log_member("MEMBER_END", string.format("reason=%s played=%.2f", tostring(reason), played))
        State.mode = "WAITING"
        State.pause_reason = nil
        State.player = nil
        State.offset_unknown = false
        return
    end
    transition_idle(reason)
end

local function transition_pause(reason)
    if State.mode == "PLAYING" then
        AudioClient.pause_all()
        State.mode = "PAUSED"
        State.pause_reason = reason
        log_member("PAUSE", "reason=" .. tostring(reason))
    end
end

local function mark_window_before(clip_t, slack)
    if not State.entry or not State.entry.cues then return end
    for i, cue in ipairs(State.entry.cues) do
        if cue.t < (State.win_start or 0.0) - 0.05 then
            State.fired[i] = true
        elseif cue_in_window(cue) and cue.t < clip_t - (slack or 0.25) then
            State.fired[i] = true
        end
    end
end

local function transition_resume(current_local, reason)
    if State.mode ~= "PAUSED" then return end
    State.pause_reason = nil
    if math.abs(current_local - State.last_t) <= 0.5 then
        AudioClient.resume_all()
        State.mode = "PLAYING"
        State.last_advance_wall = os.clock()
        State.last_clip = clip_time_of(current_local)
        log_member("RESUME", "reason=" .. tostring(reason))
    else
        AudioClient.stop_all("resume_seek")
        -- Resync only this member's window. Earlier members stay finished.
        if State.entry and State.entry.cues then
            for i, cue in ipairs(State.entry.cues) do
                if cue_in_window(cue) then
                    State.fired[i] = nil
                end
            end
        end
        State.last_t = current_local
        State.last_clip = clip_time_of(current_local)
        mark_window_before(State.last_clip, 0.25)
        State.mode = "PLAYING"
        State.last_advance_wall = os.clock()
        log_member("RESUME_SEEK", "reason=" .. tostring(reason))
    end
end

local function compute_member_offset(entry, idx, ch)
    local measured = known_offset(entry, idx)
    if measured ~= nil then
        return measured, "measured", 0.0
    end
    if idx <= 1 then
        return 0.0, "chained", 0.0
    end
    if ch and ch.last_index and ch.last_index < idx then
        local prev = ch.last_index
        local base = ch.offsets[prev] or 0.0
        local played = ch.played[prev] or 0.0
        local gap = 0.0
        if ch.ended_wall then
            local g = os.clock() - ch.ended_wall
            if g > 0.05 and g <= (config.member_gap_s or 20.0) then
                gap = g
            end
        end
        return base + played + gap, "chained", gap
    end
    -- Safety net: never silently fall back to 0.0 for member idx > 1, which would replay member 1's cues.
    return nil, "unknown", 0.0
end


-- ============================================================================
-- Extended Audio Description: Three Freeze Paths + Diagnostics
--   Path 1 (sequence):    LevelSequencePlayer:Pause() -> Play()
--                         (automatic fallback to SetPlayRate(0) if Pause fails)
--   Path 2 (mediaplayer): Active UMediaPlayer:Pause() + LevelSequencePlayer:Pause()
--                         -> MediaPlayer:Play() + LevelSequencePlayer:Play()
--                         (runtime fallback to overlap if no MediaPlayer or clock doesn't stop)
--   Path 3 (inworld):     UGameplayStatics:SetGlobalTimeDilation(0.0001) + pause
--                         active /VO/ UAudioComponents -> restore on thaw/skip/level-change
--                         (gated by config.extended_inworld = true)
-- ============================================================================
local function is_prerender_sequence(short_name, full_name)
    local sn = string.lower(tostring(short_name or ""))
    local fn = string.lower(tostring(full_name or ""))
    return sn:find("prerender", 1, true) ~= nil
        or fn:find("prerender", 1, true) ~= nil
        or sn:find("aliciabirth_p3", 1, true) ~= nil
end

local function find_active_media_players()
    local out = {}
    local ok, list = pcall(FindAllOf, "MediaPlayer")
    if ok and list then
        for _, mp in ipairs(list) do
            if is_valid_obj(mp) then
                local ok_n, fn = pcall(function() return tostring(mp:GetFullName()) end)
                if not (ok_n and fn:find("Default__", 1, true)) then
                    local ok_p, playing = pcall(function() return mp:IsPlaying() end)
                    if ok_p and playing == true then
                        out[#out + 1] = mp
                    end
                end
            end
        end
    end
    return out
end

local function get_media_time_s(mp)
    if not is_valid_obj(mp) then return nil end
    local ok, ts = pcall(function() return mp:GetTime() end)
    if not ok then return nil end
    return timespan_to_s(ts)
end

-- Pause any active native UE5 UAudioComponents playing dialogue (/VO/).
-- E33 uses native UE5 SoundWave/MetaSound audio (no Wwise/AkAudio).
local function pause_active_vo_components()
    local paused_list = {}
    local ok, comps = pcall(FindAllOf, "AudioComponent")
    if ok and comps then
        for _, c in ipairs(comps) do
            if is_valid_obj(c) then
                local ok_p, playing = pcall(function() return c:IsPlaying() end)
                if ok_p and playing == true then
                    local snd_name = ""
                    pcall(function()
                        if is_valid_obj(c.Sound) then snd_name = tostring(c.Sound:GetFullName()) end
                    end)
                    if string.lower(snd_name):find("/vo/", 1, true) then
                        local ok_s = pcall(function() c:SetPaused(true) end)
                        if ok_s then paused_list[#paused_list + 1] = c end
                    end
                end
            end
        end
    end
    return paused_list
end

local function resume_vo_components(list)
    for _, c in ipairs(list or {}) do
        if is_valid_obj(c) then
            pcall(function() c:SetPaused(false) end)
        end
    end
end

local function get_world_name_safe()
    local n = ""
    pcall(function()
        local pc = is_valid_obj(PauseCache.pc) and PauseCache.pc or FindFirstOf("PlayerController")
        if is_valid_obj(pc) then n = pc:K2_GetPawn():GetWorld():GetFullName() or "" end
    end)
    return n
end

-- Guaranteed restore for Path 3 (in-world time dilation). Safe to call repeatedly.
function restore_world_dilation(reason)
    if not WorldDilated.active then return end
    local saved = WorldDilated.saved or 1.0
    if saved < 0.05 then saved = 1.0 end
    pcall(function()
        if not is_valid_obj(PauseCache.gs) then
            PauseCache.gs = StaticFindObject("/Script/Engine.Default__GameplayStatics")
        end
        local pc = is_valid_obj(PauseCache.pc) and PauseCache.pc or FindFirstOf("PlayerController")
        if is_valid_obj(PauseCache.gs) and is_valid_obj(pc) then
            PauseCache.gs:SetGlobalTimeDilation(pc, saved)
        end
    end)
    resume_vo_components(State.frozen_vo_comps)
    State.frozen_vo_comps = {}
    WorldDilated.active = false
    WorldDilated.world_name = ""
    if reason then
        log_seq("DILATION_RESTORE", string.format("dilation=%.2f reason=%s", saved, tostring(reason)))
    end
end

local function current_freeze_kind()
    if State.camera_driven then return "inworld" end
    if is_prerender_sequence(State.raw_name, State.full_name) then return "mediaplayer" end
    return "sequence"
end

local function can_freeze_now()
    if not config.enabled or config.extended_mode == false then return false end
    if State.clip_no_freeze then return false end
    if not State.entry or State.entry.no_freeze then return false end
    if not State.entry.freezes or #State.entry.freezes == 0 then return false end

    local kind = current_freeze_kind()
    if kind == "inworld" then
        if config.extended_inworld == false or FreezeDiag.inworld_ok == false then return false end
        return true
    elseif kind == "mediaplayer" then
        if FreezeDiag.media_ok == false then return false end
        return is_valid_obj(State.player)
    else
        if FreezeDiag.can_freeze == false then return false end
        return is_valid_obj(State.player)
    end
end

local function freeze_in_window(block)
    if not State.multi and State.offset_mode ~= "sequence" then return true end
    if block.t < (State.win_start or 0.0) - 0.05 then return false end
    if State.win_end and block.t >= State.win_end then return false end
    return true
end

local function suspend_for_freeze(kind)
    State.freeze_kind = kind
    local now = os.clock()

    if kind == "inworld" then
        -- Path 3: Global time dilation (0.0001) + pause active /VO/ AudioComponents
        local gs = is_valid_obj(PauseCache.gs) and PauseCache.gs or StaticFindObject("/Script/Engine.Default__GameplayStatics")
        local pc = is_valid_obj(PauseCache.pc) and PauseCache.pc or FindFirstOf("PlayerController")
        if not is_valid_obj(gs) or not is_valid_obj(pc) then
            log_seq("FREEZE_DIAG", "path=inworld stopped=false reason=no_gs_or_pc fallback=overlap")
            State.clip_no_freeze = true
            return false
        end
        PauseCache.gs, PauseCache.pc = gs, pc
        local prev_dil = 1.0
        pcall(function()
            local d = gs:GetGlobalTimeDilation(pc)
            if type(d) == "number" and d >= 0.05 then prev_dil = d end
        end)
        local wt_before = 0.0
        pcall(function() wt_before = gs:GetTimeSeconds(pc) or 0.0 end)
        local ok = pcall(function() gs:SetGlobalTimeDilation(pc, 0.0001) end)
        if not ok then
            log_seq("FREEZE_DIAG", "path=inworld stopped=false reason=SetGlobalTimeDilation_err fallback=overlap")
            State.clip_no_freeze = true
            return false
        end
        WorldDilated.active = true
        WorldDilated.saved = prev_dil
        WorldDilated.world_name = get_world_name_safe()
        State.frozen_vo_comps = pause_active_vo_components()
        State.freeze_method = "SetGlobalTimeDilation"
        if not FreezeDiag.inworld_checked then
            FreezeDiag.pending = {
                kind = "inworld",
                wt_before = wt_before,
                vo_count = #State.frozen_vo_comps,
                wall_before = now,
            }
        end
        return true
    end

    if kind == "mediaplayer" then
        -- Path 2: Pause active UMediaPlayer(s) together with LevelSequencePlayer
        local mps = find_active_media_players()
        if #mps == 0 then
            log_seq("FREEZE_DIAG", string.format(
                "path=mediaplayer found=0 seq=%s fallback=overlap", tostring(State.raw_name)
            ))
            State.clip_no_freeze = true
            return false
        end
        local mp_t_before = get_media_time_s(mps[1])
        local seq_t_before = get_sequence_time_s(State.player) or 0.0
        State.frozen_media_players = mps
        for _, mp in ipairs(mps) do
            pcall(function() mp:Pause() end)
        end
        State.self_suspending = true
        pcall(function() State.player:Pause() end)
        State.self_suspending = false
        State.freeze_method = "MediaPlayer+Pause"
        if not FreezeDiag.media_checked then
            FreezeDiag.pending = {
                kind = "mediaplayer",
                mp = mps[1],
                mp_t_before = mp_t_before,
                seq_t_before = seq_t_before,
                wall_before = now,
            }
        end
        return true
    end

    -- Path 1: Standard LevelSequencePlayer:Pause() (or SetPlayRate0 fallback)
    local player = State.player
    if not is_valid_obj(player) then return false end
    local method = FreezeDiag.method or "Pause"
    local t_before = get_sequence_time_s(player) or 0.0
    local ok = false
    State.self_suspending = true
    if method == "Pause" then
        ok = pcall(function() player:Pause() end)
    else
        pcall(function()
            local r = player:GetPlayRate()
            if type(r) == "number" and r > 0.01 then State.saved_play_rate = r else State.saved_play_rate = 1.0 end
        end)
        ok = pcall(function() player:SetPlayRate(0.0) end)
    end
    State.self_suspending = false
    State.freeze_method = method
    if not FreezeDiag.checked then
        FreezeDiag.pending = {
            kind = "sequence",
            method = method,
            t_before = t_before,
            wall_before = now,
            tried_fallback = (method ~= "Pause"),
        }
    end
    return ok
end

local function resume_from_freeze(skip_play)
    local kind = State.freeze_kind or "sequence"
    if kind == "inworld" then
        restore_world_dilation(nil)
        return true
    end
    if kind == "mediaplayer" then
        if not skip_play then
            for _, mp in ipairs(State.frozen_media_players or {}) do
                if is_valid_obj(mp) then pcall(function() mp:Play() end) end
            end
            if is_valid_obj(State.player) then
                State.self_resuming = true
                pcall(function() State.player:Play() end)
                State.self_resuming = false
            end
        end
        State.frozen_media_players = {}
        return true
    end
    if not skip_play and is_valid_obj(State.player) then
        State.self_resuming = true
        if State.freeze_method == "SetPlayRate0" then
            local rate = State.saved_play_rate or 1.0
            pcall(function() State.player:SetPlayRate(rate) end)
        else
            pcall(function() State.player:Play() end)
        end
        State.self_resuming = false
    end
    return true
end

thaw_sequence = function(reason)
    if State.mode ~= "FROZEN" then
        restore_world_dilation("stray_thaw")
        return
    end
    local fs = State.freeze_state
    local idx = fs and fs.idx or 0
    local elapsed = fs and fs.elapsed or 0.0
    local kind = State.freeze_kind or "sequence"
    log_member("THAW", string.format(
        "freeze=%d elapsed=%.2f path=%s method=%s reason=%s",
        idx, elapsed, kind, tostring(State.freeze_method), tostring(reason)
    ))
    State.freeze_state = nil
    local skip_play = (reason == "cutscene_skipped" or reason == "player_invalid" or tostring(reason):find("^hook_") ~= nil)
    resume_from_freeze(skip_play)
    if not skip_play then
        State.mode = "PLAYING"
        State.pause_reason = nil
        State.last_advance_wall = os.clock()
        if State.camera_driven then
            -- Keep camera-driven clip clock anchored to the frozen clip time (do not count freeze wall time).
            State.cam_last_wall = os.clock()
        end
    end
end

local function enter_freeze(freeze_idx, block)
    if not State.entry or not State.entry.cues then return end
    local gap = config.freeze_gap_s or 0.20
    local tail = config.freeze_tail_s or 0.30
    local sched = {}
    local cur = 0.0
    local cue_ids = {}
    for _, ci in ipairs(block.cues or {}) do
        local cue = State.entry.cues[ci]
        if cue and not State.fired[ci] then
            State.fired[ci] = true
            local d = cue.dur or cue.duration_s or 2.0
            sched[#sched + 1] = { start = cur, file = cue.file, id = cue.id or tostring(ci), dur = d }
            cue_ids[#cue_ids + 1] = cue.id or tostring(ci)
            cur = cur + d + gap
        end
    end
    State.fired_freezes[freeze_idx] = true
    if #sched == 0 then return end
    local total_dur = (cur - gap) + tail

    -- No player: never pause a scene just to wait in silence.
    if not AudioClient.connect() then return end
    local kind = current_freeze_kind()
    if not suspend_for_freeze(kind) then
        -- Runtime fallback to overlap: play first cue live without suspending
        AudioClient.play(sched[1].file, 1.0, 0.0)
        return
    end

    local now = os.clock()
    State.mode = "FROZEN"
    State.pause_reason = nil
    State.freeze_state = {
        instance_id = State.instance_id,
        idx = freeze_idx,
        t = block.t,
        schedule = sched,
        next_pos = 1,
        elapsed = 0.0,
        total_dur = total_dur,
        last_wall = now,
        user_paused = false,
    }
    log_member("FREEZE", string.format(
        "freeze=%d target=%.2f cues=%s dur=%.2f path=%s method=%s",
        freeze_idx, block.t, table.concat(cue_ids, "+"), total_dur, kind, tostring(State.freeze_method)
    ))
    local first = sched[1]
    State.freeze_state.next_pos = 2
    if not AudioClient.play(first.file, 1.0, 0.0) then
        State.clip_no_freeze = true
        thaw_sequence("player_unavailable")
    end
end

local function tick_frozen()
    if State.mode ~= "FROZEN" or not State.freeze_state then
        restore_world_dilation("invalid_frozen_state")
        return
    end
    local fs = State.freeze_state
    if fs.instance_id ~= State.instance_id then
        AudioClient.stop_all("freeze_instance_mismatch")
        thaw_sequence("instance_mismatch")
        return
    end
    local kind = State.freeze_kind or "sequence"
    local now = os.clock()

    -- Safety & cutscene-skip checks per freeze path
    local paused = false
    if kind == "inworld" then
        -- Check level/world change so world is NEVER left dilated across maps
        if WorldDilated.active and WorldDilated.world_name ~= "" then
            local cur_w = get_world_name_safe()
            if cur_w ~= "" and cur_w ~= WorldDilated.world_name then
                AudioClient.stop_all("freeze_level_changed")
                thaw_sequence("level_changed")
                end_member("level_changed")
                return
            end
        end
    else
        if not is_valid_obj(State.player) then
            AudioClient.stop_all("freeze_player_invalid")
            thaw_sequence("player_invalid")
            end_member("cutscene_skipped")
            return
        end
        local ok_p, playing = pcall(function() return State.player:IsPlaying() end)
        local ok_z, is_p    = pcall(function() return State.player:IsPaused() end)
        paused = (ok_z and is_p == true)
        if not (ok_p and playing) and not paused then
            AudioClient.stop_all("freeze_cutscene_skipped")
            thaw_sequence("cutscene_skipped")
            end_member("cutscene_skipped")
            return
        end
    end

    -- Game pause menu check: for in-world dilation, check explicit IsGamePaused() only
    local user_paused_now = (kind == "inworld") and is_game_explicitly_paused() or is_world_paused()
    if user_paused_now then
        if not fs.user_paused then
            fs.user_paused = true
            AudioClient.pause_all()
            log_member("PAUSE", "reason=world_paused_during_freeze")
        end
        fs.last_wall = now
        return
    elseif fs.user_paused then
        fs.user_paused = false
        AudioClient.resume_all()
        fs.last_wall = now
        log_member("RESUME", "reason=world_unpaused_during_freeze")
    end

    -- First-freeze diagnostic checks (after 0.20 s of wall time)
    if FreezeDiag.pending and (now - FreezeDiag.pending.wall_before) >= 0.20 then
        local pd = FreezeDiag.pending
        if pd.kind == "inworld" then
            local wt_after, dil_now = pd.wt_before, 0.0
            pcall(function()
                if is_valid_obj(PauseCache.gs) and is_valid_obj(PauseCache.pc) then
                    wt_after = PauseCache.gs:GetTimeSeconds(PauseCache.pc) or pd.wt_before
                    dil_now = PauseCache.gs:GetGlobalTimeDilation(PauseCache.pc) or 0.0
                end
            end)
            local dt_wt = math.abs(wt_after - pd.wt_before)
            local stopped = (dt_wt < 0.05)
            FreezeDiag.inworld_checked = true
            FreezeDiag.pending = nil
            log_seq("FREEZE_DIAG", string.format(
                "path=inworld method=SetGlobalTimeDilation dilation=%.4f dt_world=%.4f vo_paused=%d stopped=%s clip=%s",
                dil_now, dt_wt, pd.vo_count or 0, tostring(stopped), tostring(State.seq_key)
            ))
            if not stopped then
                FreezeDiag.inworld_ok = false
                State.clip_no_freeze = true
                thaw_sequence("diag_failed")
                return
            end
        elseif pd.kind == "mediaplayer" then
            local mp_t_after = get_media_time_s(pd.mp)
            local seq_t_after = get_sequence_time_s(State.player) or pd.seq_t_before
            local dt_seq = math.abs(seq_t_after - pd.seq_t_before)
            local dt_mp = (mp_t_after and pd.mp_t_before) and math.abs(mp_t_after - pd.mp_t_before) or nil
            local stopped = (dt_mp ~= nil and dt_mp < 0.02) or (dt_mp == nil and dt_seq < 0.02)
            FreezeDiag.media_checked = true
            FreezeDiag.pending = nil
            log_seq("FREEZE_DIAG", string.format(
                "path=mediaplayer media_before=%s media_after=%s dt_media=%s seq_dt=%.4f stopped=%s seq=%s",
                pd.mp_t_before and string.format("%.3f", pd.mp_t_before) or "nil",
                mp_t_after and string.format("%.3f", mp_t_after) or "nil",
                dt_mp and string.format("%.4f", dt_mp) or "nil",
                dt_seq, tostring(stopped), tostring(State.raw_name)
            ))
            if not stopped then
                State.clip_no_freeze = true
                thaw_sequence("media_diag_failed")
                return
            end
        else
            local t_now = get_sequence_time_s(State.player)
            local dt_seq = math.abs((t_now or pd.t_before) - pd.t_before)
            if dt_seq < 0.02 then
                FreezeDiag.checked = true
                FreezeDiag.method = pd.method
                FreezeDiag.pending = nil
                log_seq("FREEZE_DIAG", string.format(
                    "path=sequence method=%s stopped=true dt_seq=%.4f is_paused=%s seq=%s",
                    FreezeDiag.method, dt_seq, tostring(paused), tostring(State.raw_name)
                ))
            elseif not pd.tried_fallback then
                log_seq("FREEZE_DIAG", string.format(
                    "path=sequence method=%s stopped=false dt_seq=%.4f trying=SetPlayRate0 seq=%s",
                    pd.method, dt_seq, tostring(State.raw_name)
                ))
                State.self_suspending = true
                pcall(function()
                    local r = State.player:GetPlayRate()
                    if type(r) == "number" and r > 0.01 then State.saved_play_rate = r else State.saved_play_rate = 1.0 end
                end)
                pcall(function() State.player:SetPlayRate(0.0) end)
                State.self_suspending = false
                State.freeze_method = "SetPlayRate0"
                FreezeDiag.pending = {
                    kind = "sequence",
                    method = "SetPlayRate0",
                    t_before = t_now or 0.0,
                    wall_before = now,
                    tried_fallback = true,
                }
            else
                FreezeDiag.checked = true
                FreezeDiag.can_freeze = false
                FreezeDiag.pending = nil
                log_seq("FREEZE_DIAG", string.format(
                    "path=sequence method=NONE stopped=false dt_seq=%.4f seq=%s fallback=overlap",
                    dt_seq, tostring(State.raw_name)
                ))
                thaw_sequence("diag_failed")
                return
            end
        end
    end

    local dt = now - (fs.last_wall or now)
    if dt < 0 then dt = 0 end
    if dt > 0.5 then dt = 0.5 end
    fs.last_wall = now
    fs.elapsed = fs.elapsed + dt

    while fs.next_pos <= #fs.schedule and fs.elapsed >= fs.schedule[fs.next_pos].start do
        local item = fs.schedule[fs.next_pos]
        fs.next_pos = fs.next_pos + 1
        if not AudioClient.play(item.file, 1.0, 0.0) then
            State.clip_no_freeze = true
            thaw_sequence("player_disconnected")
            return
        end
    end

    if fs.elapsed >= fs.total_dur then
        thaw_sequence("complete")
    end
end


-- Phase 13: one game sequence can contain the end of one compilation clip and
-- the start of the next. `continuations` appends the later clip's cues onto
-- this sequence, retimed into the current clip timeline.
--
--   continuations = {
--     ["SequenceName"] = {
--       { local_from = 99.40, clip = "other_clip", clip_from = 0.0, clip_until = 162.0 },
--     },
--   }
--
-- clip time = member_offset + local_from + (source_time - clip_from)
-- clip_until is exclusive and optional.
local function lookup_sequence_table(tbl, short_name)
    if not tbl or not short_name then return nil end
    local low = string.lower(short_name)
    for name, value in pairs(tbl) do
        if string.lower(name) == low then return value end
    end
    return nil
end

local function copy_array(src)
    local out = {}
    for i, v in ipairs(src or {}) do out[i] = v end
    return out
end

local function apply_continuations(entry, short_name, member_offset)
    local specs = lookup_sequence_table(entry and entry.continuations, short_name)
    if not specs then return entry end
    local cues = copy_array(entry.cues)
    local freezes = copy_array(entry.freezes)
    for _, spec in ipairs(specs) do
        local src = manifest.sequences and manifest.sequences[spec.clip]
        if src and src.cues then
            local clip_from = spec.clip_from or 0.0
            local base = (member_offset or 0.0) + (spec.local_from or 0.0) - clip_from
            local index_map = {}
            for i, cue in ipairs(src.cues) do
                local inside = cue.t >= clip_from - 0.05 and (spec.clip_until == nil or cue.t < spec.clip_until)
                if inside then
                    local nc = {}
                    for k, v in pairs(cue) do nc[k] = v end
                    nc.t = base + cue.t
                    nc.id = tostring(spec.clip) .. "/" .. tostring(cue.id)
                    cues[#cues + 1] = nc
                    index_map[i] = #cues
                end
            end
            for _, blk in ipairs(src.freezes or {}) do
                local inside = blk.t >= clip_from - 0.05 and (spec.clip_until == nil or blk.t < spec.clip_until)
                if inside then
                    local mapped = {}
                    for _, ci in ipairs(blk.cues or {}) do
                        if index_map[ci] then mapped[#mapped + 1] = index_map[ci] end
                    end
                    if #mapped > 0 then
                        freezes[#freezes + 1] = { t = base + blk.t, cues = mapped }
                    end
                end
            end
        end
    end
    local derived = {}
    for k, v in pairs(entry) do derived[k] = v end
    derived.cues = cues
    derived.freezes = freezes
    return derived
end

-- Some game sequences differ from the recorded compilation in the middle.
-- Remap this member's cues without changing cue or pause indices, which are
-- shared with the other members of the same clip to prevent repeated lines.
local function apply_member_timeline(entry, short_name, member_offset)
    local spec = lookup_sequence_table(entry and entry.member_timelines, short_name)
    if not spec then return entry end
    local cues = {}
    local mapped = {}
    for i, cue in ipairs(entry.cues or {}) do
        local nc = {}
        for k, v in pairs(cue) do nc[k] = v end
        nc.t = -1000.0
        for _, seg in ipairs(spec.segments or {}) do
            if i >= seg.first and i <= seg.last then
                local local_t = seg.local_t or (cue.t - seg.offset)
                nc.t = (member_offset or 0.0) + local_t
                mapped[i] = nc.t
                break
            end
        end
        cues[i] = nc
    end
    local freezes = {}
    for fi, blk in ipairs(entry.freezes or {}) do
        local ci = blk.cues and blk.cues[1]
        if ci and mapped[ci] then
            freezes[fi] = { t = mapped[ci], cues = copy_array(blk.cues) }
        else
            freezes[fi] = { t = -1000.0, cues = copy_array(blk.cues) }
        end
    end
    local derived = {}
    for k, v in pairs(entry) do derived[k] = v end
    derived.cues = cues
    derived.freezes = freezes
    return derived
end

local function start_sequence(player, short_name, full_name, current_t)
    if is_ignored_sequence(full_name) then
        return
    end
    -- Decide the match before touching the current clip. An ambient sequence
    -- that only shares a folder name must not stop or replace a real cinematic.
    local preview_key, preview_entry = manifest.resolve(short_name)
    if not preview_key then
        preview_key, preview_entry = manifest.resolve(full_name)
    end
    -- An unmatched sequence is not a real cinematic. It must not stop a
    -- description whose own sequence is still the active clip.
    if not preview_key and State.seq_key and (State.mode == "PLAYING" or State.mode == "PAUSED" or State.mode == "FROZEN") then
        if not State.seen_sequences["ignore_unmatched:" .. tostring(full_name)] then
            State.seen_sequences["ignore_unmatched:" .. tostring(full_name)] = true
            log_seq("IGNORE_UNMATCHED", string.format("short=%s full=%s active=%s action=keep_current", tostring(short_name), tostring(full_name), tostring(State.seq_key)))
        end
        return
    end
    if preview_key and preview_entry and manifest.is_declared_sequence and not manifest.is_declared_sequence(preview_entry, short_name) then
        if not State.seen_sequences["ignore:" .. tostring(full_name)] then
            State.seen_sequences["ignore:" .. tostring(full_name)] = true
            log_seq("IGNORE_ALIAS", string.format("short=%s matched=%s full=%s action=ignore", tostring(short_name), tostring(preview_key), tostring(full_name)))
        end
        return
    end
    -- One-shot latch: the same sequence instance may start its clip only once.
    -- A later start of that same instance is ignored. A new instance, or a save
    -- load (ClientRestart), clears the latch.
    local latch_addr = obj_addr(player)
    local latch_token = tostring(latch_addr) .. ":" .. tostring(short_name)
    -- A declared sequence that begins again near its start is a new real start,
    -- so the latch reopens. The same instance restarting later in its timeline
    -- is not a new start and is ignored.
    local raw_start = current_t or 0.0
    local range_origin = select(1, resolve_range_start(player, short_name, raw_start)) or 0.0
    local start_local = raw_start - range_origin
    -- Do not block a declared sequence that is still playing after its clip was
    -- ended by something other than its own finish. That recovery was refused
    -- every tick after an ambient sequence interrupted the cinematic.
    local latched = preview_key and ClipLatch[preview_key]
    local abnormal = latched and latched.reason and latched.reason ~= "range_end"
    if latched and latched.token == latch_token and latched.closed and start_local > 1.5 and not abnormal then
        if not State.seen_sequences["latch:" .. latch_token] then
            State.seen_sequences["latch:" .. latch_token] = true
            log_seq("LATCH", string.format("clip=%s seq=%s t=%.2f action=ignore_repeat_instance", tostring(preview_key), tostring(short_name), start_local))
        end
        return
    end
    if State.mode == "FROZEN" or State.mode == "PLAYING" or State.mode == "PAUSED" then
        if same_obj(State.player, player) and State.raw_name == short_name then
            return
        end
        end_member("replaced_by_sequence")
    end
    AudioClient.stop_all("start_sequence")
    next_instance_id = next_instance_id + 1
    State.instance_id = next_instance_id
    State.offset_unknown = false
    local raw_t = current_t or 0.0
    local range_start, range_mode = resolve_range_start(player, short_name, raw_t)
    current_t = raw_t - range_start
    local dur = get_sequence_duration_s(player)
    local key, entry = manifest.resolve(short_name)
    if not key then
        key, entry = manifest.resolve(full_name)
    end
    -- A clip may start only from one of its own declared sequences.
    -- Alias or folder-name matches on ambient gameplay sequences are ignored.

    if not State.seen_sequences[full_name] then
        State.seen_sequences[full_name] = true
        log_seq("DISCOVER", string.format("short=%s matched=%s dur=%.2fs full=%s", short_name, tostring(key), dur, full_name))
    end

    local idx = member_index_of(entry, short_name)
    local multi = entry and entry.members and idx ~= nil and #entry.members >= 2

    local offset = 0.0
    local mode = "single"
    local gap = 0.0
    local ch = nil
    if multi then
        if idx == 1 then
            -- Starting member 1 of a multi-sequence clip begins a fresh run of this clip.
            clear_chain()
            ch = { offsets = {}, played = {} }
            ChainHistory[key] = ch
        else
            ch = ChainHistory[key]
            if not ch then
                ch = { offsets = {}, played = {} }
                ChainHistory[key] = ch
            elseif ch.last_index and idx > ch.last_index + 1 then
                log_seq("MEMBER_SKIP", string.format(
                    "clip=%s from=%s to=%s", tostring(key), tostring(ch.last_index), tostring(idx)
                ))
            end
        end
        local computed, comp_mode, comp_gap = compute_member_offset(entry, idx, ch)
        mode = comp_mode
        gap = comp_gap
        if computed == nil then
            State.offset_unknown = true
            offset = 0.0
            log_seq("OFFSET_UNKNOWN", string.format(
                "seq=%s clip=%s member=%d/%d action=skip_cues",
                short_name, tostring(key), idx, #entry.members
            ))
        else
            offset = computed
            ch.offsets[idx] = offset
        end
        Chain.offsets = ch.offsets
        Chain.played = ch.played
        Chain.ended_wall = ch.ended_wall
        Chain.last_index = ch.last_index
        Chain.fired = ch.fired
        Chain.fired_freezes = ch.fired_freezes
        Chain.active = true
        Chain.key = key
        Chain.entry = entry
    elseif key ~= nil then
        -- A different matched single-sequence clip started; clear active chain pointer (keep ChainHistory).
        clear_chain()
        -- Single sequences normally start at clip time 0. sequence_offsets shifts
        -- that origin when the compilation clip begins earlier than this sequence.
        local seq_off = lookup_sequence_table(entry.sequence_offsets, short_name)
        if type(seq_off) == "number" then
            offset = seq_off
            mode = "sequence"
        end
    end

    if entry and key then
        entry = apply_continuations(entry, short_name, offset)
        entry = apply_member_timeline(entry, short_name, offset)
    end
    -- Note: unmatched sequences (key == nil) intentionally leave Chain and ChainHistory untouched.

    State.player = player
    State.raw_name = short_name
    State.full_name = full_name
    State.seq_key = key
    State.entry = entry
    if key then
        ClipLatch[key] = { token = tostring(obj_addr(player)) .. ":" .. tostring(short_name), closed = false }
    end
    if multi and ch and ch.fired then
        State.fired = ch.fired
        State.fired_freezes = ch.fired_freezes or {}
    else
        State.fired = {}
        State.fired_freezes = {}
    end
    State.frozen_cue_set = {}
    if entry and entry.freezes then
        for _, blk in ipairs(entry.freezes) do
            for _, ci in ipairs(blk.cues or {}) do
                State.frozen_cue_set[ci] = true
            end
        end
    end
    State.last_t = current_t or 0.0
    State.range_start = range_start
    State.range_mode = range_mode
    State.camera_driven = false
    State.member_index = multi and idx or 1
    State.member_count = (multi and entry.members and #entry.members) or 1
    State.member_offset = offset
    State.offset_mode = mode
    State.multi = multi and true or false
    State.last_clip = clip_time_of(State.last_t)
    State.last_advance_wall = os.clock()
    State.mode = "PLAYING"
    State.pause_reason = nil

    -- A single sequence with a sequence offset uses that offset as the window start,
    -- so cues from an earlier part of the compilation are treated as already passed.
    State.win_start = (multi or mode == "sequence") and offset or 0.0
    State.win_end = nil
    if multi then
        local next_known = known_offset(entry, idx + 1)
        if next_known and next_known > offset then
            State.win_end = next_known
        elseif dur and dur > 0 then
            State.win_end = offset + dur + 0.50
        end
    end

    local timeline = entry and lookup_sequence_table(entry.member_timelines, short_name)
    if timeline and timeline.duration then
        State.win_end = offset + timeline.duration
    end

    log_seq("START", string.format(
        "short=%s matched=%s t=%.2f raw=%.2f start=%.2f start_mode=%s dur=%.2fs full=%s member=%s/%s offset=%.2f mode=%s clip_time=%.2f gap=%.2f",
        short_name, tostring(key), State.last_t, raw_t, range_start, range_mode, dur, full_name,
        tostring(State.member_index), tostring(State.member_count),
        State.member_offset, State.offset_mode, State.last_clip, gap
    ))

    if entry and entry.cues and config.enabled and not State.offset_unknown then
        local t0 = State.last_clip
        local use_ext = can_freeze_now()
        if use_ext and entry.freezes then
            for fi, blk in ipairs(entry.freezes) do
                if blk.t < (State.win_start or 0.0) - 0.05 or blk.t < t0 - (config.stale_cue_s or 0.75) then
                    State.fired_freezes[fi] = true
                    for _, ci in ipairs(blk.cues or {}) do State.fired[ci] = true end
                end
            end
        end
        for i, cue in ipairs(entry.cues) do
            if use_ext and State.frozen_cue_set[i] then
                -- Owned by a freeze block in extended mode
            elseif cue.t < (State.win_start or 0.0) - 0.05 then
                State.fired[i] = true
            elseif cue_in_window(cue) and not State.fired[i] then
                local cue_dur = cue.dur or cue.duration_s or 0.0
                if t0 >= cue.t and t0 < (cue.t + cue_dur - 0.3) then
                    State.fired[i] = true
                    AudioClient.play(cue.file, 1.0, (t0 - cue.t) * 1000.0)
                elseif cue.t < t0 - (config.stale_cue_s or 0.75) then
                    State.fired[i] = true
                end
            end
        end
    end
end

local function tick_playing(current_local)
    local now = os.clock()
    local restart_jump = config.restart_jump_s or 0.5
    local forward_skip = config.forward_skip_s or 1.5
    local freeze_s = (config.freeze_pause_ms or 150) / 1000.0
    local stale_s = config.stale_cue_s or 0.75

    if current_local < State.last_t - restart_jump then
        AudioClient.stop_all("restart_jump")
        if State.entry and State.entry.cues then
            for i, cue in ipairs(State.entry.cues) do
                if cue_in_window(cue) then State.fired[i] = nil end
            end
        end
        if State.entry and State.entry.freezes then
            for fi, blk in ipairs(State.entry.freezes) do
                if freeze_in_window(blk) then State.fired_freezes[fi] = nil end
            end
        end
        State.last_t = current_local
        State.last_clip = clip_time_of(current_local)
        mark_window_before(State.last_clip, 0.25)
        State.last_advance_wall = now
        log_member("RESTART", "member_local_jump_back")
        return
    end

    if current_local > State.last_t + forward_skip then
        AudioClient.stop_all("seek_forward")
        State.last_t = current_local
        State.last_clip = clip_time_of(current_local)
        mark_window_before(State.last_clip, 0.25)
        State.last_advance_wall = now
        log_member("SEEK_FWD", "member_local_jump_fwd")
        return
    end

    if math.abs(current_local - State.last_t) > 0.001 then
        State.last_t = current_local
        State.last_clip = clip_time_of(current_local)
        State.last_advance_wall = now
    elseif (now - State.last_advance_wall) >= freeze_s then
        transition_pause("timeline_frozen")
        return
    end

    if config.enabled and State.entry and State.entry.cues and not State.offset_unknown then
        local clip_t = State.last_clip
        local use_ext = can_freeze_now()
        if use_ext and State.entry.freezes then
            for fi, blk in ipairs(State.entry.freezes) do
                if not State.fired_freezes[fi] and freeze_in_window(blk) and clip_t >= blk.t then
                    local lag = clip_t - blk.t
                    if lag <= stale_s then
                        enter_freeze(fi, blk)
                        return
                    else
                        State.fired_freezes[fi] = true
                        for _, ci in ipairs(blk.cues or {}) do State.fired[ci] = true end
                    end
                end
            end
        end
        for i, cue in ipairs(State.entry.cues) do
            if not (use_ext and State.frozen_cue_set[i]) then
                if not State.fired[i] and cue_in_window(cue) and clip_t >= cue.t then
                    State.fired[i] = true
                    local lag = clip_t - cue.t
                    if lag <= stale_s then
                        AudioClient.play(cue.file, 1.0, lag * 1000.0)
                    end
                end
            end
        end
    end
end

-- ============================================================================
-- UE4SS MovieSceneSequencePlayer Hooks (per-hook pcall, no duplicate hooks)
-- ============================================================================
local hooked = {}
local hook_attempts = 0

local function try_hook(fn_path, cb)
    if hooked[fn_path] then return true end
    local ok = pcall(RegisterHook, fn_path, function(Context)
        pcall(cb, Context)
    end)
    if ok then
        hooked[fn_path] = true
        log_seq("HOOK_OK", fn_path)
        return true
    end
    return false
end

local function register_sequence_hooks()
    if hook_attempts >= 15 then return end
    hook_attempts = hook_attempts + 1

    try_hook("/Script/MovieScene.MovieSceneSequencePlayer:Play", function(Context)
        if State.self_resuming then return end
        local player = Context:get()
        if not is_valid_obj(player) then return end
        local short_name, full_name = get_sequence_name(player)
        if not short_name then return end
        if is_ignored_sequence(full_name) then return end
        -- Ambient sequences must not end the clip that is already playing.
        if player_ignored(player) then return end
        local incoming_key = manifest.resolve(short_name)
        if not incoming_key then incoming_key = manifest.resolve(full_name) end
        if not incoming_key and State.seq_key and (State.mode == "PLAYING" or State.mode == "PAUSED" or State.mode == "FROZEN") then
            return
        end
        PlayStamp.name = short_name
        PlayStamp.wall = os.clock()
        local t = get_sequence_time_s(player) or 0.0
        if State.camera_driven and (State.mode == "PLAYING" or State.mode == "PAUSED" or State.mode == "FROZEN") then
            -- A real LevelSequence takes over from a camera-driven clip.
            end_member("sequence_took_over")
        end
        if State.mode == "PAUSED" and same_obj(State.player, player) and State.raw_name == short_name then
            transition_resume(local_time_of(t), "hook_Play")
        elseif State.mode == "IDLE" or State.mode == "WAITING" or State.raw_name ~= short_name then
            if State.mode == "PLAYING" or State.mode == "PAUSED" or State.mode == "FROZEN" then
                end_member("new_sequence")
            end
            start_sequence(player, short_name, full_name, t)
        end
    end)

    try_hook("/Script/MovieScene.MovieSceneSequencePlayer:Pause", function(Context)
        if State.self_suspending or State.mode == "FROZEN" then return end
        local player = Context:get()
        if same_obj(State.player, player) and State.mode == "PLAYING" then
            transition_pause("hook_Pause")
        end
    end)

    local function make_stop_cb(reason)
        return function(Context)
            local player = Context:get()
            if same_obj(State.player, player) then
                if State.mode == "FROZEN" then
                    AudioClient.stop_all("hook_stop_frozen")
                    thaw_sequence(reason)
                    end_member(reason)
                elseif State.mode == "PLAYING" or State.mode == "PAUSED" then
                    end_member(reason)
                end
            end
        end
    end

    try_hook("/Script/MovieScene.MovieSceneSequencePlayer:Stop", make_stop_cb("hook_Stop"))
    try_hook("/Script/MovieScene.MovieSceneSequencePlayer:GoToEndAndStop", make_stop_cb("hook_GoToEndAndStop"))
    try_hook("/Script/MovieScene.MovieSceneSequencePlayer:StopAtCurrentTime", make_stop_cb("hook_StopAtCurrentTime"))
    -- Safety hook: restore global time dilation immediately on any level travel / respawn.
    try_hook("/Script/Engine.PlayerController:ClientRestart", function()
        CompletedCameraClips = {}
        ClipLatch = {}
        LastEnded = { addr = nil, name = nil, wall = -100.0 }
        if State.mode == "FROZEN" then
            AudioClient.stop_all("client_restart_frozen")
            thaw_sequence("client_restart")
            end_member("client_restart")
        else
            restore_world_dilation("client_restart")
        end
    end)
end


-- ============================================================================
-- Camera-switch start for in-world scenes that never appear as a LevelSequence.
-- Primary start: view target switches to a cinematic camera.
-- Dialogue lines only confirm the clip and correct drift.
-- ============================================================================
CamWatch = {
    last_kind = "",
    pending_pre = nil,   -- PreCinematic switch waiting to see if a LevelSequence follows
    free_since = nil,
}

local function view_target_class()
    local cls, mine = "", false
    pcall(function()
        local pc = PauseCache.pc
        if not is_valid_obj(pc) then
            pc = FindFirstOf("PlayerController")
        end
        if not is_valid_obj(pc) then return end
        local v = pc:GetViewTarget()
        local pawn = pc:K2_GetPawn()
        if is_valid_obj(v) then
            cls = v:GetClass():GetFName():ToString()
        end
        mine = is_valid_obj(pawn) and same_obj(v, pawn)
    end)
    return cls or "", mine
end

local function world_full_name()
    local n = ""
    pcall(function()
        local pc = PauseCache.pc
        if not is_valid_obj(pc) then pc = FindFirstOf("PlayerController") end
        if is_valid_obj(pc) then
            n = pc:K2_GetPawn():GetWorld():GetFullName() or ""
        end
    end)
    return n
end

local function camera_kind(cls, mine)
    if cls == "" then return "" end
    if mine or cls:find("Character_World", 1, true) or cls:find("WorldMapCharacter", 1, true) then
        return "free"
    end
    if cls:find("NPC", 1, true) or cls:find("Dialog", 1, true) then
        return "dialogue"
    end
    if cls:find("PreCinematic", 1, true) then
        return "pre"
    end
    if cls:find("CineCamera", 1, true) or cls:find("Cinematic", 1, true) or cls:find("CameraActor", 1, true) then
        return "cine"
    end
    return "other"
end

local function norm_text(t)
    t = string.lower(tostring(t or ""))
    t = t:gsub("[^%w%s]", " ")
    t = t:gsub("%s+", " "):gsub("^%s+", ""):gsub("%s+$", "")
    return t
end

local function camera_candidates()
    local out = {}
    if not manifest.sequences then return out end
    for key, entry in pairs(manifest.sequences) do
        if entry.camera_start then
            out[#out+1] = { key = key, entry = entry }
        end
    end
    return out
end

local function pick_camera_clip(world)
    local cands = camera_candidates()
    local world_l = string.lower(world or "")
    local best = nil
    for _, c in ipairs(cands) do
        local level_ok = true
        if c.entry.camera_level and c.entry.camera_level ~= "" then
            level_ok = world_l:find(string.lower(c.entry.camera_level), 1, true) ~= nil
        end
        local order_ok = true
        if c.entry.after_clip then
            order_ok = (LastStory.key == c.entry.after_clip) or (LastStory.key == nil)
        end
        if level_ok and order_ok then
            best = c
            if c.entry.after_clip and LastStory.key == c.entry.after_clip then
                return c
            end
        end
    end
    return best
end

local function fire_due_cues(clip_t)
    if not config.enabled or not State.entry or not State.entry.cues then return end
    local stale_s = config.stale_cue_s or 0.75
    local use_ext = can_freeze_now()
    if use_ext and State.entry.freezes then
        for fi, blk in ipairs(State.entry.freezes) do
            if not State.fired_freezes[fi] and freeze_in_window(blk) and clip_t >= blk.t then
                local lag = clip_t - blk.t
                if lag <= stale_s then
                    enter_freeze(fi, blk)
                    return
                else
                    State.fired_freezes[fi] = true
                    for _, ci in ipairs(blk.cues or {}) do State.fired[ci] = true end
                end
            end
        end
    end
    for i, cue in ipairs(State.entry.cues) do
        if not (use_ext and State.frozen_cue_set[i]) then
            if not State.fired[i] and cue_in_window(cue) and clip_t >= cue.t then
                State.fired[i] = true
                local lag = clip_t - cue.t
                if lag <= stale_s then
                    AudioClient.play(cue.file, 1.0, lag * 1000.0)
                end
            end
        end
    end
end

local function start_camera_clip(cand, cls, elapsed)
    if not cand then return end
    if CompletedCameraClips[cand.key] then return end
    -- Camera triggers may start only a camera-driven clip, and only while the
    -- view is on a cinematic camera. They must not start a sequence clip.
    if not cand.entry or not cand.entry.camera_start then return end
    local cls_now, mine = view_target_class()
    local kind_now = camera_kind(cls_now, mine)
    if kind_now == "free" or kind_now == "dialogue" then
        log_seq("CAM_SKIP", string.format("clip=%s reason=gameplay_camera kind=%s", tostring(cand.key), tostring(kind_now)))
        return
    end
    if State.mode == "PLAYING" or State.mode == "PAUSED" or State.mode == "FROZEN" then
        if not State.camera_driven then return end
        end_member("replaced_camera_clip")
    end
    AudioClient.stop_all("start_camera_clip")
    next_instance_id = next_instance_id + 1
    State.instance_id = next_instance_id
    State.offset_unknown = false
    clear_chain()
    State.mode = "PLAYING"
    State.pause_reason = nil
    State.player = nil
    State.camera_driven = true
    State.seq_key = cand.key
    State.entry = cand.entry
    State.raw_name = cls
    State.full_name = cls
    State.fired = {}
    State.fired_freezes = {}
    State.frozen_cue_set = {}
    State.clip_no_freeze = false
    if cand.entry and cand.entry.freezes then
        for _, blk in ipairs(cand.entry.freezes) do
            for _, ci in ipairs(blk.cues or {}) do State.frozen_cue_set[ci] = true end
        end
    end
    State.member_index = 1
    State.member_count = 1
    State.member_offset = 0.0
    State.offset_mode = "camera"
    State.multi = false
    State.win_start = 0.0
    State.win_end = nil
    State.range_start = 0.0
    State.confirmed = false
    elapsed = elapsed or 0.0
    State.cam_elapsed = elapsed
    State.cam_last_wall = os.clock()
    State.last_t = elapsed
    State.last_clip = elapsed
    State.last_advance_wall = os.clock()
    log_seq("CAM_START", string.format(
        "clip=%s camera=%s elapsed=%.2f after=%s world=%s",
        tostring(cand.key), tostring(cls), elapsed, tostring(LastStory.key), world_full_name()
    ))
    fire_due_cues(elapsed)
end

function tick_camera_clip()
    if not State.camera_driven then return end
    local now = os.clock()
    local world_paused = is_world_paused()
    if world_paused then
        if State.mode == "PLAYING" then transition_pause("world_paused") end
        State.cam_last_wall = now
        return
    end
    if State.mode == "PAUSED" then
        AudioClient.resume_all()
        State.mode = "PLAYING"
        State.pause_reason = nil
        State.cam_last_wall = now
        log_member("RESUME", "reason=camera_unpaused")
    end
    local dt = now - (State.cam_last_wall or now)
    if dt < 0 then dt = 0 end
    if dt > 0.5 then dt = 0.5 end
    State.cam_last_wall = now
    State.cam_elapsed = (State.cam_elapsed or 0.0) + dt
    State.last_t = State.cam_elapsed
    State.last_clip = State.cam_elapsed

    local cls, mine = view_target_class()
    local kind = camera_kind(cls, mine)
    if kind == "free" then
        CamWatch.free_since = CamWatch.free_since or now
        if now - CamWatch.free_since >= 0.6 then
            end_member("camera_returned")
            CamWatch.free_since = nil
            return
        end
    else
        CamWatch.free_since = nil
    end

    local dur = State.entry and State.entry.duration_s or 0
    if dur > 0 and State.cam_elapsed >= dur + 0.4 then
        end_member("camera_clip_end")
        return
    end
    fire_due_cues(State.cam_elapsed)
end

function tick_camera_watch()
    if State.camera_driven then
        tick_camera_clip()
        return
    end
    if State.mode == "PLAYING" or State.mode == "PAUSED" or State.mode == "WAITING" then
        CamWatch.pending_pre = nil
        return
    end
    local cls, mine = view_target_class()
    local kind = camera_kind(cls, mine)
    local now = os.clock()

    if CamWatch.pending_pre then
        if State.mode ~= "IDLE" then
            CamWatch.pending_pre = nil
        elseif now - CamWatch.pending_pre.wall >= 5.0 then
            local cand = pick_camera_clip(world_full_name())
            if cand then
                start_camera_clip(cand, CamWatch.pending_pre.cls, now - CamWatch.pending_pre.wall)
            else
                log_seq("CAM_SKIP", "pre-cinematic camera with no matching in-world clip")
            end
            CamWatch.pending_pre = nil
        elseif kind == "free" then
            CamWatch.pending_pre = nil
        end
    end

    if kind ~= CamWatch.last_kind then
        if kind == "cine" or kind == "pre" then
            log_seq("CAM_SWITCH", string.format("camera=%s kind=%s after=%s world=%s", cls, kind, tostring(LastStory.key), world_full_name()))
        end
        if kind == "cine" and CamWatch.last_kind ~= "cine" then
            local cand = pick_camera_clip(world_full_name())
            if cand then
                start_camera_clip(cand, cls, 0.0)
            end
        elseif kind == "pre" and CamWatch.last_kind ~= "pre" then
            -- BP_PreCinematicCamera_C precedes LevelSequence cinematics (seen before Sophie).
            -- Wait to see whether a sequence starts before treating this as an in-world scene.
            CamWatch.pending_pre = { wall = now, cls = cls }
        end
        CamWatch.last_kind = kind
    end
end

local function on_dialogue_line(line_param)
    local text, sound = "", nil
    local line = nil
    pcall(function() line = line_param:get() end)
    if line == nil then return end
    pcall(function() text = line.LineText_59_150163D04423FC32BC8332BB249FEC44:ToString() end)
    pcall(function() sound = line.Sound_67_713F82BC4689C46AA512BC9A9C4EC3F5 end)
    text = norm_text(text)
    if text == "" then return end
    local voiced = false
    pcall(function() voiced = is_valid_obj(sound) end)
    log_seq("DLG", string.format("voiced=%s text=%s", tostring(voiced), text))

    local function anchor_hit(entry)
        if not entry or not entry.dialogue_anchors then return nil end
        for _, a in ipairs(entry.dialogue_anchors) do
            local needle = norm_text(a.text)
            if needle ~= "" and text:find(needle, 1, true) then
                return a
            end
        end
        return nil
    end

    -- Dialogue may confirm or drift-correct a camera clip that is already
    -- running. It must never start a clip by itself.
    if State.camera_driven and State.entry then
        local hit = anchor_hit(State.entry)
        if hit then
            local drift = (State.cam_elapsed or 0.0) - hit.t
            State.confirmed = true
            if math.abs(drift) > 0.35 then
                State.cam_elapsed = hit.t
                State.last_clip = hit.t
                State.last_t = hit.t
            end
            log_seq("CAM_CONFIRM", string.format("clip=%s anchor=%.2f drift=%.2f text=%s", tostring(State.seq_key), hit.t, drift, text))
            return
        end
        -- A voiced line that belongs to a different anchored clip means this start was wrong.
        if voiced and manifest.sequences then
            for key, entry in pairs(manifest.sequences) do
                if key ~= State.seq_key and anchor_hit(entry) then
                    log_seq("CAM_CANCEL", string.format("clip=%s other=%s text=%s", tostring(State.seq_key), key, text))
                    end_member("dialogue_mismatch")
                    return
                end
            end
        end
    end
end

local function register_dialogue_hook()
    local path = "/Game/Gameplay/DialogueSystem/BP_DialogueSystemComponent.BP_DialogueSystemComponent_C:PlayAudioForCurrentSpeaker"
    if hooked[path] then return end
    local ok = pcall(RegisterHook, path, function(Context, line)
        pcall(on_dialogue_line, line)
    end)
    if ok then
        hooked[path] = true
        log_seq("HOOK_OK", path)
    end
end

-- ============================================================================
-- 30 Hz Poll Loop (runs on Game Thread via LoopInGameThreadWithDelay)
-- ============================================================================
player_ignored = function(p)
    local short, full = get_sequence_name(p)
    if is_ignored_sequence(full) then return true end
    -- Ambient sequences that only match a clip through a folder alias must not
    -- become the active player, or they can hide a real cinematic.
    local key, entry = manifest.resolve(short)
    if not key then
        key, entry = manifest.resolve(full)
    end
    if key and entry and manifest.is_declared_sequence and not manifest.is_declared_sequence(entry, short) then
        return true
    end
    return false
end

local function find_active_player()
    if is_valid_obj(State.player) and not State.camera_driven then
        if not player_ignored(State.player) then
            local ok_p, playing = pcall(function() return State.player:IsPlaying() end)
            local ok_z, paused  = pcall(function() return State.player:IsPaused() end)
            if (ok_p and playing) or (ok_z and paused) then
                return State.player, playing == true, paused == true
            end
        end
    end

    local ok_f, players = pcall(FindAllOf, "LevelSequencePlayer")
    local paused_player = nil
    if ok_f and players then
        for _, p in ipairs(players) do
            if is_valid_obj(p) and not player_ignored(p) then
                local ok_p, playing = pcall(function() return p:IsPlaying() end)
                local ok_z, paused  = pcall(function() return p:IsPaused() end)
                if ok_p and playing then
                    return p, true, false
                end
                if ok_z and paused and not paused_player then
                    paused_player = p
                end
            end
        end
    end
    if paused_player then
        return paused_player, false, true
    end
    return nil, false, false
end

local last_hook_retry = 0.0

local function poll_step()
    if not hooked["/Script/MovieScene.MovieSceneSequencePlayer:Play"] then
        local now = os.clock()
        if (now - last_hook_retry) >= 2.0 then
            last_hook_retry = now
            register_sequence_hooks()
        end
    end

    if State.mode == "FROZEN" then
        tick_frozen()
        return
    end

    local player, is_playing, is_paused = find_active_player()
    if not player then
        if State.camera_driven and (State.mode == "PLAYING" or State.mode == "PAUSED") then
            tick_camera_clip()
            return
        end
        if State.mode == "PLAYING" or State.mode == "PAUSED" then
            end_member("no_active_player")
        end
        tick_camera_watch()
        return
    end
    if CamWatch then CamWatch.pending_pre = nil end
    if State.camera_driven and (State.mode == "PLAYING" or State.mode == "PAUSED") then
        -- A LevelSequence started while a camera-driven clip was running.
        end_member("sequence_took_over")
    end

    -- A member that just ended can linger as a paused player. Do not restart it
    -- while waiting for the next member, unless it is playing again from the start.
    if State.mode == "WAITING" and Chain.last_index and State.raw_name then
        local sn = get_sequence_name(player)
        if sn and sn == State.raw_name and not is_playing then
            return
        end
    end

    local short_name, full_name = get_sequence_name(player)
    if not short_name then
        if State.mode == "PLAYING" or State.mode == "PAUSED" then end_member("invalid_sequence") end
        return
    end

    if is_ignored_sequence(full_name) then
        return
    end

    local raw_t = get_sequence_time_s(player)
    if not raw_t then return end
    local current_t = raw_t
    if (State.mode == "PLAYING" or State.mode == "PAUSED") and not State.camera_driven and State.raw_name == short_name then
        current_t = local_time_of(raw_t)
    end

    local world_paused = is_world_paused()

    if (State.mode == "PLAYING" or State.mode == "PAUSED") and State.raw_name ~= short_name then
        end_member("sequence_switched")
    end

    if State.mode == "IDLE" or State.mode == "WAITING" then
        if is_playing and not world_paused then
            if LastEnded.name == short_name and LastEnded.addr == obj_addr(player) and (os.clock() - LastEnded.wall) < 2.0 then
                local dur = get_sequence_duration_s(player)
                local st = get_sequence_start_s(player) or 0.0
                if dur and dur > 1.0 and (raw_t - st) >= dur - 0.15 then
                    return
                end
            end
            start_sequence(player, short_name, full_name, current_t)
        else
            tick_camera_watch()
        end
        return
    end

    if world_paused or is_paused then
        if State.mode == "PLAYING" then
            transition_pause(world_paused and "world_paused" or "is_paused")
        end
        return
    end

    if is_playing and not State.camera_driven then
        local dur = get_sequence_duration_s(player)
        if dur and dur > 1.0 and current_t >= dur - 0.05 then
            end_member("range_end")
            return
        end
    end

    if is_playing then
        if State.mode == "PAUSED" then
            if math.abs(current_t - State.last_t) > 0.001
                or State.pause_reason == "world_paused"
                or State.pause_reason == "is_paused"
                or State.pause_reason == "hook_Pause" then
                transition_resume(current_t, "poll_resume")
            end
        else
            tick_playing(current_t)
        end
    else
        end_member("not_playing_or_paused")
    end
end

-- ============================================================================
-- Hotkeys (Ctrl+Shift+F7/F9/F10/F11/F12)
-- ============================================================================
local function bind_hotkeys()
    if not RegisterKeyBind or not Key or not ModifierKey then return end
    local function mods_from_list(list)
        local out = {}
        for _, m in ipairs(list or {}) do
            if ModifierKey[m] then table.insert(out, ModifierKey[m]) end
        end
        return out
    end

    local hk = config.hotkeys or {}
    if hk.toggle_extended and Key[hk.toggle_extended.key] then
        RegisterKeyBind(Key[hk.toggle_extended.key], mods_from_list(hk.toggle_extended.mods), function()
            config.extended_mode = not config.extended_mode
            if not config.extended_mode and State.mode == "FROZEN" then
                thaw_sequence("hotkey_disabled")
            end
            local clip_ogg = config.extended_mode and "audio/ui/extended_on.ogg" or "audio/ui/extended_off.ogg"
            AudioClient.play(clip_ogg, 1.0, 0.0)
            log_seq("EXTENDED_MODE", "enabled=" .. tostring(config.extended_mode))
            log_console("Extended AD " .. (config.extended_mode and "ON" or "OFF"))
        end)
    end
    if hk.toggle_ad and Key[hk.toggle_ad.key] then
        RegisterKeyBind(Key[hk.toggle_ad.key], mods_from_list(hk.toggle_ad.mods), function()
            config.enabled = not config.enabled
            if not config.enabled then
                if State.mode == "FROZEN" then thaw_sequence("ad_disabled") end
                restore_world_dilation("ad_disabled")
                AudioClient.stop_all("ad_disabled")
            end
            log_console("Cinematic AD " .. (config.enabled and "ENABLED" or "DISABLED"))
        end)
    end
    if hk.vol_down and Key[hk.vol_down.key] then
        RegisterKeyBind(Key[hk.vol_down.key], mods_from_list(hk.vol_down.mods), function()
            config.volume = math.max(0.1, (config.volume or 1.0) - 0.1)
            AudioClient.set_vol(config.volume)
            log_console(string.format("AD Volume: %.0f%%", config.volume * 100))
        end)
    end
    if hk.vol_up and Key[hk.vol_up.key] then
        RegisterKeyBind(Key[hk.vol_up.key], mods_from_list(hk.vol_up.mods), function()
            config.volume = math.min(2.0, (config.volume or 1.0) + 0.1)
            AudioClient.set_vol(config.volume)
            log_console(string.format("AD Volume: %.0f%%", config.volume * 100))
        end)
    end
    if hk.toggle_log and Key[hk.toggle_log.key] then
        RegisterKeyBind(Key[hk.toggle_log.key], mods_from_list(hk.toggle_log.mods), function()
            config.debug_log = not config.debug_log
            log_console("Sequence Debug Logger " .. (config.debug_log and "ENABLED" or "DISABLED"))
        end)
    end
end

-- ============================================================================
-- Initialization
-- ============================================================================
pcall(bind_hotkeys)
pcall(register_sequence_hooks)
pcall(register_dialogue_hook)

local interval = config.poll_interval_ms or 33
if LoopInGameThreadWithDelay then
    LoopInGameThreadWithDelay(interval, function()
        local ok, err = pcall(poll_step)
        if not ok then
            log_seq("POLL_ERR", tostring(err))
        end
    end)
elseif LoopAsync then
    LoopAsync(interval, function()
        ExecuteInGameThread(function()
            local ok, err = pcall(poll_step)
            if not ok then
                log_seq("POLL_ERR", tostring(err))
            end
        end)
        return false
    end)
end

log_console("Initialized E33_CinematicAD companion mod (root: " .. MOD_ROOT .. ").")
