use serde::{Deserialize, Serialize};

#[derive(Debug, Clone, Copy, PartialEq, Eq, PartialOrd, Ord, Serialize, Deserialize, Default)]
pub enum Severity {
    #[default]
    Idle,
    Ok,
    Warn,
    Crit,
}

#[derive(Debug, Clone, Default, Serialize, Deserialize)]
pub struct RawPipelineNode {
    pub name: String,
    #[serde(alias = "total_ns")]
    pub total_us: u64,
    pub total_count: u64,
    #[serde(alias = "max_ns")]
    pub max_us: u64,
}

#[derive(Debug, Clone, Default, Serialize, Deserialize)]
pub struct RawFilter {
    pub uuid: String,
    pub name: String,
    pub id: String,
    pub display_type: String,
    pub enabled: bool,
    pub is_video: bool,
    pub is_audio: bool,
    #[serde(default)]
    pub tick_ms: f64,
    #[serde(default)]
    pub render_cpu_ms: f64,
    #[serde(default)]
    pub render_gpu_ms: f64,
}

#[derive(Debug, Clone, Default, Serialize, Deserialize)]
pub struct RawSource {
    pub uuid: String,
    pub name: String,
    pub id: String,
    pub display_type: String,
    pub active: bool,
    pub showing: bool,
    pub muted: bool,
    pub width: u32,
    pub height: u32,
    #[serde(default)]
    pub rendered_width: u32,
    #[serde(default)]
    pub rendered_height: u32,
    pub in_current_scene: bool,
    #[serde(default)]
    pub scenes: Vec<String>,
    #[serde(default)]
    pub filters: Vec<RawFilter>,
    pub has_video: bool,
    pub has_audio: bool,
    #[serde(default)]
    pub tick_ms: f64,
    #[serde(default)]
    pub tick_max_ms: f64,
    #[serde(default)]
    pub render_cpu_ms: f64,
    #[serde(default)]
    pub render_cpu_max_ms: f64,
    #[serde(default)]
    pub render_gpu_ms: f64,
    #[serde(default)]
    pub render_gpu_max_ms: f64,
    #[serde(default)]
    pub async_input_fps: f64,
    #[serde(default)]
    pub async_rendered_fps: f64,
    #[serde(default)]
    pub is_browser: bool,
    #[serde(default)]
    pub browser_shutdown_hidden: bool,
    #[serde(default)]
    pub browser_url: String,
    #[serde(default)]
    pub browser_fps: u32,
    #[serde(default)]
    pub is_media: bool,
    #[serde(default)]
    pub media_state: String,
    #[serde(default)]
    pub media_close_inactive: bool,
    #[serde(default)]
    pub missing_files: u32,
    #[serde(default)]
    pub is_capture: bool,
}

#[derive(Debug, Clone, Default, Serialize, Deserialize)]
pub struct RawScene {
    pub uuid: String,
    pub name: String,
    pub is_current: bool,
    pub is_preview: bool,
    #[serde(default)]
    pub source_uuids: Vec<String>,
    #[serde(default)]
    pub filters: Vec<RawFilter>,
    #[serde(default)]
    pub tick_ms: f64,
    #[serde(default)]
    pub render_cpu_ms: f64,
    #[serde(default)]
    pub render_gpu_ms: f64,
}

#[derive(Debug, Clone, Default, Serialize, Deserialize)]
pub struct RawProcess {
    pub pid: u32,
    pub parent_pid: u32,
    pub name: String,
    pub role: String,
    pub cpu_pct: f64,
    pub ram_mb: f64,
    pub threads: u32,
    pub handles: u32,
}

#[derive(Debug, Clone, Default, Serialize, Deserialize)]
pub struct RawResMonSnapshot {
    pub timestamp_ms: u64,
    pub target_fps: f64,
    #[serde(default)]
    pub profiler_available: bool,
    #[serde(default)]
    pub current_scene: String,
    #[serde(default)]
    pub pipeline: Vec<RawPipelineNode>,
    #[serde(default)]
    pub sources: Vec<RawSource>,
    #[serde(default)]
    pub scenes: Vec<RawScene>,
    #[serde(default)]
    pub processes: Vec<RawProcess>,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct PipelineStage {
    pub key: String,
    pub label: String,
    pub avg_ms: f64,
    pub max_ms: f64,
    pub budget_pct: f64,
    pub severity: Severity,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct SourceRow {
    pub uuid: String,
    pub name: String,
    pub id: String,
    pub display_type: String,
    pub state: String,
    pub active: bool,
    pub showing: bool,
    pub muted: bool,
    pub has_video: bool,
    pub has_audio: bool,
    pub in_current_scene: bool,
    pub is_browser: bool,
    pub is_media: bool,
    pub scenes_text: String,
    pub scene_count: u32,
    pub width: u32,
    pub height: u32,
    pub rendered_width: u32,
    pub rendered_height: u32,
    pub res_text: String,
    pub est_vram_mb: f64,
    pub vram_norm: f64,
    pub cpu_ms: f64,
    pub cpu_peak_ms: f64,
    pub gpu_ms: f64,
    pub gpu_peak_ms: f64,
    pub total_ms: f64,
    pub frame_pct: f64,
    pub frame_norm: f64,
    #[serde(default)]
    pub frame_history: Vec<f32>,
    pub async_input_fps: f64,
    pub async_rendered_fps: f64,
    pub browser_url: String,
    pub downscale_ratio: f64,
    pub enabled_filters: u32,
    pub total_filters: u32,
    pub issues: Vec<String>,
    pub issues_text: String,
    pub quick_fix: String,
    pub quick_fix_label: String,
    pub severity: Severity,
    pub impact_score: f64,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct SceneRow {
    pub uuid: String,
    pub name: String,
    pub status: String,
    pub is_current: bool,
    pub source_count: u32,
    pub active_count: u32,
    pub filter_count: u32,
    pub est_vram_mb: f64,
    pub vram_norm: f64,
    pub cpu_ms: f64,
    pub gpu_ms: f64,
    pub total_ms: f64,
    pub frame_pct: f64,
    pub frame_norm: f64,
    #[serde(default)]
    pub frame_history: Vec<f32>,
    pub capture_count: u32,
    pub issue_count: u32,
    pub heaviest_source: String,
    pub severity: Severity,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct FilterRow {
    pub uuid: String,
    pub parent_uuid: String,
    pub parent_name: String,
    pub name: String,
    pub id: String,
    pub display_type: String,
    pub kind: String,
    pub enabled: bool,
    pub parent_active: bool,
    pub cpu_ms: f64,
    pub gpu_ms: f64,
    pub total_ms: f64,
    pub frame_pct: f64,
    pub frame_norm: f64,
    #[serde(default)]
    pub frame_history: Vec<f32>,
    pub severity: Severity,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct ProcessRow {
    pub pid: u32,
    pub parent_pid: u32,
    pub name: String,
    pub role: String,
    pub cpu_pct: f64,
    pub ram_mb: f64,
    pub ram_norm: f64,
    pub ram_slope_mb_per_min: f64,
    pub threads: u32,
    pub handles: u32,
    pub severity: Severity,
    pub issues: Vec<String>,
    pub issues_text: String,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct ResMonSummary {
    pub total_sources: u32,
    pub active_sources: u32,
    pub hidden_running: u32,
    pub total_filters: u32,
    pub enabled_filters: u32,
    pub total_est_vram_mb: f64,
    pub total_ram_mb: f64,
    pub total_cpu_pct: f64,
    pub browser_proc_count: u32,
    pub browser_ram_mb: f64,
    pub issue_count: u32,
    pub profiler_available: bool,
    pub overall: Severity,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct ResMonView {
    pub current_scene: String,
    pub frame_budget_ms: f64,
    pub pipeline: Vec<PipelineStage>,
    pub sources: Vec<SourceRow>,
    pub scenes: Vec<SceneRow>,
    pub filters: Vec<FilterRow>,
    pub processes: Vec<ProcessRow>,
    pub summary: ResMonSummary,
}
