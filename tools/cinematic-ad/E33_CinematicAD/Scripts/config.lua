-- Optional cinematic audio description. Restart the game after editing this file.
return {
    enabled = true,
    extended_mode = true,    -- Extended AD: suspend cinematics during dialogue-overlapping cues (toggle: Ctrl+Shift+F7)
    extended_inworld = true, -- Experimental: allow time-dilation freeze on in-world camera-triggered scenes (e.g. p03)
    freeze_tail_s = 0.30,    -- Brief pause after extended AD cue finishes before resuming cutscene
    freeze_gap_s = 0.20,     -- Breath gap between merged cues inside one extended freeze
    volume = 1.0,            -- Master AD volume (0.0 to 2.0)
    duck_ratio = 0.35,
    debug_log = false,        -- Log every runtime LevelSequence full path & state event to e33_ad_sequences.log
    poll_interval_ms = 33,   -- ~30 Hz timeline tracker (Game Thread)
    freeze_pause_ms = 150,   -- Implicit pause threshold if timeline/world clock freezes
    restart_jump_s = 0.5,    -- Backward time jump threshold to trigger clean restart
    forward_skip_s = 1.5,    -- Forward time jump threshold to resync cues
    stale_cue_s = 0.75,      -- Skip cues older than this when seeking/starting mid-scene
    member_gap_s = 20.0,     -- Multi-sequence clips: add the real gap between members only if the next starts within this many seconds
    max_slots = 8,           -- Concurrent miniaudio playback slots (allows intentional cue overlap)
    pipe_name = "\\\\.\\pipe\\e33_ad_audio",
    log_file = "e33_ad_sequences.log",
    hotkeys = {
        -- Modifier + Key bindings (UE4SS RegisterKeyBind)
        toggle_extended = { key = "F7",  mods = { "CONTROL", "SHIFT" } },
        toggle_ad       = { key = "F9",  mods = { "CONTROL", "SHIFT" } },
        vol_down        = { key = "F10", mods = { "CONTROL", "SHIFT" } },
        vol_up          = { key = "F11", mods = { "CONTROL", "SHIFT" } },
        toggle_log      = { key = "F12", mods = { "CONTROL", "SHIFT" } },
    },
}
