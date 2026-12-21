use serde::{Deserialize, Serialize};
use std::fs;
use std::path::Path;

fn default_poll_ms() -> u32 {
    1000
}

fn default_tab() -> String {
    "sources".to_string()
}

fn default_true() -> bool {
    true
}

fn default_oversize_ratio() -> f64 {
    2.5
}

fn default_vram_warn_mb() -> f64 {
    64.0
}

fn default_filter_warn() -> u32 {
    4
}

fn default_browser_ram_warn_mb() -> f64 {
    512.0
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct ResMonConfig {
    #[serde(default = "default_poll_ms")]
    pub poll_interval_ms: u32,
    #[serde(default = "default_tab")]
    pub default_tab: String,
    #[serde(default = "default_true")]
    pub show_idle_sources: bool,
    #[serde(default = "default_true")]
    pub enable_gpu_profiler: bool,
    #[serde(default = "default_oversize_ratio")]
    pub oversize_ratio_warn: f64,
    #[serde(default = "default_vram_warn_mb")]
    pub vram_warn_mb: f64,
    #[serde(default = "default_filter_warn")]
    pub filter_warn_count: u32,
    #[serde(default = "default_browser_ram_warn_mb")]
    pub browser_ram_warn_mb: f64,
    #[serde(default)]
    pub header_sources: String,
    #[serde(default)]
    pub header_scenes: String,
    #[serde(default)]
    pub header_filters: String,
    #[serde(default)]
    pub header_processes: String,
}

impl Default for ResMonConfig {
    fn default() -> Self {
        Self {
            poll_interval_ms: default_poll_ms(),
            default_tab: default_tab(),
            show_idle_sources: true,
            enable_gpu_profiler: true,
            oversize_ratio_warn: default_oversize_ratio(),
            vram_warn_mb: default_vram_warn_mb(),
            filter_warn_count: default_filter_warn(),
            browser_ram_warn_mb: default_browser_ram_warn_mb(),
            header_sources: String::new(),
            header_scenes: String::new(),
            header_filters: String::new(),
            header_processes: String::new(),
        }
    }
}

impl ResMonConfig {
    pub fn sanitize(&mut self) {
        self.poll_interval_ms = self.poll_interval_ms.clamp(500, 5000);
        self.oversize_ratio_warn = if self.oversize_ratio_warn.is_finite() {
            self.oversize_ratio_warn.clamp(1.25, 16.0)
        } else {
            default_oversize_ratio()
        };
        self.vram_warn_mb = if self.vram_warn_mb.is_finite() {
            self.vram_warn_mb.clamp(8.0, 4096.0)
        } else {
            default_vram_warn_mb()
        };
        self.filter_warn_count = self.filter_warn_count.clamp(1, 32);
        self.browser_ram_warn_mb = if self.browser_ram_warn_mb.is_finite() {
            self.browser_ram_warn_mb.clamp(64.0, 16_384.0)
        } else {
            default_browser_ram_warn_mb()
        };
        match self.default_tab.as_str() {
            "sources" | "scenes" | "filters" | "processes" => {}
            _ => self.default_tab = default_tab(),
        }
        for hdr in [
            &mut self.header_sources,
            &mut self.header_scenes,
            &mut self.header_filters,
            &mut self.header_processes,
        ] {
            if hdr.len() > 8192 {
                hdr.clear();
            }
        }
    }
}

pub fn load_config(path: &Path) -> ResMonConfig {
    let bak = path.with_extension("json.bak");
    for candidate in [path, bak.as_path()] {
        if let Ok(raw) = fs::read_to_string(candidate) {
            if let Ok(mut cfg) = serde_json::from_str::<ResMonConfig>(&raw) {
                cfg.sanitize();
                return cfg;
            }
        }
    }
    ResMonConfig::default()
}

pub fn save_config(path: &Path, cfg: &ResMonConfig) -> Result<(), String> {
    if let Some(parent) = path.parent() {
        fs::create_dir_all(parent).map_err(|e| format!("Failed to create config dir: {e}"))?;
    }
    let mut clean = cfg.clone();
    clean.sanitize();
    let json = serde_json::to_string_pretty(&clean)
        .map_err(|e| format!("Failed to serialize config: {e}"))?;
    let tmp = path.with_extension("json.tmp");
    let bak = path.with_extension("json.bak");
    fs::write(&tmp, json.as_bytes()).map_err(|e| format!("Failed to write temp config: {e}"))?;
    if path.exists() {
        let _ = fs::copy(path, &bak);
        let _ = fs::remove_file(path);
    }
    fs::rename(&tmp, path).map_err(|e| format!("Failed to commit config atomically: {e}"))?;
    Ok(())
}
