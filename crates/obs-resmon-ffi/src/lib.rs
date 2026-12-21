use resmon_core::{
    compile_svg_path, format_resource_report, load_config, save_config, ui_icon, RawResMonSnapshot,
    ResMonConfig, ResMonEngine, ResMonView,
};
use std::ffi::{c_char, CStr, CString};
use std::path::PathBuf;
use std::sync::Mutex;

struct ResMonRuntime {
    config_path: Option<PathBuf>,
    config: ResMonConfig,
    engine: ResMonEngine,
    last_view: Option<ResMonView>,
}

static STATE: Mutex<Option<ResMonRuntime>> = Mutex::new(None);

fn into_c_string(s: String) -> *mut c_char {
    CString::new(s)
        .unwrap_or_else(|_| CString::new("{}").expect("valid json"))
        .into_raw()
}

fn read_c_str<'a>(ptr: *const c_char) -> &'a str {
    if ptr.is_null() {
        return "";
    }
    unsafe { CStr::from_ptr(ptr) }.to_str().unwrap_or("")
}

fn err_json(msg: impl Into<String>) -> *mut c_char {
    into_c_string(serde_json::json!({ "ok": false, "error": msg.into() }).to_string())
}

/// # Safety
/// `ptr` must be null or a pointer previously returned by this library and not yet freed.
#[no_mangle]
pub unsafe extern "C" fn resmon_free_string(ptr: *mut c_char) {
    if !ptr.is_null() {
        let _ = CString::from_raw(ptr);
    }
}

#[no_mangle]
pub extern "C" fn resmon_init(config_path_utf8: *const c_char) {
    let raw = read_c_str(config_path_utf8);
    let (cfg_path, cfg) = if raw.is_empty() {
        (None, ResMonConfig::default())
    } else {
        let p = PathBuf::from(raw);
        let c = load_config(&p);
        (Some(p), c)
    };
    if let Ok(mut guard) = STATE.lock() {
        *guard = Some(ResMonRuntime {
            config_path: cfg_path,
            config: cfg,
            engine: ResMonEngine::new(),
            last_view: None,
        });
    }
}

#[no_mangle]
pub extern "C" fn resmon_shutdown() {
    if let Ok(mut guard) = STATE.lock() {
        *guard = None;
    }
}

#[no_mangle]
pub extern "C" fn resmon_get_config_json() -> *mut c_char {
    let cfg = STATE
        .lock()
        .ok()
        .and_then(|g| g.as_ref().map(|r| r.config.clone()))
        .unwrap_or_default();
    into_c_string(serde_json::to_string(&cfg).unwrap_or_else(|_| "{}".into()))
}

#[no_mangle]
pub extern "C" fn resmon_save_config_json(config_json_utf8: *const c_char) -> *mut c_char {
    let mut cfg: ResMonConfig = match serde_json::from_str(read_c_str(config_json_utf8)) {
        Ok(c) => c,
        Err(e) => return err_json(format!("Invalid config JSON: {e}")),
    };
    cfg.sanitize();
    let Ok(mut guard) = STATE.lock() else {
        return err_json("State lock poisoned.");
    };
    let rt = guard.get_or_insert_with(|| ResMonRuntime {
        config_path: None,
        config: ResMonConfig::default(),
        engine: ResMonEngine::new(),
        last_view: None,
    });
    if let Some(ref path) = rt.config_path {
        if let Err(e) = save_config(path, &cfg) {
            return err_json(e);
        }
    }
    rt.config = cfg.clone();
    into_c_string(serde_json::json!({ "ok": true, "config": cfg }).to_string())
}

#[no_mangle]
pub extern "C" fn resmon_push_snapshot_json(snapshot_json_utf8: *const c_char) -> *mut c_char {
    let snap: RawResMonSnapshot = match serde_json::from_str(read_c_str(snapshot_json_utf8)) {
        Ok(s) => s,
        Err(e) => return err_json(format!("Invalid snapshot JSON: {e}")),
    };
    let Ok(mut guard) = STATE.lock() else {
        return err_json("State lock poisoned.");
    };
    let rt = guard.get_or_insert_with(|| ResMonRuntime {
        config_path: None,
        config: ResMonConfig::default(),
        engine: ResMonEngine::new(),
        last_view: None,
    });
    let view = rt.engine.push_snapshot(&snap, &rt.config);
    rt.last_view = Some(view.clone());
    into_c_string(serde_json::to_string(&view).unwrap_or_else(|_| "{}".into()))
}

#[no_mangle]
pub extern "C" fn resmon_get_view_json() -> *mut c_char {
    let view = STATE
        .lock()
        .ok()
        .and_then(|g| g.as_ref().and_then(|r| r.last_view.clone()));
    match view {
        Some(v) => into_c_string(serde_json::to_string(&v).unwrap_or_else(|_| "{}".into())),
        None => into_c_string("{}".into()),
    }
}

#[no_mangle]
pub extern "C" fn resmon_reset_history() {
    if let Ok(mut guard) = STATE.lock() {
        if let Some(rt) = guard.as_mut() {
            rt.engine.reset_history();
            rt.last_view = None;
        }
    }
}

#[no_mangle]
pub extern "C" fn resmon_copy_report_text() -> *mut c_char {
    let text = STATE
        .lock()
        .ok()
        .and_then(|g| {
            g.as_ref()
                .and_then(|r| r.last_view.as_ref().map(format_resource_report))
        })
        .unwrap_or_else(|| "OBS Resource Monitor: no samples collected yet.".to_string());
    into_c_string(text)
}

#[no_mangle]
pub extern "C" fn resmon_get_ui_icon_ops_json(name_utf8: *const c_char) -> *mut c_char {
    let Some((d, vb)) = ui_icon(read_c_str(name_utf8)) else {
        return into_c_string("[]".to_string());
    };
    match compile_svg_path(d, vb) {
        Ok(ops) => into_c_string(serde_json::to_string(&ops).unwrap_or_else(|_| "[]".into())),
        Err(_) => into_c_string("[]".to_string()),
    }
}
