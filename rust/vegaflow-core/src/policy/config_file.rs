//! Reads the settings out of the text of `config.json` and writes them back without losing what it does not know.
//! A value outside its rules is ignored (factory value) and blocks saving, like a corrupt file.

use super::config_rules::{self as rules, NumberRule};
use super::json_text::{self, Value};
use super::process_class::{self, VfProcessCategoryActions};

/// The file is not JSON, or its top level is not an object: every setting takes its factory value.
pub const VF_CONFIG_CORRUPT: u32 = 1 << 0;
/// At least one key broke its rule and took its factory value; `rejected_keys` says which.
pub const VF_CONFIG_KEY_REJECTED: u32 = 1 << 1;
/// Written by a newer VegaFlow (`version` above `CURRENT_VERSION`): read, never overwritten.
pub const VF_CONFIG_NEWER_VERSION: u32 = 1 << 2;
/// No `version` (or 0): the format before phase 1b. Saving moves it to the current one.
pub const VF_CONFIG_OLD_VERSION: u32 = 1 << 3;
/// Empty or only whitespace: factory values, and saving may create the content.
pub const VF_CONFIG_EMPTY: u32 = 1 << 4;
/// Any of these and the file must not be overwritten.
pub const VF_CONFIG_BLOCKS_SAVE: u32 = VF_CONFIG_CORRUPT | VF_CONFIG_KEY_REJECTED | VF_CONFIG_NEWER_VERSION;

pub const VF_CONFIG_KEY_VERSION: u32 = 1 << 0;
pub const VF_CONFIG_KEY_POLL_INTERVAL_MS: u32 = 1 << 1;
pub const VF_CONFIG_KEY_RESTRICT_GAME_CPU_SETS: u32 = 1 << 2;
pub const VF_CONFIG_KEY_MIN_FREE_RAM_MB: u32 = 1 << 3;
pub const VF_CONFIG_KEY_MIN_STANDBY_MB: u32 = 1 << 4;
pub const VF_CONFIG_KEY_COOLDOWN_SECONDS: u32 = 1 << 5;
pub const VF_CONFIG_KEY_MAX_GAME_DISK_READ_MB_S: u32 = 1 << 6;
pub const VF_CONFIG_KEY_CUSTOM_GAME_EXES: u32 = 1 << 7;
/// `memory` is there but is not an object.
pub const VF_CONFIG_KEY_MEMORY: u32 = 1 << 8;
pub const VF_CONFIG_KEY_HEAVY_WORK_AS_GAME: u32 = 1 << 9;
pub const VF_CONFIG_KEY_PROCESS_CATEGORY_ACTIONS: u32 = 1 << 10;
pub const VF_CONFIG_KEY_PROCESS_EXCEPTIONS: u32 = 1 << 11;
pub const VF_CONFIG_KEY_EXCLUDED_GAME_EXES: u32 = 1 << 12;
// E2.2: system tweaks the daemon used to apply by itself; now opt-in.
pub const VF_CONFIG_KEY_AUTO_VRAM_REPORTING: u32 = 1 << 13;
pub const VF_CONFIG_KEY_AUTO_PRIORITY_SEPARATION: u32 = 1 << 14;
pub const VF_CONFIG_KEY_AUTO_GAME_DVR_OFF: u32 = 1 << 15;
pub const VF_CONFIG_KEY_AUTO_POWER_PROFILE: u32 = 1 << 16;
// F2.3: the 28 Unreal Engine values written to a game's Engine.ini; opt-in too.
pub const VF_CONFIG_KEY_AUTO_ENGINE_PRESETS: u32 = 1 << 17;
// I1: the internal resolution (percent) and the upscaler that go with the Unreal preset.
pub const VF_CONFIG_KEY_UNREAL_INTERNAL_RESOLUTION: u32 = 1 << 18;
pub const VF_CONFIG_KEY_UNREAL_RESOLUTION_UPSCALER: u32 = 1 << 19;
// I1 per game: the `unreal_internal_resolution_per_game` map (exe name -> percent).
pub const VF_CONFIG_KEY_UNREAL_INTERNAL_RESOLUTION_PER_GAME: u32 = 1 << 20;
// F3: the APU mode the person last chose in the window, applied when the daemon starts (a wish, not an applied change).
pub const VF_CONFIG_KEY_APU_GPU_PRIORITY_AT_START: u32 = 1 << 21;
// Feature toggles that default to true so each optimization can be disabled individually for A/B measurement.
pub const VF_CONFIG_KEY_BACKGROUND_ISOLATION: u32 = 1 << 22;
pub const VF_CONFIG_KEY_GAME_PRIORITY_BOOST: u32 = 1 << 23;
pub const VF_CONFIG_KEY_FLIP_MODEL_UPGRADE: u32 = 1 << 24;
pub const VF_CONFIG_KEY_MEMORY_PURGE: u32 = 1 << 25;
pub const VF_CONFIG_KEY_UMA_MEMORY_GUARD: u32 = 1 << 26;

const INTERNAL_RESOLUTION_KEY: &str = "unreal_internal_resolution";
const INTERNAL_RESOLUTION_PER_GAME_KEY: &str = "unreal_internal_resolution_per_game";
const RESOLUTION_UPSCALER_KEY: &str = "unreal_resolution_upscaler";
// Off is 0 (factory); otherwise the percent must stay in this rule. Below 50 the picture is not worth the gain.
const INTERNAL_RESOLUTION: NumberRule =
    NumberRule { key: INTERNAL_RESOLUTION_KEY, in_memory: false, min: 50, max: 100, default: 0, applies_live: false };

/// The value of `unreal_internal_resolution` when `text` is 0 (off) or a plain integer in 50..=100.
fn internal_resolution_in_range(text: &str) -> Option<u32> {
    if text == "0" {
        return Some(0);
    }
    rules::number_in_range(&INTERNAL_RESOLUTION, text).and_then(|n| u32::try_from(n).ok())
}

fn internal_resolution_is_valid(percent: u32) -> bool {
    percent == 0 || (INTERNAL_RESOLUTION.min..=INTERNAL_RESOLUTION.max).contains(&u64::from(percent))
}

/// Which anti-aliasing the Unreal preset pairs with the internal resolution.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub enum ResolutionUpscaler {
    #[default]
    Fxaa,
    Taau,
}

impl ResolutionUpscaler {
    pub fn as_text(self) -> &'static str {
        match self {
            ResolutionUpscaler::Fxaa => "fxaa",
            ResolutionUpscaler::Taau => "taau",
        }
    }

    fn from_text(text: &str) -> Option<Self> {
        match text {
            "fxaa" => Some(ResolutionUpscaler::Fxaa),
            "taau" => Some(ResolutionUpscaler::Taau),
            _ => None,
        }
    }
}

pub const CURRENT_VERSION: u64 = 1;
pub const MAX_PROCESS_EXCEPTIONS: usize = 256;
pub const MAX_PER_GAME_RESOLUTIONS: usize = 64;

/// Every setting VegaFlow reads from `config.json`.
#[derive(Debug, Clone, PartialEq)]
pub struct Settings {
    pub poll_interval_ms: u32,
    pub restrict_game_cpu_sets: bool,
    pub min_free_ram_mb: u64,
    pub min_standby_mb: u64,
    pub cooldown_seconds: u32,
    pub max_game_disk_read_mb_s: u64,
    pub custom_game_exes: Vec<String>,
    pub heavy_work_as_game: bool,
    pub process_category_actions: VfProcessCategoryActions,
    pub process_exceptions: Vec<(String, u8)>,
    pub excluded_game_exes: Vec<String>,
    // E2.2: false in a factory file, so none of these is applied unless the person asks.
    pub auto_vram_reporting: bool,
    pub auto_priority_separation: bool,
    pub auto_game_dvr_off: bool,
    pub auto_power_profile: bool,
    pub auto_engine_presets: bool,
    // F3: true when the last APU mode chosen was GPU-PRIORITY; the daemon applies it at start-up.
    pub apu_gpu_priority_at_start: bool,
    // 0 = off; otherwise 50..=100 percent, written to Engine.ini only with `auto_engine_presets`.
    pub unreal_internal_resolution: u32,
    // I1 per game: (exe name, 0 = off or 50..=100 percent); the entry for the running game beats the global value.
    pub unreal_internal_resolution_per_game: Vec<(String, u32)>,
    pub unreal_resolution_upscaler: ResolutionUpscaler,
    // Default true so existing behavior is preserved when the keys are absent.
    pub background_isolation: bool,
    pub game_priority_boost: bool,
    pub flip_model_upgrade: bool,
    pub memory_purge: bool,
    pub uma_memory_guard: bool,
}

impl Default for Settings {
    fn default() -> Self {
        Settings {
            poll_interval_ms: rules::POLL_INTERVAL_MS.default as u32,
            restrict_game_cpu_sets: false,
            min_free_ram_mb: rules::MIN_FREE_RAM_MB.default,
            min_standby_mb: rules::MIN_STANDBY_MB.default,
            cooldown_seconds: rules::COOLDOWN_SECONDS.default as u32,
            max_game_disk_read_mb_s: rules::MAX_GAME_DISK_READ_MB_S.default,
            custom_game_exes: Vec::new(),
            heavy_work_as_game: false,
            process_category_actions: VfProcessCategoryActions::default(),
            process_exceptions: Vec::new(),
            excluded_game_exes: Vec::new(),
            auto_vram_reporting: false,
            auto_priority_separation: false,
            auto_game_dvr_off: false,
            auto_power_profile: false,
            auto_engine_presets: false,
            apu_gpu_priority_at_start: false,
            unreal_internal_resolution: 0,
            unreal_internal_resolution_per_game: Vec::new(),
            unreal_resolution_upscaler: ResolutionUpscaler::Fxaa,
            background_isolation: true,
            game_priority_boost: true,
            flip_model_upgrade: true,
            memory_purge: true,
            uma_memory_guard: true,
        }
    }
}

#[derive(Debug, Clone, PartialEq)]
pub struct Loaded {
    pub settings: Settings,
    /// `VF_CONFIG_*` status bits.
    pub status: u32,
    /// `VF_CONFIG_KEY_*` bits of the keys that took their factory value.
    pub rejected_keys: u32,
}

/// Why `save` wrote nothing.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum SaveRefused {
    /// The current file has a `VF_CONFIG_BLOCKS_SAVE` status: the person decides first.
    Blocked(u32),
    /// A setting to write breaks its own rule.
    InvalidSetting(u32),
}

const VERSION: NumberRule = NumberRule { key: "version", in_memory: false, min: 0, max: u64::MAX, default: CURRENT_VERSION, applies_live: true };

/// One numeric setting: its rule, its `VF_CONFIG_KEY_*` bit and its field in `Settings`.
struct NumberKey {
    rule: &'static NumberRule,
    bit: u32,
    get: fn(&Settings) -> u64,
    /// Only called with a value already inside the rule's range, so the u32 fields cannot be truncated.
    set: fn(&mut Settings, u64),
}

const NUMBER_KEYS: [NumberKey; 5] = [
    NumberKey {
        rule: &rules::POLL_INTERVAL_MS,
        bit: VF_CONFIG_KEY_POLL_INTERVAL_MS,
        get: |s| s.poll_interval_ms as u64,
        set: |s, n| s.poll_interval_ms = n as u32,
    },
    NumberKey {
        rule: &rules::MIN_FREE_RAM_MB,
        bit: VF_CONFIG_KEY_MIN_FREE_RAM_MB,
        get: |s| s.min_free_ram_mb,
        set: |s, n| s.min_free_ram_mb = n,
    },
    NumberKey {
        rule: &rules::MIN_STANDBY_MB,
        bit: VF_CONFIG_KEY_MIN_STANDBY_MB,
        get: |s| s.min_standby_mb,
        set: |s, n| s.min_standby_mb = n,
    },
    NumberKey {
        rule: &rules::COOLDOWN_SECONDS,
        bit: VF_CONFIG_KEY_COOLDOWN_SECONDS,
        get: |s| s.cooldown_seconds as u64,
        set: |s, n| s.cooldown_seconds = n as u32,
    },
    NumberKey {
        rule: &rules::MAX_GAME_DISK_READ_MB_S,
        bit: VF_CONFIG_KEY_MAX_GAME_DISK_READ_MB_S,
        get: |s| s.max_game_disk_read_mb_s,
        set: |s, n| s.max_game_disk_read_mb_s = n,
    },
];

/// One true/false setting: its key, its `VF_CONFIG_KEY_*` bit and its field in `Settings`.
struct BoolKey {
    key: &'static str,
    bit: u32,
    get: fn(&Settings) -> bool,
    set: fn(&mut Settings, bool),
}

const BOOL_KEYS: [BoolKey; 12] = [
    BoolKey {
        key: "restrict_game_cpu_sets",
        bit: VF_CONFIG_KEY_RESTRICT_GAME_CPU_SETS,
        get: |s| s.restrict_game_cpu_sets,
        set: |s, b| s.restrict_game_cpu_sets = b,
    },
    // E2.2
    BoolKey { key: "auto_vram_reporting", bit: VF_CONFIG_KEY_AUTO_VRAM_REPORTING, get: |s| s.auto_vram_reporting, set: |s, b| s.auto_vram_reporting = b },
    BoolKey {
        key: "auto_priority_separation",
        bit: VF_CONFIG_KEY_AUTO_PRIORITY_SEPARATION,
        get: |s| s.auto_priority_separation,
        set: |s, b| s.auto_priority_separation = b,
    },
    BoolKey { key: "auto_game_dvr_off", bit: VF_CONFIG_KEY_AUTO_GAME_DVR_OFF, get: |s| s.auto_game_dvr_off, set: |s, b| s.auto_game_dvr_off = b },
    BoolKey { key: "auto_power_profile", bit: VF_CONFIG_KEY_AUTO_POWER_PROFILE, get: |s| s.auto_power_profile, set: |s, b| s.auto_power_profile = b },
    // F2.3
    BoolKey { key: "auto_engine_presets", bit: VF_CONFIG_KEY_AUTO_ENGINE_PRESETS, get: |s| s.auto_engine_presets, set: |s, b| s.auto_engine_presets = b },
    // F3
    BoolKey {
        key: "apu_gpu_priority_at_start",
        bit: VF_CONFIG_KEY_APU_GPU_PRIORITY_AT_START,
        get: |s| s.apu_gpu_priority_at_start,
        set: |s, b| s.apu_gpu_priority_at_start = b,
    },
    BoolKey {
        key: "background_isolation",
        bit: VF_CONFIG_KEY_BACKGROUND_ISOLATION,
        get: |s| s.background_isolation,
        set: |s, b| s.background_isolation = b,
    },
    BoolKey {
        key: "game_priority_boost",
        bit: VF_CONFIG_KEY_GAME_PRIORITY_BOOST,
        get: |s| s.game_priority_boost,
        set: |s, b| s.game_priority_boost = b,
    },
    BoolKey {
        key: "flip_model_upgrade",
        bit: VF_CONFIG_KEY_FLIP_MODEL_UPGRADE,
        get: |s| s.flip_model_upgrade,
        set: |s, b| s.flip_model_upgrade = b,
    },
    BoolKey {
        key: "memory_purge",
        bit: VF_CONFIG_KEY_MEMORY_PURGE,
        get: |s| s.memory_purge,
        set: |s, b| s.memory_purge = b,
    },
    BoolKey {
        key: "uma_memory_guard",
        bit: VF_CONFIG_KEY_UMA_MEMORY_GUARD,
        get: |s| s.uma_memory_guard,
        set: |s, b| s.uma_memory_guard = b,
    },
];
const GAME_EXES_KEY: &str = "custom_game_exes";
const MEMORY_KEY: &str = "memory";
const HEAVY_WORK_KEY: &str = "heavy_work_as_game";
const PROCESS_CATEGORIES_KEY: &str = "process_category_actions";
const PROCESS_EXCEPTIONS_KEY: &str = "process_exceptions";
const EXCLUDED_GAMES_KEY: &str = "excluded_game_exes";

fn parse_action_str(s: &str) -> Option<u8> {
    match s {
        "do_not_touch" => Some(process_class::VF_PROC_ACTION_DO_NOT_TOUCH),
        "eco_only" => Some(process_class::VF_PROC_ACTION_ECO_ONLY),
        "throttle" => Some(process_class::VF_PROC_ACTION_THROTTLE),
        _ => None,
    }
}

fn action_to_str(action: u8) -> &'static str {
    match action {
        process_class::VF_PROC_ACTION_ECO_ONLY => "eco_only",
        process_class::VF_PROC_ACTION_THROTTLE => "throttle",
        _ => "do_not_touch",
    }
}

struct CategoryField {
    key: &'static str,
    get: fn(&VfProcessCategoryActions) -> u8,
    set: fn(&mut VfProcessCategoryActions, u8),
}

const CATEGORY_FIELDS: [CategoryField; 7] = [
    CategoryField { key: "recording_streaming", get: |c| c.recording_streaming, set: |c, v| c.recording_streaming = v },
    CategoryField { key: "calls_voice", get: |c| c.calls_voice, set: |c, v| c.calls_voice = v },
    CategoryField { key: "messaging", get: |c| c.messaging, set: |c, v| c.messaging = v },
    CategoryField { key: "browsers", get: |c| c.browsers, set: |c, v| c.browsers = v },
    CategoryField { key: "stores_launchers", get: |c| c.stores_launchers, set: |c, v| c.stores_launchers = v },
    CategoryField { key: "music", get: |c| c.music, set: |c, v| c.music = v },
    CategoryField { key: "cloud_sync", get: |c| c.cloud_sync, set: |c, v| c.cloud_sync = v },
];

fn is_blank(bytes: &[u8]) -> bool {
    let rest = bytes.strip_prefix(b"\xEF\xBB\xBF").unwrap_or(bytes);
    rest.iter().all(|b| matches!(b, b' ' | b'\t' | b'\n' | b'\r'))
}

pub fn load(bytes: &[u8]) -> Loaded {
    let mut out = Loaded { settings: Settings::default(), status: 0, rejected_keys: 0 };
    if is_blank(bytes) {
        out.status = VF_CONFIG_EMPTY;
        return out;
    }
    let root = match json_text::parse(bytes) {
        Ok(v @ Value::Object(_)) => v,
        _ => {
            out.status = VF_CONFIG_CORRUPT;
            return out;
        }
    };
    let mut rejected = 0;

    let version = match root.get(VERSION.key) {
        None => 0,
        Some(Value::Number(t)) => rules::number_in_range(&VERSION, t).unwrap_or_else(|| {
            rejected |= VF_CONFIG_KEY_VERSION;
            CURRENT_VERSION
        }),
        Some(_) => {
            rejected |= VF_CONFIG_KEY_VERSION;
            CURRENT_VERSION
        }
    };
    let old = version == 0;

    let memory = match root.get(MEMORY_KEY) {
        None => None,
        Some(m @ Value::Object(_)) => Some(m),
        Some(_) => {
            rejected |= VF_CONFIG_KEY_MEMORY;
            None
        }
    };

    for NumberKey { rule, bit, set, .. } in NUMBER_KEYS {
        // The reader before phase 1b found the memory keys anywhere, so an old file may have them at the top level too.
        // Every place is checked; the memory object wins when both are valid.
        let places = if rule.in_memory {
            [memory.and_then(|m| m.get(rule.key)), if old { root.get(rule.key) } else { None }]
        } else {
            [root.get(rule.key), None]
        };
        let mut value = None;
        for found in places.into_iter().flatten() {
            match found {
                Value::Number(t) => match rules::number_in_range(rule, t) {
                    Some(n) => value = value.or(Some(n)),
                    None => rejected |= bit,
                },
                _ => rejected |= bit,
            }
        }
        if let (Some(n), 0) = (value, rejected & bit) {
            set(&mut out.settings, n);
        }
    }

    for BoolKey { key, bit, set, .. } in BOOL_KEYS {
        match root.get(key) {
            None => {}
            Some(Value::Bool(b)) => set(&mut out.settings, *b),
            Some(_) => rejected |= bit,
        }
    }

    match root.get(INTERNAL_RESOLUTION_KEY) {
        None => {}
        Some(Value::Number(t)) => match internal_resolution_in_range(t) {
            Some(n) => out.settings.unreal_internal_resolution = n,
            None => rejected |= VF_CONFIG_KEY_UNREAL_INTERNAL_RESOLUTION,
        },
        Some(_) => rejected |= VF_CONFIG_KEY_UNREAL_INTERNAL_RESOLUTION,
    }
    match root.get(INTERNAL_RESOLUTION_PER_GAME_KEY) {
        None => {}
        Some(Value::Object(entries)) if entries.len() <= MAX_PER_GAME_RESOLUTIONS => {
            for (exe, val) in entries {
                let percent = match val {
                    Value::Number(t) => internal_resolution_in_range(t),
                    _ => None,
                };
                let taken = out.settings.unreal_internal_resolution_per_game.iter().any(|(n, _)| n.eq_ignore_ascii_case(exe));
                match percent {
                    Some(n) if rules::is_allowed_game_exe(exe) && !taken => {
                        out.settings.unreal_internal_resolution_per_game.push((exe.clone(), n))
                    }
                    _ => rejected |= VF_CONFIG_KEY_UNREAL_INTERNAL_RESOLUTION_PER_GAME,
                }
            }
        }
        Some(_) => rejected |= VF_CONFIG_KEY_UNREAL_INTERNAL_RESOLUTION_PER_GAME,
    }
    match root.get(RESOLUTION_UPSCALER_KEY) {
        None => {}
        Some(Value::String(t)) => match ResolutionUpscaler::from_text(t) {
            Some(u) => out.settings.unreal_resolution_upscaler = u,
            None => rejected |= VF_CONFIG_KEY_UNREAL_RESOLUTION_UPSCALER,
        },
        Some(_) => rejected |= VF_CONFIG_KEY_UNREAL_RESOLUTION_UPSCALER,
    }

    match root.get(HEAVY_WORK_KEY) {
        None => {}
        Some(Value::Bool(b)) => out.settings.heavy_work_as_game = *b,
        Some(_) => rejected |= VF_CONFIG_KEY_HEAVY_WORK_AS_GAME,
    }

    match root.get(PROCESS_CATEGORIES_KEY) {
        None => {}
        Some(obj @ Value::Object(_)) => {
            for CategoryField { key, set, .. } in CATEGORY_FIELDS {
                if let Some(v) = obj.get(key) {
                    match v {
                        Value::String(s) => match parse_action_str(s) {
                            Some(act) => set(&mut out.settings.process_category_actions, act),
                            None => rejected |= VF_CONFIG_KEY_PROCESS_CATEGORY_ACTIONS,
                        },
                        _ => rejected |= VF_CONFIG_KEY_PROCESS_CATEGORY_ACTIONS,
                    }
                }
            }
        }
        Some(_) => rejected |= VF_CONFIG_KEY_PROCESS_CATEGORY_ACTIONS,
    }

    match root.get(PROCESS_EXCEPTIONS_KEY) {
        None => {}
        Some(Value::Object(entries)) if entries.len() <= MAX_PROCESS_EXCEPTIONS => {
            for (exe, val) in entries {
                let valid_exe = rules::is_allowed_game_exe(exe);
                let parsed_act = match val {
                    Value::String(s) => parse_action_str(s),
                    _ => None,
                };
                match (valid_exe, parsed_act) {
                    (true, Some(act)) => out.settings.process_exceptions.push((exe.clone(), act)),
                    _ => rejected |= VF_CONFIG_KEY_PROCESS_EXCEPTIONS,
                }
            }
        }
        Some(_) => rejected |= VF_CONFIG_KEY_PROCESS_EXCEPTIONS,
    }

    match root.get(GAME_EXES_KEY) {
        None => {}
        Some(Value::Array(items)) if items.len() <= rules::MAX_GAME_EXES => {
            for item in items {
                match item {
                    Value::String(name) if rules::is_allowed_game_exe(name) => out.settings.custom_game_exes.push(name.clone()),
                    _ => rejected |= VF_CONFIG_KEY_CUSTOM_GAME_EXES,
                }
            }
        }
        Some(_) => rejected |= VF_CONFIG_KEY_CUSTOM_GAME_EXES,
    }

    match root.get(EXCLUDED_GAMES_KEY) {
        None => {}
        Some(Value::Array(items)) if items.len() <= rules::MAX_GAME_EXES => {
            for item in items {
                match item {
                    Value::String(name) if rules::is_allowed_game_exe(name) => out.settings.excluded_game_exes.push(name.clone()),
                    _ => rejected |= VF_CONFIG_KEY_EXCLUDED_GAME_EXES,
                }
            }
        }
        Some(_) => rejected |= VF_CONFIG_KEY_EXCLUDED_GAME_EXES,
    }

    out.rejected_keys = rejected;
    if rejected != 0 {
        out.status |= VF_CONFIG_KEY_REJECTED;
    }
    if old {
        out.status |= VF_CONFIG_OLD_VERSION;
    }
    if version > CURRENT_VERSION {
        out.status |= VF_CONFIG_NEWER_VERSION;
    }
    out
}

/// `VF_CONFIG_KEY_*` bits of the settings that break their own rule.
fn invalid_settings(s: &Settings) -> u32 {
    let mut bits = 0;
    for NumberKey { rule, bit, get, .. } in NUMBER_KEYS {
        if !(rule.min..=rule.max).contains(&get(s)) {
            bits |= bit;
        }
    }
    if !internal_resolution_is_valid(s.unreal_internal_resolution) {
        bits |= VF_CONFIG_KEY_UNREAL_INTERNAL_RESOLUTION;
    }
    let per_game = &s.unreal_internal_resolution_per_game;
    if per_game.len() > MAX_PER_GAME_RESOLUTIONS
        || !per_game.iter().all(|(n, pct)| rules::is_allowed_game_exe(n) && internal_resolution_is_valid(*pct))
        || per_game.iter().enumerate().any(|(i, (n, _))| per_game[..i].iter().any(|(m, _)| m.eq_ignore_ascii_case(n)))
    {
        bits |= VF_CONFIG_KEY_UNREAL_INTERNAL_RESOLUTION_PER_GAME;
    }
    if !s.process_category_actions.are_valid() {
        bits |= VF_CONFIG_KEY_PROCESS_CATEGORY_ACTIONS;
    }
    if s.process_exceptions.len() > MAX_PROCESS_EXCEPTIONS
        || !s.process_exceptions
            .iter()
            .all(|(n, act)| rules::is_allowed_game_exe(n) && process_class::is_valid_bg_action(*act))
    {
        bits |= VF_CONFIG_KEY_PROCESS_EXCEPTIONS;
    }
    if s.custom_game_exes.len() > rules::MAX_GAME_EXES || !s.custom_game_exes.iter().all(|n| rules::is_allowed_game_exe(n)) {
        bits |= VF_CONFIG_KEY_CUSTOM_GAME_EXES;
    }
    if s.excluded_game_exes.len() > rules::MAX_GAME_EXES || !s.excluded_game_exes.iter().all(|n| rules::is_allowed_game_exe(n)) {
        bits |= VF_CONFIG_KEY_EXCLUDED_GAME_EXES;
    }
    bits
}

fn set_member(members: &mut Vec<(String, Value)>, key: &str, value: Value) {
    match members.iter_mut().find(|(k, _)| k == key) {
        Some((_, v)) => *v = value,
        None => members.push((key.to_string(), value)),
    }
}

/// The new text of the file: `original` with the settings replaced, the rest kept, and `version` set to the current one.
/// E2.7: whether the number with this `VF_CONFIG_KEY_*` bit takes effect while VegaFlow runs. An unknown bit answers
/// false: the cautious answer is to tell the person to restart.
pub fn number_applies_live(key_bit: u32) -> bool {
    NUMBER_KEYS.iter().find(|k| k.bit == key_bit).is_some_and(|k| k.rule.applies_live)
}

pub fn save(original: &[u8], settings: &Settings) -> Result<String, SaveRefused> {
    let loaded = load(original);
    if loaded.status & VF_CONFIG_BLOCKS_SAVE != 0 {
        return Err(SaveRefused::Blocked(loaded.status));
    }
    let invalid = invalid_settings(settings);
    if invalid != 0 {
        return Err(SaveRefused::InvalidSetting(invalid));
    }
    let mut root = match json_text::parse(original) {
        Ok(Value::Object(members)) => members,
        _ => Vec::new(), // only an empty file gets here: load() already refused anything else
    };

    let version = Value::Number(CURRENT_VERSION.to_string());
    match root.iter_mut().find(|(k, _)| k == VERSION.key) {
        Some((_, v)) => *v = version,
        None => root.insert(0, (VERSION.key.to_string(), version)),
    }

    if loaded.status & VF_CONFIG_OLD_VERSION != 0 {
        // Moved into `memory` below: the current format reads the memory keys only there.
        root.retain(|(k, _)| !NUMBER_KEYS.iter().any(|nk| nk.rule.in_memory && nk.rule.key == k));
    }
    let mut memory = match root.iter().find(|(k, _)| k == MEMORY_KEY) {
        Some((_, Value::Object(m))) => m.clone(),
        _ => Vec::new(), // absent; load() already refused a memory that is not an object
    };
    for NumberKey { rule, get, .. } in NUMBER_KEYS {
        let value = Value::Number(get(settings).to_string());
        set_member(if rule.in_memory { &mut memory } else { &mut root }, rule.key, value);
    }
    set_member(&mut root, MEMORY_KEY, Value::Object(memory));
    for BoolKey { key, get, .. } in BOOL_KEYS {
        set_member(&mut root, key, Value::Bool(get(settings)));
    }
    set_member(&mut root, INTERNAL_RESOLUTION_KEY, Value::Number(settings.unreal_internal_resolution.to_string()));
    if !settings.unreal_internal_resolution_per_game.is_empty() || root.iter().any(|(k, _)| k == INTERNAL_RESOLUTION_PER_GAME_KEY) {
        let members = settings
            .unreal_internal_resolution_per_game
            .iter()
            .map(|(k, pct)| (k.clone(), Value::Number(pct.to_string())))
            .collect();
        set_member(&mut root, INTERNAL_RESOLUTION_PER_GAME_KEY, Value::Object(members));
    }
    set_member(&mut root, RESOLUTION_UPSCALER_KEY, Value::String(settings.unreal_resolution_upscaler.as_text().to_string()));

    let names = settings.custom_game_exes.iter().cloned().map(Value::String).collect();
    set_member(&mut root, GAME_EXES_KEY, Value::Array(names));

    if settings.heavy_work_as_game || root.iter().any(|(k, _)| k == HEAVY_WORK_KEY) {
        set_member(&mut root, HEAVY_WORK_KEY, Value::Bool(settings.heavy_work_as_game));
    }

    if settings.process_category_actions != VfProcessCategoryActions::default()
        || root.iter().any(|(k, _)| k == PROCESS_CATEGORIES_KEY)
    {
        let mut cats = match root.iter().find(|(k, _)| k == PROCESS_CATEGORIES_KEY) {
            Some((_, Value::Object(c))) => c.clone(),
            _ => Vec::new(),
        };
        for CategoryField { key, get, .. } in CATEGORY_FIELDS {
            set_member(
                &mut cats,
                key,
                Value::String(action_to_str(get(&settings.process_category_actions)).to_string()),
            );
        }
        set_member(&mut root, PROCESS_CATEGORIES_KEY, Value::Object(cats));
    }

    if !settings.process_exceptions.is_empty() || root.iter().any(|(k, _)| k == PROCESS_EXCEPTIONS_KEY) {
        let ex_members = settings
            .process_exceptions
            .iter()
            .map(|(k, act)| (k.clone(), Value::String(action_to_str(*act).to_string())))
            .collect();
        set_member(&mut root, PROCESS_EXCEPTIONS_KEY, Value::Object(ex_members));
    }

    if !settings.excluded_game_exes.is_empty() || root.iter().any(|(k, _)| k == EXCLUDED_GAMES_KEY) {
        let ex_games = settings.excluded_game_exes.iter().cloned().map(Value::String).collect();
        set_member(&mut root, EXCLUDED_GAMES_KEY, Value::Array(ex_games));
    }

    Ok(json_text::write_pretty(&Value::Object(root)))
}

#[cfg(test)]
mod tests {
    use super::*;

    fn defaults() -> Settings {
        Settings::default()
    }

    #[test]
    fn a_current_file_is_read_whole() {
        let l = load(
            br#"{"version": 1, "poll_interval_ms": 2000,
                 "restrict_game_cpu_sets": true,
                 "memory": {"min_free_ram_mb": 800, "min_standby_mb": 900, "cooldown_seconds": 30,
                            "max_game_disk_read_mb_s": 40},
                 "custom_game_exes": ["A.exe", "b.EXE"]}"#,
        );
        assert_eq!(l.status, 0);
        assert_eq!(l.rejected_keys, 0);
        assert_eq!(
            l.settings,
            Settings {
                poll_interval_ms: 2000,
                restrict_game_cpu_sets: true,
                min_free_ram_mb: 800,
                min_standby_mb: 900,
                cooldown_seconds: 30,
                max_game_disk_read_mb_s: 40,
                custom_game_exes: vec!["A.exe".into(), "b.EXE".into()],
                ..Settings::default()
            }
        );
    }

    #[test]
    fn phase5_process_policy_keys_roundtrip_and_reject_invalid() {
        let raw = br#"{
            "version": 1,
            "heavy_work_as_game": true,
            "process_category_actions": {"recording_streaming": "eco_only", "music": "do_not_touch"},
            "process_exceptions": {"Telegram.exe": "do_not_touch"},
            "excluded_game_exes": ["SlowGame.exe"]
        }"#;
        let l = load(raw);
        assert_eq!(l.status, 0);
        assert_eq!(l.rejected_keys, 0);
        assert!(l.settings.heavy_work_as_game);
        assert_eq!(l.settings.process_category_actions.recording_streaming, process_class::VF_PROC_ACTION_ECO_ONLY);
        assert_eq!(l.settings.process_category_actions.music, process_class::VF_PROC_ACTION_DO_NOT_TOUCH);
        assert_eq!(l.settings.process_category_actions.calls_voice, process_class::VF_PROC_ACTION_DO_NOT_TOUCH);
        assert_eq!(l.settings.process_exceptions, vec![("Telegram.exe".into(), process_class::VF_PROC_ACTION_DO_NOT_TOUCH)]);
        assert_eq!(l.settings.excluded_game_exes, vec!["SlowGame.exe".to_string()]);

        let saved = save(b"", &l.settings).unwrap();
        let again = load(saved.as_bytes());
        assert_eq!(again.status, 0);
        assert_eq!(again.settings, l.settings);

        let bad = br#"{"version": 1, "process_exceptions": {"dwm.exe": "throttle", "Good.exe": "eco_only"}, "process_category_actions": {"browsers": "invalid"}}"#;
        let bl = load(bad);
        assert_eq!(bl.status, VF_CONFIG_KEY_REJECTED);
        assert_eq!(bl.rejected_keys, VF_CONFIG_KEY_PROCESS_EXCEPTIONS | VF_CONFIG_KEY_PROCESS_CATEGORY_ACTIONS);
        assert_eq!(bl.settings.process_exceptions, vec![("Good.exe".into(), process_class::VF_PROC_ACTION_ECO_ONLY)]);
    }

    #[test]
    fn a_corrupt_file_gives_factory_values_and_blocks_saving() {
        for bad in [&b"{"[..], b"[]", b"12", b"\"x\"", b"{\"a\":1,}", b"\xff"] {
            let l = load(bad);
            assert_eq!(l.settings, defaults());
            assert_eq!(l.status & VF_CONFIG_CORRUPT, VF_CONFIG_CORRUPT);
            assert_eq!(save(bad, &defaults()), Err(SaveRefused::Blocked(l.status)));
        }
    }

    #[test]
    fn an_empty_file_gives_factory_values_and_can_be_saved() {
        for empty in [&b""[..], b"  \r\n", b"\xEF\xBB\xBF"] {
            let l = load(empty);
            assert_eq!(l.settings, defaults());
            assert_eq!(l.status, VF_CONFIG_EMPTY);
            let text = save(empty, &defaults()).unwrap();
            assert_eq!(load(text.as_bytes()).status, 0);
        }
    }

    #[test]
    fn one_bad_value_rejects_only_its_key_and_blocks_saving() {
        let original = br#"{"version": 1, "poll_interval_ms": "fast", "memory": {"cooldown_seconds": 0, "min_free_ram_mb": 900}}"#;
        let l = load(original);
        assert_eq!(l.settings.poll_interval_ms, 1500);
        assert_eq!(l.settings.cooldown_seconds, 90);
        assert_eq!(l.settings.min_free_ram_mb, 900);
        assert_eq!(l.status, VF_CONFIG_KEY_REJECTED);
        assert_eq!(l.rejected_keys, VF_CONFIG_KEY_POLL_INTERVAL_MS | VF_CONFIG_KEY_COOLDOWN_SECONDS);
        assert_eq!(save(original, &l.settings), Err(SaveRefused::Blocked(VF_CONFIG_KEY_REJECTED)));
    }

    #[test]
    fn a_bad_game_name_drops_only_that_name() {
        let l = load(br#"{"version": 1, "custom_game_exes": ["explorer.exe", "MyGame.exe", 3]}"#);
        assert_eq!(l.settings.custom_game_exes, vec!["MyGame.exe".to_string()]);
        assert_eq!(l.rejected_keys, VF_CONFIG_KEY_CUSTOM_GAME_EXES);
    }

    #[test]
    fn too_many_game_names_reject_the_whole_list() {
        let names: Vec<String> = (0..=rules::MAX_GAME_EXES).map(|i| format!("\"g{i}.exe\"")).collect();
        let text = format!("{{\"version\": 1, \"custom_game_exes\": [{}]}}", names.join(","));
        let l = load(text.as_bytes());
        assert!(l.settings.custom_game_exes.is_empty());
        assert_eq!(l.rejected_keys, VF_CONFIG_KEY_CUSTOM_GAME_EXES);
    }

    #[test]
    fn memory_that_is_not_an_object_is_rejected() {
        let l = load(br#"{"version": 1, "memory": 5}"#);
        assert_eq!(l.rejected_keys, VF_CONFIG_KEY_MEMORY);
        assert_eq!(l.settings, defaults());
    }

    #[test]
    fn a_bad_version_is_rejected() {
        for v in ["\"1\"", "-1", "1.0", "null"] {
            let l = load(format!("{{\"version\": {v}}}").as_bytes());
            assert_eq!(l.rejected_keys, VF_CONFIG_KEY_VERSION, "{v}");
        }
    }

    #[test]
    fn a_newer_version_is_read_but_never_overwritten() {
        let original = br#"{"version": 2, "poll_interval_ms": 2000, "new_thing": {"x": 1}}"#;
        let l = load(original);
        assert_eq!(l.status, VF_CONFIG_NEWER_VERSION);
        assert_eq!(l.settings.poll_interval_ms, 2000);
        assert_eq!(save(original, &l.settings), Err(SaveRefused::Blocked(VF_CONFIG_NEWER_VERSION)));
    }

    #[test]
    fn an_old_file_is_read_and_saving_moves_it_to_the_current_version() {
        let original = br#"{"poll_interval_ms": 2000, "cooldown_seconds": 45, "memory": {"min_standby_mb": 700}}"#;
        let l = load(original);
        assert_eq!(l.status, VF_CONFIG_OLD_VERSION);
        assert_eq!(l.settings.poll_interval_ms, 2000);
        assert_eq!(l.settings.cooldown_seconds, 45, "the old reader found memory keys at the top level too");
        assert_eq!(l.settings.min_standby_mb, 700);
        let text = save(original, &l.settings).unwrap();
        let v = json_text::parse(text.as_bytes()).unwrap();
        assert_eq!(v.get("version"), Some(&Value::Number("1".into())));
        assert_eq!(v.get("cooldown_seconds"), None, "moved into memory");
        assert_eq!(v.get("memory").and_then(|m| m.get("cooldown_seconds")), Some(&Value::Number("45".into())));
        let again = load(text.as_bytes());
        assert_eq!(again.status, 0);
        assert_eq!(again.settings, l.settings);
    }

    #[test]
    fn in_an_old_file_the_memory_object_wins_over_the_top_level() {
        let l = load(br#"{"cooldown_seconds": 45, "memory": {"cooldown_seconds": 60}}"#);
        assert_eq!(l.settings.cooldown_seconds, 60);
    }

    #[test]
    fn in_an_old_file_a_bad_top_level_memory_key_is_rejected_even_if_memory_has_it() {
        let original = br#"{"cooldown_seconds": "x", "memory": {"cooldown_seconds": 60}}"#;
        let l = load(original);
        assert_eq!(l.rejected_keys, VF_CONFIG_KEY_COOLDOWN_SECONDS);
        assert_eq!(l.settings.cooldown_seconds, 90);
        assert_eq!(save(original, &l.settings), Err(SaveRefused::Blocked(VF_CONFIG_KEY_REJECTED | VF_CONFIG_OLD_VERSION)));
    }

    #[test]
    fn in_a_current_file_top_level_memory_keys_are_unknown_keys() {
        let original = br#"{"version": 1, "cooldown_seconds": 45}"#;
        let l = load(original);
        assert_eq!(l.settings.cooldown_seconds, 90);
        let v = json_text::parse(save(original, &l.settings).unwrap().as_bytes()).unwrap();
        assert_eq!(v.get("cooldown_seconds"), Some(&Value::Number("45".into())));
    }

    #[test]
    fn saving_keeps_unknown_keys_at_every_level_and_their_order() {
        let original = br#"{"my_note": "keep me", "version": 1, "poll_interval_ms": 2000,
            "memory": {"extra": [1.50, {"deep": true}], "cooldown_seconds": 30}, "zz": 1e5}"#;
        let mut s = load(original).settings;
        s.poll_interval_ms = 3000;
        s.cooldown_seconds = 120;
        let text = save(original, &s).unwrap();
        let v = json_text::parse(text.as_bytes()).unwrap();
        let Value::Object(members) = &v else { panic!("not an object") };
        let keys: Vec<&str> = members.iter().map(|(k, _)| k.as_str()).collect();
        assert_eq!(&keys[..5], &["my_note", "version", "poll_interval_ms", "memory", "zz"]);
        assert_eq!(v.get("my_note"), Some(&Value::String("keep me".into())));
        assert_eq!(v.get("zz"), Some(&Value::Number("1e5".into())));
        let memory = v.get("memory").unwrap();
        let extra = json_text::parse(br#"[1.50, {"deep": true}]"#).unwrap();
        assert_eq!(memory.get("extra"), Some(&extra));
        assert_eq!(memory.get("cooldown_seconds"), Some(&Value::Number("120".into())));
        assert_eq!(load(text.as_bytes()).settings, s);
    }

    #[test]
    fn saving_refuses_a_setting_that_breaks_its_rule() {
        let mut s = defaults();
        s.cooldown_seconds = 0;
        assert_eq!(save(b"", &s), Err(SaveRefused::InvalidSetting(VF_CONFIG_KEY_COOLDOWN_SECONDS)));
        let mut s = defaults();
        s.custom_game_exes = vec!["explorer.exe".into()];
        assert_eq!(save(b"", &s), Err(SaveRefused::InvalidSetting(VF_CONFIG_KEY_CUSTOM_GAME_EXES)));
    }

    #[test]
    fn the_five_auto_settings_are_off_unless_the_file_says_true() {
        let keys = ["auto_vram_reporting", "auto_priority_separation", "auto_game_dvr_off", "auto_power_profile", "auto_engine_presets"];
        let flags = |s: &Settings| {
            [s.auto_vram_reporting, s.auto_priority_separation, s.auto_game_dvr_off, s.auto_power_profile, s.auto_engine_presets]
        };
        for text in ["", "{}", "{\"version\": 1}", "{\"poll_interval_ms\": 2000}"] {
            assert_eq!(flags(&load(text.as_bytes()).settings), [false; 5], "{text:?}");
        }
        for (i, key) in keys.iter().enumerate() {
            let l = load(format!("{{\"version\": 1, \"{key}\": true}}").as_bytes());
            let mut want = [false; 5];
            want[i] = true;
            assert_eq!((flags(&l.settings), l.status), (want, 0), "{key}");
        }
    }

    #[test]
    fn the_remembered_apu_mode_is_false_when_absent_and_survives_a_save_and_load() {
        for text in ["", "{}", "{\"version\": 1}"] {
            assert!(!load(text.as_bytes()).settings.apu_gpu_priority_at_start, "{text:?}");
        }
        let l = load(b"{\"version\": 1, \"apu_gpu_priority_at_start\": true}");
        assert_eq!((l.settings.apu_gpu_priority_at_start, l.status), (true, 0));
        let mut s = defaults();
        s.apu_gpu_priority_at_start = true;
        let saved = save(b"", &s).unwrap();
        assert!(saved.contains("\"apu_gpu_priority_at_start\": true"), "{saved}");
        assert!(load(saved.as_bytes()).settings.apu_gpu_priority_at_start);
        s.apu_gpu_priority_at_start = false;
        let back = save(saved.as_bytes(), &s).unwrap();
        assert!(!load(back.as_bytes()).settings.apu_gpu_priority_at_start);
    }

    #[test]
    fn an_auto_key_of_the_wrong_type_is_rejected_and_stays_off() {
        for (key, bit) in [
            ("auto_vram_reporting", VF_CONFIG_KEY_AUTO_VRAM_REPORTING),
            ("auto_priority_separation", VF_CONFIG_KEY_AUTO_PRIORITY_SEPARATION),
            ("auto_game_dvr_off", VF_CONFIG_KEY_AUTO_GAME_DVR_OFF),
            ("auto_power_profile", VF_CONFIG_KEY_AUTO_POWER_PROFILE),
            ("auto_engine_presets", VF_CONFIG_KEY_AUTO_ENGINE_PRESETS),
            ("apu_gpu_priority_at_start", VF_CONFIG_KEY_APU_GPU_PRIORITY_AT_START),
        ] {
            for bad in ["\"yes\"", "1", "null"] {
                let l = load(format!("{{\"version\": 1, \"{key}\": {bad}}}").as_bytes());
                assert_eq!(l.rejected_keys, bit, "{key}={bad}");
                assert_ne!(l.status & VF_CONFIG_KEY_REJECTED, 0);
                assert_eq!(l.settings, Settings::default());
            }
        }
    }

    #[test]
    fn saving_twice_the_same_opt_in_gives_the_same_file_and_keeps_unknown_keys() {
        let mut s = defaults();
        s.auto_priority_separation = true;
        let first = save(b"{\"note\": \"keep\"}", &s).unwrap();
        let second = save(first.as_bytes(), &s).unwrap();
        assert_eq!(first, second);
        assert_eq!(first.matches("auto_priority_separation").count(), 1);
        assert!(first.contains("\"note\""));
        assert_eq!(load(first.as_bytes()).settings, s);
        // A factory save writes the four keys as false: an explicit choice for the next reader.
        let factory = save(b"", &defaults()).unwrap();
        assert!(factory.contains("\"auto_game_dvr_off\": false") && factory.contains("\"auto_engine_presets\": false"));
    }

    #[test]
    fn the_internal_resolution_is_off_and_fxaa_unless_the_file_says_otherwise() {
        for text in ["", "{}", "{\"version\": 1}"] {
            let s = load(text.as_bytes()).settings;
            assert_eq!((s.unreal_internal_resolution, s.unreal_resolution_upscaler), (0, ResolutionUpscaler::Fxaa), "{text:?}");
        }
        for (raw, want) in [("0", 0), ("50", 50), ("85", 85), ("100", 100)] {
            let l = load(format!("{{\"version\": 1, \"unreal_internal_resolution\": {raw}}}").as_bytes());
            assert_eq!((l.settings.unreal_internal_resolution, l.status, l.rejected_keys), (want, 0, 0), "{raw}");
        }
        for (raw, want) in [("\"fxaa\"", ResolutionUpscaler::Fxaa), ("\"taau\"", ResolutionUpscaler::Taau)] {
            let l = load(format!("{{\"version\": 1, \"unreal_resolution_upscaler\": {raw}}}").as_bytes());
            assert_eq!((l.settings.unreal_resolution_upscaler, l.status, l.rejected_keys), (want, 0, 0), "{raw}");
        }
    }

    #[test]
    fn a_bad_internal_resolution_or_upscaler_is_rejected_with_its_own_bit() {
        for bad in ["49", "101", "-1", "85.5", "\"85\"", "true", "null", "1e2", "4294967396"] {
            let l = load(format!("{{\"version\": 1, \"unreal_internal_resolution\": {bad}}}").as_bytes());
            assert_eq!(l.rejected_keys, VF_CONFIG_KEY_UNREAL_INTERNAL_RESOLUTION, "{bad}");
            assert_ne!(l.status & VF_CONFIG_BLOCKS_SAVE, 0, "{bad}");
            assert_eq!(l.settings, Settings::default(), "{bad}");
        }
        for bad in ["\"dlss\"", "\"TAAU\"", "\"\"", "3", "true", "null", "[\"taau\"]"] {
            let l = load(format!("{{\"version\": 1, \"unreal_resolution_upscaler\": {bad}}}").as_bytes());
            assert_eq!(l.rejected_keys, VF_CONFIG_KEY_UNREAL_RESOLUTION_UPSCALER, "{bad}");
            assert_ne!(l.status & VF_CONFIG_BLOCKS_SAVE, 0, "{bad}");
            assert_eq!(l.settings, Settings::default(), "{bad}");
        }
        assert_eq!(VF_CONFIG_KEY_UNREAL_INTERNAL_RESOLUTION, 1 << 18);
        assert_eq!(VF_CONFIG_KEY_UNREAL_RESOLUTION_UPSCALER, 1 << 19);
    }

    #[test]
    fn the_internal_resolution_roundtrips_and_a_factory_save_writes_both_keys() {
        let mut s = defaults();
        s.auto_engine_presets = true;
        s.unreal_internal_resolution = 85;
        s.unreal_resolution_upscaler = ResolutionUpscaler::Taau;
        let saved = save(b"{\"note\": \"keep\"}", &s).unwrap();
        assert!(saved.contains("\"unreal_internal_resolution\": 85") && saved.contains("\"unreal_resolution_upscaler\": \"taau\""));
        assert!(saved.contains("\"note\""));
        assert_eq!(load(saved.as_bytes()).settings, s);
        assert_eq!(save(saved.as_bytes(), &s).unwrap(), saved);

        let factory = save(b"", &defaults()).unwrap();
        assert!(factory.contains("\"unreal_internal_resolution\": 0") && factory.contains("\"unreal_resolution_upscaler\": \"fxaa\""));
    }

    #[test]
    fn saving_refuses_an_internal_resolution_outside_zero_or_50_to_100() {
        for bad in [1u32, 49, 101, u32::MAX] {
            let mut s = defaults();
            s.unreal_internal_resolution = bad;
            assert_eq!(save(b"", &s), Err(SaveRefused::InvalidSetting(VF_CONFIG_KEY_UNREAL_INTERNAL_RESOLUTION)), "{bad}");
        }
    }

    fn per_game(text: &str) -> Loaded {
        load(format!("{{\"version\": 1, \"unreal_internal_resolution_per_game\": {text}}}").as_bytes())
    }

    #[test]
    fn the_per_game_resolution_is_read_and_saved_back() {
        let l = per_game(r#"{"Octopath.exe": 85, "Other.exe": 0, "Max.exe": 100, "Min.exe": 50}"#);
        assert_eq!((l.status, l.rejected_keys), (0, 0));
        assert_eq!(
            l.settings.unreal_internal_resolution_per_game,
            vec![("Octopath.exe".into(), 85), ("Other.exe".into(), 0), ("Max.exe".into(), 100), ("Min.exe".into(), 50)]
        );
        assert!(load(b"{\"version\": 1}").settings.unreal_internal_resolution_per_game.is_empty());

        let mut s = defaults();
        s.unreal_internal_resolution_per_game = vec![("Octopath.exe".into(), 85), ("Off.exe".into(), 0)];
        let saved = save(b"{\"note\": \"keep\"}", &s).unwrap();
        assert!(saved.contains("\"unreal_internal_resolution_per_game\"") && saved.contains("\"Octopath.exe\": 85"));
        assert_eq!(load(saved.as_bytes()).settings, s);
        assert_eq!(save(saved.as_bytes(), &s).unwrap(), saved);
    }

    #[test]
    fn an_empty_per_game_map_is_written_only_if_the_key_was_already_there() {
        assert!(!save(b"", &defaults()).unwrap().contains("per_game"));
        let mut s = defaults();
        s.unreal_internal_resolution_per_game = vec![("A.exe".into(), 70)];
        let with_key = save(b"", &s).unwrap();
        let emptied = save(with_key.as_bytes(), &defaults()).unwrap();
        assert!(emptied.contains("\"unreal_internal_resolution_per_game\": {}"), "{emptied}");
        assert!(load(emptied.as_bytes()).settings.unreal_internal_resolution_per_game.is_empty());
    }

    #[test]
    fn a_broken_per_game_entry_is_dropped_and_blocks_saving() {
        let bit = VF_CONFIG_KEY_UNREAL_INTERNAL_RESOLUTION_PER_GAME;
        assert_eq!(bit, 1 << 20);
        // name with a path, not an .exe, empty; value out of range, as text, fractional, null, bool; whole key not an object
        for bad in [
            r#"{"C:\\g\\Game.exe": 85}"#, r#"{"..\\Game.exe": 85}"#, r#"{"Game.txt": 85}"#, r#"{"": 85}"#,
            r#"{"Game.exe": 30}"#, r#"{"Game.exe": 101}"#, r#"{"Game.exe": -5}"#, r#"{"Game.exe": "85"}"#,
            r#"{"Game.exe": 85.5}"#, r#"{"Game.exe": null}"#, r#"{"Game.exe": true}"#,
            r#"{"Game.exe": 85, "game.EXE": 70}"#, r#"[]"#, r#""Game.exe""#, "85",
        ] {
            let l = per_game(bad);
            assert_eq!(l.rejected_keys, bit, "{bad}");
            assert_ne!(l.status & VF_CONFIG_BLOCKS_SAVE, 0, "{bad}");
            assert!(l.settings.unreal_internal_resolution_per_game.len() <= 1, "{bad}");
            assert!(save(format!("{{\"version\": 1, \"unreal_internal_resolution_per_game\": {bad}}}").as_bytes(), &defaults()).is_err(), "{bad}");
        }
        // one good entry survives next to a bad one
        let l = per_game(r#"{"Good.exe": 90, "Bad.exe": 30}"#);
        assert_eq!(l.settings.unreal_internal_resolution_per_game, vec![("Good.exe".to_string(), 90)]);
    }

    #[test]
    fn the_per_game_map_holds_at_most_64_entries() {
        let entries = |n: usize| format!("{{{}}}", (0..n).map(|i| format!("\"G{i}.exe\": 80")).collect::<Vec<_>>().join(", "));
        assert_eq!(per_game(&entries(64)).settings.unreal_internal_resolution_per_game.len(), 64);
        let l = per_game(&entries(65));
        assert_eq!(l.rejected_keys, VF_CONFIG_KEY_UNREAL_INTERNAL_RESOLUTION_PER_GAME);
        assert!(l.settings.unreal_internal_resolution_per_game.is_empty());

        let mut s = defaults();
        s.unreal_internal_resolution_per_game = (0..65).map(|i| (format!("G{i}.exe"), 80)).collect();
        assert_eq!(save(b"", &s), Err(SaveRefused::InvalidSetting(VF_CONFIG_KEY_UNREAL_INTERNAL_RESOLUTION_PER_GAME)));
        s.unreal_internal_resolution_per_game.truncate(64);
        assert!(save(b"", &s).is_ok());
    }

    #[test]
    fn saving_refuses_a_bad_per_game_entry() {
        for entry in [("C:\\x\\G.exe", 80u32), ("G.txt", 80), ("G.exe", 30), ("G.exe", 101), ("G.exe", u32::MAX)] {
            let mut s = defaults();
            s.unreal_internal_resolution_per_game = vec![(entry.0.to_string(), entry.1)];
            assert_eq!(save(b"", &s), Err(SaveRefused::InvalidSetting(VF_CONFIG_KEY_UNREAL_INTERNAL_RESOLUTION_PER_GAME)), "{entry:?}");
        }
        let mut s = defaults();
        s.unreal_internal_resolution_per_game = vec![("G.exe".into(), 80), ("g.EXE".into(), 90)];
        assert!(save(b"", &s).is_err(), "case-insensitive duplicate");
    }

    /// Reads `tests/vectors/config_rules.tsv`: one file per row, holding only that key.
    #[test]
    fn values_match_the_shared_vectors() {
        const VECTORS: &str = include_str!("../../../../tests/vectors/config_rules.tsv");
        let mut checked = 0;
        for line in VECTORS.lines().filter(|l| !l.is_empty() && !l.starts_with('#')) {
            let cells: Vec<&str> = line.split('\t').collect();
            assert_eq!(cells.len(), 4, "malformed row: {line}");
            let (id, key, value, expected) = (cells[0], cells[1], cells[2], cells[3]);
            let l = load(vector_file(key, value).as_bytes());
            assert_eq!(l.status & VF_CONFIG_CORRUPT, 0, "{id}: the vector file itself is not JSON");
            let accepted = l.rejected_keys == 0;
            assert_eq!(accepted, expected == "accepted", "{id}: {key} = {value}");
            checked += 1;
        }
        assert!(checked >= 90, "expected at least 90 vectors, found {checked}");
    }

    fn vector_file(key: &str, value: &str) -> String {
        match key {
            "game_exe" => format!("{{\"version\": 1, \"custom_game_exes\": [{value}]}}"),
            "min_free_ram_mb" | "min_standby_mb" | "cooldown_seconds" | "max_game_disk_read_mb_s" => {
                format!("{{\"version\": 1, \"memory\": {{\"{key}\": {value}}}}}")
            }
            _ => format!("{{\"version\": 1, \"{key}\": {value}}}"),
        }
    }

    #[test]
    fn feature_toggles_default_true_reject_wrong_type_and_round_trip() {
        let missing = load(br#"{"version": 1}"#);
        assert_eq!(missing.status, 0);
        assert_eq!(missing.rejected_keys, 0);
        assert!(missing.settings.background_isolation);
        assert!(missing.settings.game_priority_boost);
        assert!(missing.settings.flip_model_upgrade);
        assert!(missing.settings.memory_purge);
        assert!(missing.settings.uma_memory_guard);

        let bad = load(br#"{"version": 1, "background_isolation": "no"}"#);
        assert_ne!(bad.status & VF_CONFIG_KEY_REJECTED, 0);
        assert_eq!(bad.rejected_keys, VF_CONFIG_KEY_BACKGROUND_ISOLATION);
        assert!(bad.settings.background_isolation);

        let custom = Settings {
            background_isolation: false,
            game_priority_boost: false,
            flip_model_upgrade: false,
            memory_purge: false,
            uma_memory_guard: false,
            ..Settings::default()
        };
        let saved = save(br#"{"version": 1}"#, &custom).expect("save should succeed");
        for key in ["background_isolation", "game_priority_boost", "flip_model_upgrade", "memory_purge", "uma_memory_guard"] {
            assert!(saved.contains(key), "saved config missing {key}");
        }
        let reloaded = load(saved.as_bytes());
        assert_eq!(reloaded.status, 0);
        assert_eq!(reloaded.rejected_keys, 0);
        assert_eq!(reloaded.settings, custom);
    }

    mod properties {
        use super::super::*;
        use proptest::prelude::*;

        proptest! {
            #[test]
            fn load_never_panics(bytes in prop::collection::vec(any::<u8>(), 0..512)) {
                let _ = load(&bytes);
            }

            #[test]
            fn what_load_reads_from_a_saved_file_is_what_was_saved(
                poll in 250u32..=60_000, cooldown in 10u32..=3600, restrict in any::<bool>(),
                disk in 1u64..=100_000, names in prop::collection::vec("[A-Za-z0-9 _-]{1,20}", 0..5),
                note in any::<String>(),
            ) {
                let names: Vec<String> = names.into_iter().map(|n| format!("x{}.exe", n.trim())).collect();
                let s = Settings { poll_interval_ms: poll, cooldown_seconds: cooldown, restrict_game_cpu_sets: restrict,
                    max_game_disk_read_mb_s: disk, custom_game_exes: names, ..Settings::default() };
                let original = json_text::write_pretty(&Value::Object(vec![("note".into(), Value::String(note.clone()))]));
                let text = save(original.as_bytes(), &s).unwrap();
                let l = load(text.as_bytes());
                prop_assert_eq!(l.status, 0);
                prop_assert_eq!(&l.settings, &s);
                let written = json_text::parse(text.as_bytes()).unwrap();
                prop_assert_eq!(written.get("note"), Some(&Value::String(note)));
            }
        }
    }
}
