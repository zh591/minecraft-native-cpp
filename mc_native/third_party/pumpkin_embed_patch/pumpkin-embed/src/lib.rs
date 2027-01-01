use pumpkin::data::VanillaData;
use pumpkin::{PumpkinServer, reset_stop_state, stop_server};
use pumpkin_config::{AdvancedConfiguration, BasicConfiguration};
use pumpkin_data::dimension::Dimension as DataDimension;
use pumpkin_util::world_seed::Seed;
use pumpkin_util::{Difficulty, GameMode, PermissionLvl, random};
use pumpkin_world::generation::generator::{GeneratorInit, VanillaGenerator};
use pumpkin_world::world_info::anvil::{AnvilLevelInfo, LEVEL_DAT_FILE_NAME};
use pumpkin_world::world_info::{
    Dimension as InfoDimension, Generator, GeneratorSettings, LevelData, WorldInfoWriter,
};
use std::ffi::CStr;
use std::net::{IpAddr, Ipv4Addr, SocketAddr};
use std::os::raw::{c_char, c_int};
use std::path::Path;
use std::sync::atomic::{AtomicBool, AtomicU16, Ordering};
use std::sync::{Arc, Condvar, Mutex, Once};
use std::thread::JoinHandle;
use std::time::Duration;

static GLOBAL_INIT: Once = Once::new();
static RUNNING: AtomicBool = AtomicBool::new(false);
static BOUND_PORT: AtomicU16 = AtomicU16::new(0);
static SERVER_THREAD: Mutex<Option<JoinHandle<()>>> = Mutex::new(None);

#[repr(C)]
#[derive(Clone, Copy)]
pub struct PumpkinWorldOptions {
    pub gamemode: c_int,          // 0=Survival, 1=Creative, 2=Adventure, 3=Spectator
    pub difficulty: c_int,        // 0=Peaceful, 1=Easy, 2=Normal, 3=Hard
    pub hardcore: c_int,          // 0/1
    pub allow_cheats: c_int,      // 0/1
    pub world_type: c_int,        // 0=Default noise, 1=Superflat Grass, 2=Superflat Redstone
    pub allow_nether: c_int,      // 0/1
    pub allow_end: c_int,         // 0/1
    pub keep_inventory: c_int,    // 0/1
    pub advance_time: c_int,      // 0/1
    pub advance_weather: c_int,   // 0/1
    pub spawn_mobs: c_int,        // 0/1
    pub mob_griefing: c_int,      // 0/1
    pub natural_regen: c_int,     // 0/1
    pub immediate_respawn: c_int, // 0/1
    pub random_tick_speed: c_int, // >= 0 (default 3)
}

impl Default for PumpkinWorldOptions {
    fn default() -> Self {
        Self {
            gamemode: 0,
            difficulty: 2,
            hardcore: 0,
            allow_cheats: 1,
            world_type: 0,
            allow_nether: 1,
            allow_end: 1,
            keep_inventory: 0,
            advance_time: 1,
            advance_weather: 1,
            spawn_mobs: 1,
            mob_griefing: 1,
            natural_regen: 1,
            immediate_respawn: 0,
            random_tick_speed: 3,
        }
    }
}

fn init_globals_once() {
    GLOBAL_INIT.call_once(|| {
        let _ = rustls::crypto::ring::default_provider().install_default();
        let builder = rayon::ThreadPoolBuilder::new()
            .thread_name(|i| format!("Rayon-Worker-{i}"));
        #[cfg(target_os = "android")]
        let builder = {
            let threads = std::thread::available_parallelism()
                .map(|n| n.get().clamp(2, 4))
                .unwrap_or(2);
            builder.num_threads(threads)
        };
        let _ = builder.build_global();
    });
}

fn parse_seed(seed_str: &str) -> Seed {
    let trimmed = seed_str.trim();
    if trimmed.is_empty() {
        return Seed(random::get_seed());
    }
    if let Ok(v) = trimmed.parse::<i64>() {
        return Seed(v as u64);
    }
    // Java String.hashCode() matching Vanilla Minecraft string seeds
    let mut h: i32 = 0;
    for cu in trimmed.encode_utf16() {
        h = h.wrapping_mul(31).wrapping_add(cu as i32);
    }
    Seed(h as i64 as u64)
}

fn map_gamemode(gm: c_int) -> GameMode {
    match gm {
        1 => GameMode::Creative,
        2 => GameMode::Adventure,
        3 => GameMode::Spectator,
        _ => GameMode::Survival,
    }
}

fn map_difficulty(diff: c_int) -> Difficulty {
    match diff {
        0 => Difficulty::Peaceful,
        1 => Difficulty::Easy,
        3 => Difficulty::Hard,
        _ => Difficulty::Normal,
    }
}

fn write_initial_world_info_if_new(world_dir: &Path, seed: Seed, opts: PumpkinWorldOptions) {
    if world_dir.join(LEVEL_DAT_FILE_NAME).exists() {
        return;
    }

    let is_hardcore = opts.hardcore != 0;
    let mut data = if opts.world_type == 1 || opts.world_type == 2 {
        let mut d = LevelData::default(seed);
        d.spawn_x = 0;
        d.spawn_z = 0;
        let (biome, layers, spawn_y) = if opts.world_type == 2 {
            (
                "minecraft:desert",
                serde_json::json!([
                    { "block": "minecraft:bedrock", "height": 1 },
                    { "block": "minecraft:stone", "height": 3 },
                    { "block": "minecraft:sandstone", "height": 52 }
                ]),
                -8,
            )
        } else {
            (
                "minecraft:plains",
                serde_json::json!([
                    { "block": "minecraft:bedrock", "height": 1 },
                    { "block": "minecraft:dirt", "height": 2 },
                    { "block": "minecraft:grass_block", "height": 1 }
                ]),
                -60,
            )
        };
        d.spawn_y = spawn_y;
        d.world_gen_settings.dimensions.insert(
            "minecraft:overworld".to_string(),
            InfoDimension {
                dimension_type: "minecraft:overworld".to_string(),
                generator: Generator {
                    generator_type: "minecraft:flat".to_string(),
                    biome_source: None,
                    settings: Some(GeneratorSettings::Compound(serde_json::json!({
                        "biome": biome,
                        "layers": layers
                    }))),
                },
            },
        );
        d
    } else {
        let overworld_gen = VanillaGenerator::new(seed, DataDimension::OVERWORLD);
        LevelData::from_world_generator(seed, &overworld_gen)
    };

    data.difficulty = if is_hardcore {
        Difficulty::Hard
    } else {
        map_difficulty(opts.difficulty)
    };
    data.difficulty_locked = is_hardcore;
    data.allow_commands = opts.allow_cheats != 0;

    data.game_rules.keep_inventory = opts.keep_inventory != 0;
    data.game_rules.advance_time = opts.advance_time != 0;
    data.game_rules.advance_weather = opts.advance_weather != 0;
    data.game_rules.spawn_mobs = opts.spawn_mobs != 0;
    data.game_rules.mob_griefing = opts.mob_griefing != 0;
    data.game_rules.natural_health_regeneration = opts.natural_regen != 0;
    data.game_rules.immediate_respawn = opts.immediate_respawn != 0;
    data.game_rules.random_tick_speed = opts.random_tick_speed.max(0) as i64;

    let _ = AnvilLevelInfo.write_world_info(&data, world_dir);
}

/// Start the embedded Pumpkin 26.2 server with rich singleplayer world options.
/// Returns bound TCP port (> 0) on success, or negative error code on failure.
#[unsafe(no_mangle)]
pub extern "C" fn pumpkin_embed_start_ex(
    world_dir: *const c_char,
    preferred_port: u16,
    seed_str: *const c_char,
    opts_ptr: *const PumpkinWorldOptions,
) -> c_int {
    if world_dir.is_null() {
        return -1;
    }

    // Stop any previous embedded instance cleanly first
    pumpkin_embed_stop();

    let world_dir_s = unsafe { CStr::from_ptr(world_dir) }
        .to_string_lossy()
        .into_owned();
    if world_dir_s.is_empty() {
        return -2;
    }
    let seed_s = if seed_str.is_null() {
        String::new()
    } else {
        unsafe { CStr::from_ptr(seed_str) }
            .to_string_lossy()
            .into_owned()
    };

    let opts = if opts_ptr.is_null() {
        PumpkinWorldOptions::default()
    } else {
        unsafe { *opts_ptr }
    };

    if std::fs::create_dir_all(&world_dir_s).is_err() {
        return -3;
    }

    init_globals_once();
    reset_stop_state();

    let seed = parse_seed(&seed_s);
    write_initial_world_info_if_new(Path::new(&world_dir_s), seed, opts);

    let is_hardcore = opts.hardcore != 0;
    let perm_lvl = if opts.allow_cheats != 0 {
        PermissionLvl::Four
    } else {
        PermissionLvl::Zero
    };

    let mut basic = BasicConfiguration::default();
    basic.default_level_name = world_dir_s;
    basic.seed = seed;
    basic.hardcore = is_hardcore;
    basic.default_gamemode = if is_hardcore {
        GameMode::Survival
    } else {
        map_gamemode(opts.gamemode)
    };
    basic.default_difficulty = if is_hardcore {
        Difficulty::Hard
    } else {
        map_difficulty(opts.difficulty)
    };
    basic.allow_nether = opts.allow_nether != 0;
    basic.allow_end = opts.allow_end != 0;
    basic.op_permission_level = perm_lvl;
    basic.force_gamemode = false;
    basic.use_favicon = false;
    basic.allow_chat_reports = false;
    basic.white_list = false;
    basic.enforce_whitelist = false;

    let mut adv = AdvancedConfiguration::default();
    adv.logging.enabled = false;
    adv.logging.file.clear();
    adv.commands.use_console = false;
    adv.commands.use_tty = false;
    adv.commands.log_console = false;
    adv.commands.default_op_level = perm_lvl;
    adv.plugins.enabled = false;
    adv.plugins.hot_reload = false;
    adv.networking.java.enabled = true;
    adv.networking.java.online_mode = false;
    adv.networking.java.encryption = false;
    adv.networking.java.address =
        SocketAddr::new(IpAddr::V4(Ipv4Addr::LOCALHOST), preferred_port);
    adv.networking.bedrock.enabled = false;
    adv.networking.bedrock.nethernet.enabled = false;
    adv.networking.rcon.enabled = false;
    adv.networking.query.enabled = false;
    adv.networking.lan_broadcast.enabled = false;
    #[cfg(target_os = "android")]
    {
        adv.networking.java.view_distance =
            std::num::NonZero::new(8).unwrap_or(std::num::NonZero::<u8>::MIN);
        adv.networking.java.simulation_distance =
            std::num::NonZero::new(5).unwrap_or(std::num::NonZero::<u8>::MIN);
    }

    let ready_pair = Arc::new((Mutex::new(None::<Result<u16, String>>), Condvar::new()));
    let ready_pair_bg = Arc::clone(&ready_pair);

    let handle = std::thread::Builder::new()
        .name("Pumpkin-Embed-Main".into())
        .spawn(move || {
            let mut rt_builder = tokio::runtime::Builder::new_multi_thread();
            rt_builder.enable_all().thread_name("Pumpkin-Tokio");
            #[cfg(target_os = "android")]
            rt_builder.worker_threads(2);
            let rt = match rt_builder.build() {
                Ok(rt) => rt,
                Err(e) => {
                    let (lk, cv) = &*ready_pair_bg;
                    if let Ok(mut g) = lk.lock() {
                        *g = Some(Err(format!("tokio build failed: {e}")));
                        cv.notify_all();
                    }
                    return;
                }
            };

            rt.block_on(async move {
                let vanilla_data = VanillaData::empty_in_memory();
                let server = match PumpkinServer::new_embedded(basic, adv, vanilla_data).await {
                    Ok(s) => s,
                    Err(e) => {
                        let (lk, cv) = &*ready_pair_bg;
                        if let Ok(mut g) = lk.lock() {
                            *g = Some(Err(e));
                            cv.notify_all();
                        }
                        return;
                    }
                };

                let port = server
                    .tcp_listener
                    .as_ref()
                    .and_then(|l| l.local_addr().ok())
                    .map(|a| a.port())
                    .unwrap_or(0);
                if port == 0 {
                    let (lk, cv) = &*ready_pair_bg;
                    if let Ok(mut g) = lk.lock() {
                        *g = Some(Err("bound port was 0".to_string()));
                        cv.notify_all();
                    }
                    return;
                }

                BOUND_PORT.store(port, Ordering::Release);
                RUNNING.store(true, Ordering::Release);
                {
                    let (lk, cv) = &*ready_pair_bg;
                    if let Ok(mut g) = lk.lock() {
                        *g = Some(Ok(port));
                        cv.notify_all();
                    }
                }

                server.start().await;
                RUNNING.store(false, Ordering::Release);
                BOUND_PORT.store(0, Ordering::Release);
            });
        });

    let handle = match handle {
        Ok(h) => h,
        Err(_) => return -4,
    };

    let (lk, cv) = &*ready_pair;
    let guard = match lk.lock() {
        Ok(g) => g,
        Err(_) => return -5,
    };
    let timeout = if cfg!(target_os = "android") {
        Duration::from_secs(30)
    } else {
        Duration::from_secs(15)
    };
    let res = cv.wait_timeout_while(guard, timeout, |st| st.is_none());
    let port_res = match res {
        Ok((g, _)) => g.clone(),
        Err(_) => None,
    };

    match port_res {
        Some(Ok(port)) => {
            if let Ok(mut slot) = SERVER_THREAD.lock() {
                *slot = Some(handle);
            }
            port as c_int
        }
        Some(Err(_)) => {
            let _ = handle.join();
            RUNNING.store(false, Ordering::Release);
            BOUND_PORT.store(0, Ordering::Release);
            -6
        }
        None => {
            stop_server();
            if let Ok(mut slot) = SERVER_THREAD.lock() {
                *slot = Some(handle);
            }
            -7
        }
    }
}

/// Legacy FFI entry point (delegates to pumpkin_embed_start_ex with default options).
#[unsafe(no_mangle)]
pub extern "C" fn pumpkin_embed_start(
    world_dir: *const c_char,
    preferred_port: u16,
    seed_str: *const c_char,
    gamemode: c_int,
    difficulty: c_int,
) -> c_int {
    let mut opts = PumpkinWorldOptions::default();
    opts.gamemode = gamemode;
    opts.difficulty = difficulty;
    pumpkin_embed_start_ex(world_dir, preferred_port, seed_str, &opts)
}

/// Stop the embedded server and wait for all chunks and player data to flush to disk.
#[unsafe(no_mangle)]
pub extern "C" fn pumpkin_embed_stop() -> c_int {
    let handle = SERVER_THREAD.lock().ok().and_then(|mut s| s.take());
    if handle.is_some() || RUNNING.load(Ordering::Acquire) {
        stop_server();
        if let Some(h) = handle {
            let _ = h.join();
        }
        RUNNING.store(false, Ordering::Release);
        BOUND_PORT.store(0, Ordering::Release);
    }
    0
}

#[unsafe(no_mangle)]
pub extern "C" fn pumpkin_embed_is_running() -> c_int {
    if RUNNING.load(Ordering::Acquire) { 1 } else { 0 }
}

#[unsafe(no_mangle)]
pub extern "C" fn pumpkin_embed_port() -> u16 {
    BOUND_PORT.load(Ordering::Acquire)
}
