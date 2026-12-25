#![allow(unused)]

use std::{error::Error, sync::Arc, time::Instant};

use patternsleuth::resolvers::{
    futures::join,
    impl_collector,
    unreal::{
        engine_version::{BuildConfiguration, EngineVersion, Stats},
        fname::{FNameCtorWchar, FNameToString},
        ftext::FTextFString,
        gmalloc::GMalloc,
        guobject_array::GUObjectArray,
        static_construct_object::StaticConstructObjectInternal,
        fuobject_hash_tables::{FUObjectHashTablesGet, FUObjectHashTablesSingleton},
        kismet::GNatives,
        ConsoleManagerSingleton,
        game_loop::UGameEngineTick,
    },
    ResolveError,
};

impl_collector! {
    #[derive(Debug, PartialEq)]
    struct UE4SSResolution {
        guobject_array: GUObjectArray,
        fname_tostring: FNameToString,
        fname_ctor_wchar: FNameCtorWchar,
        gmalloc: GMalloc,
        static_construct_object_internal: StaticConstructObjectInternal,
        ftext_fstring: FTextFString,
        engine_version: EngineVersion,
        fuobject_hash_tables_get: FUObjectHashTablesGet,
        fuobject_hash_tables_singleton: FUObjectHashTablesSingleton,
        gnatives: GNatives,
        console_manager_singleton: ConsoleManagerSingleton,
        gameengine_tick: UGameEngineTick,
        build_configuration: BuildConfiguration,
        stats: Stats,
    }
}

#[repr(C)]
pub struct LogLevel(extern "C" fn(*const u16));
impl LogLevel {
    fn log(&self, msg: impl AsRef<str>) {
        let wchar: Vec<u16> = msg.as_ref().encode_utf16().chain([0]).collect();
        (self.0)(wchar.as_ptr())
    }
}

#[repr(C)]
pub struct PsCtx {
    default: LogLevel,
    normal: LogLevel,
    verbose: LogLevel,
    warning: LogLevel,
    error: LogLevel,
    config: PsScanConfig,
}

macro_rules! _log_level {
    ($level:ident, $ctx:ident) => { $ctx.$level.log("") };
    ($level:ident, $ctx:ident, $($arg:tt)*) => { $ctx.$level.log(format!($($arg)*)) };
}
macro_rules! default { ($ctx:ident $($arg:tt)*) => { _log_level!(default, $ctx $($arg)*) }; }
macro_rules! normal { ($ctx:ident $($arg:tt)*) => { _log_level!(normal, $ctx $($arg)*) }; }
macro_rules! verbose { ($ctx:ident $($arg:tt)*) => { _log_level!(verbose, $ctx $($arg)*) }; }
macro_rules! warning { ($ctx:ident $($arg:tt)*) => { _log_level!(warning, $ctx $($arg)*) }; }
macro_rules! error { ($ctx:ident $($arg:tt)*) => { _log_level!(error, $ctx $($arg)*) }; }

#[repr(C)]
pub struct PsEngineVersion {
    major: u16,
    minor: u16,
}

#[repr(C)]
pub struct PsScanConfig {
    guobject_array: bool,
    fname_tostring: bool,
    fname_ctor_wchar: bool,
    gmalloc: bool,
    static_construct_object_internal: bool,
    ftext_fstring: bool,
    engine_version: bool,
    fuobject_hash_tables_get: bool,
    gnatives: bool,
    console_manager_singleton: bool,
    gameengine_tick: bool,
    build_configuration: bool,
    stats: bool,
}

#[repr(C)]
pub struct PsScanResults {
    guobject_array: u64,
    fname_tostring: u64,
    fname_ctor_wchar: u64,
    gmalloc: u64,
    static_construct_object_internal: u64,
    ftext_fstring: u64,
    engine_version: PsEngineVersion,
    fuobject_hash_tables_get: u64,
    gnatives: u64,
    console_manager_singleton: u64,
    gameengine_tick: u64,
    // 0 unknown, 1 shipping, 2 development, 3 test
    build_configuration: u32,
    // 0 unknown, 1 off, 2 on. Independent of the configuration, any target can force STATS back on.
    stats: u32,
}

#[derive(Debug, Default)]
struct ScanErrors(Vec<Box<dyn Error>>);
impl std::error::Error for ScanErrors {}
impl std::fmt::Display for ScanErrors {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        write!(f, "ScanError")
    }
}

pub fn ps_scan_internal(ctx: &PsCtx, results: &mut PsScanResults) -> Result<(), Box<dyn Error>> {
    default!(ctx, "Reading image");

    let exe = patternsleuth::process::internal::read_image()?;

    default!(ctx, "Starting scan");
    let before = Instant::now();
    let resolution = exe.resolve(UE4SSResolution::resolver())?;
    default!(ctx, "Scan finished in {:?}", before.elapsed());

    let mut errors = ScanErrors::default();

    macro_rules! handle {
        ($member:ident, $name:literal, $lua:literal) => {
            handle!($member, $name, $lua, false);
        };
        ($member:ident, $name:literal, $lua:literal, $optional:expr) => {
            if ctx.config.$member {
                match resolution.$member {
                    Ok(res) => {
                        default!(ctx, "Found {}: 0x{:x?}", $name, res.0);
                        results.$member = res.0;
                    }
                    Err(err) => {
                        warning!(ctx, "Failed to find {}: {err}", $name);
                        warning!(
                            ctx,
                            "You can supply your own AOB in 'UE4SS_Signatures/{}'",
                            $lua
                        );
                        results.$member = 0;
                        // Only add to `errors` if it's not optional:
                        if !$optional {
                            errors.0.push(Box::new(err));
                        }
                    }
                }
            }
        };
    }
    if ctx.config.engine_version {
        match resolution.engine_version {
            Ok(res) => {
                default!(ctx, "Found EngineVersion: {}", res);
                results.engine_version.major = res.major;
                results.engine_version.minor = res.minor;
            }
            Err(err) => {
                warning!(ctx, "Failed to find EngineVersion: {err}");
                warning!(
                    ctx,
                    "You need to override the engine version in 'UE4SS-settings.ini'."
                );
                errors.0.push(Box::new(err));
            }
        }
    }
    if ctx.config.build_configuration {
        match resolution.build_configuration.as_deref() {
            Ok(BuildConfiguration::Shipping) => {
                default!(ctx, "Found BuildConfiguration: Shipping");
                results.build_configuration = 1;
            }
            Ok(BuildConfiguration::Development) => {
                default!(ctx, "Found BuildConfiguration: Development");
                results.build_configuration = 2;
            }
            Ok(BuildConfiguration::Test) => {
                default!(ctx, "Found BuildConfiguration: Test");
                results.build_configuration = 3;
            }
            Err(err) => {
                warning!(ctx, "Failed to find BuildConfiguration: {err}");
                results.build_configuration = 0;
            }
        }
    }
    if ctx.config.stats {
        match resolution.stats.as_deref() {
            Ok(Stats::Off) => {
                default!(ctx, "Found Stats: Off");
                results.stats = 1;
            }
            Ok(Stats::On) => {
                default!(ctx, "Found Stats: On");
                results.stats = 2;
            }
            Err(err) => {
                warning!(ctx, "Failed to find Stats: {err}");
                results.stats = 0;
            }
        }
    }
    handle!(guobject_array, "GUObjectArray", "GUObjectArray.lua");
    handle!(gmalloc, "GMalloc", "GMalloc.lua");
    handle!(fname_tostring, "FName::ToString", "FName_ToString.lua", true);
    handle!(
        fname_ctor_wchar,
        "FName::FName(wchar_t*)",
        "FName_Constructor.lua"
    );
    handle!(
        static_construct_object_internal,
        "StaticConstructObject_Internal",
        "StaticConstructObject.lua"
    );
    handle!(
        ftext_fstring,
        "FText::FText(FString&&)",
        "FText_Constructor.lua",
        true
    );
    
    match (&resolution.fuobject_hash_tables_get, &resolution.fuobject_hash_tables_singleton) {
        // Some games have no Get function because it was inlined.
        // UE4SS also accepts the address of the tables themselves.
        (Err(_), Ok(res)) if ctx.config.fuobject_hash_tables_get => {
            default!(ctx, "Found FUObjectHashTables: 0x{:x?}", res.0);
            results.fuobject_hash_tables_get = res.0;
        }
        _ => handle!(
            fuobject_hash_tables_get,
            "FUObjectHashTables::Get()",
            "GUObjectHashTables.lua",
            true
        ),
    }
    
    handle!(
        gnatives,
        "GNatives",
        "GNatives.lua",
        true
    );
    
    handle!(
        console_manager_singleton,
        "ConsoleManagerSingleton",
        "ConsoleManager.lua",
        true
    );

    handle!(
        gameengine_tick,
        "GameEngineTick",
        "GameEngineTick.lua",
        true
    );

    if errors.0.is_empty() {
        Ok(())
    } else {
        Err(Box::new(errors))
    }
}

#[no_mangle]
pub extern "C" fn ps_scan(ctx: &PsCtx, results: &mut PsScanResults) -> bool {
    if let Err(_err) = ps_scan_internal(ctx, results) {
        warning!(ctx, "Scan failed\n");
        false
    } else {
        true
    }
}
