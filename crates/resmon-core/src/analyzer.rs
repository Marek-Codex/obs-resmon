use crate::config::ResMonConfig;
use crate::model::{
    FilterRow, PipelineStage, ProcessRow, RawPipelineNode, RawResMonSnapshot, RawSource,
    ResMonSummary, ResMonView, SceneRow, Severity, SourceRow,
};
use std::collections::{HashMap, VecDeque};

const PIPELINE_SPECS: &[(&str, &str)] = &[
    ("obs_graphics_thread", "Frame"),
    ("tick_sources", "Tick"),
    ("render_video", "Render"),
    ("render_main_texture", "Main Tex"),
    ("gs_flush", "GPU Flush"),
    ("render_displays", "Preview"),
    ("audio_thread", "Audio"),
    ("obs_hotkey_thread", "Hotkeys"),
];

const MAX_RAM_HISTORY: usize = 120;
const MAX_FRAME_HISTORY: usize = 30;
const RAM_SLOPE_MIN_MS: u64 = 15_000;
const RAM_CLIMB_WARN_MB_PER_MIN: f64 = 25.0;

#[derive(Debug, Clone, Copy, Default)]
struct PrevPipe {
    total_us: u64,
    total_count: u64,
    ema_ms: f64,
    peak_ms: f64,
}

pub struct ResMonEngine {
    prev_pipe: HashMap<String, PrevPipe>,
    ram_history: HashMap<u32, VecDeque<(u64, f64)>>,
    frame_history: HashMap<String, VecDeque<f32>>,
}

impl Default for ResMonEngine {
    fn default() -> Self {
        Self::new()
    }
}

impl ResMonEngine {
    pub fn new() -> Self {
        Self {
            prev_pipe: HashMap::new(),
            ram_history: HashMap::new(),
            frame_history: HashMap::new(),
        }
    }

    pub fn reset_history(&mut self) {
        self.prev_pipe.clear();
        self.ram_history.clear();
        self.frame_history.clear();
    }

    fn record_frame_history(&mut self, key: String, pct: f64) -> Vec<f32> {
        let hist = self.frame_history.entry(key).or_default();
        hist.push_back((pct as f32).clamp(0.0, 200.0));
        while hist.len() > MAX_FRAME_HISTORY {
            hist.pop_front();
        }
        hist.iter().copied().collect()
    }

    fn match_pipeline_key(node_name: &str) -> Option<&'static str> {
        for &(key, _) in PIPELINE_SPECS {
            if node_name == key || node_name.starts_with(&format!("{key}(")) {
                return Some(key);
            }
        }
        None
    }

    fn build_pipeline(&mut self, nodes: &[RawPipelineNode], budget_ms: f64) -> Vec<PipelineStage> {
        // Aggregate matching nodes by canonical key (in case multiple matches appear).
        let mut cur: HashMap<&'static str, (u64, u64, u64)> = HashMap::new();
        for n in nodes {
            if let Some(key) = Self::match_pipeline_key(&n.name) {
                let entry = cur.entry(key).or_insert((0, 0, 0));
                entry.0 = entry.0.saturating_add(n.total_us);
                entry.1 = entry.1.saturating_add(n.total_count);
                entry.2 = entry.2.max(n.max_us);
            }
        }

        // Drop cached baselines for stages that disappeared since the previous snapshot.
        self.prev_pipe.retain(|k, _| cur.contains_key(k.as_str()));

        let mut stages = Vec::with_capacity(PIPELINE_SPECS.len());
        for &(key, label) in PIPELINE_SPECS {
            let Some(&(total_us, total_count, max_us)) = cur.get(key) else {
                continue;
            };
            let prev = self.prev_pipe.entry(key.to_string()).or_default();
            let rolled_back = total_count < prev.total_count || total_us < prev.total_us;
            if rolled_back {
                prev.peak_ms = 0.0;
            }
            // libobs profiler_time_entry.time_delta is stored in microseconds (usec), NOT ns.
            let avg_ms = if prev.total_count == 0 || rolled_back {
                if total_count > 0 {
                    (total_us as f64 / total_count as f64) / 1e3
                } else {
                    0.0
                }
            } else if total_count > prev.total_count && total_us >= prev.total_us {
                let dt_us = total_us - prev.total_us;
                let dc = total_count - prev.total_count;
                let inst = (dt_us as f64 / dc as f64) / 1e3;
                if prev.ema_ms <= 0.0001 {
                    inst
                } else {
                    prev.ema_ms * 0.65 + inst * 0.35
                }
            } else {
                prev.ema_ms
            };

            let max_ms = (max_us as f64) / 1e3;
            prev.total_us = total_us;
            prev.total_count = total_count;
            prev.ema_ms = avg_ms;
            prev.peak_ms = prev.peak_ms.max(max_ms);

            let ref_budget = match key {
                "obs_hotkey_thread" => 25.0,
                _ => budget_ms,
            };
            let budget_pct = if ref_budget > 0.1 {
                (avg_ms / ref_budget) * 100.0
            } else {
                0.0
            };
            let severity = if budget_pct >= 85.0 {
                Severity::Crit
            } else if budget_pct >= 50.0 {
                Severity::Warn
            } else {
                Severity::Ok
            };

            stages.push(PipelineStage {
                key: key.to_string(),
                label: label.to_string(),
                avg_ms,
                max_ms: prev.peak_ms,
                budget_pct,
                severity,
            });
        }
        stages
    }

    fn estimate_vram_mb(src: &RawSource, enabled_video_filters: u32) -> f64 {
        if !src.has_video || src.width == 0 || src.height == 0 {
            return 0.0;
        }
        let base_bytes = (src.width as f64) * (src.height as f64) * 4.0;
        let passes = 1.0 + (enabled_video_filters as f64) + if src.is_media { 1.0 } else { 0.0 };
        (base_bytes * passes) / (1024.0 * 1024.0)
    }

    fn source_state(src: &RawSource) -> &'static str {
        if src.showing {
            "Visible"
        } else if src.active {
            "Active"
        } else if src.has_audio && !src.has_video && !src.muted {
            "Audio"
        } else {
            "Idle"
        }
    }

    pub fn push_snapshot(&mut self, snap: &RawResMonSnapshot, cfg: &ResMonConfig) -> ResMonView {
        let target_fps = if snap.target_fps.is_finite() && snap.target_fps >= 1.0 {
            snap.target_fps
        } else {
            60.0
        };
        let budget_ms = 1000.0 / target_fps;
        let pipeline = self.build_pipeline(&snap.pipeline, budget_ms);

        // Precompute source UUID -> scene names and detect multi-capture conflicts per scene.
        let mut capture_map: HashMap<&str, u32> = HashMap::new();
        let src_by_uuid: HashMap<&str, &RawSource> =
            snap.sources.iter().map(|s| (s.uuid.as_str(), s)).collect();

        let mut scene_capture_counts: HashMap<&str, u32> = HashMap::new();
        for sc in &snap.scenes {
            let mut cap_count = 0u32;
            for su in &sc.source_uuids {
                if let Some(s) = src_by_uuid.get(su.as_str()) {
                    if s.is_capture && (s.active || s.showing) {
                        cap_count += 1;
                    }
                }
            }
            scene_capture_counts.insert(sc.name.as_str(), cap_count);
            if cap_count >= 2 {
                for su in &sc.source_uuids {
                    if let Some(s) = src_by_uuid.get(su.as_str()) {
                        if s.is_capture {
                            let e = capture_map.entry(s.uuid.as_str()).or_insert(0);
                            *e = (*e).max(cap_count);
                        }
                    }
                }
            }
        }

        // Analyze every source and flatten all filters.
        let mut sources = Vec::with_capacity(snap.sources.len());
        let mut filters = Vec::new();
        let mut seen_hist_keys: std::collections::HashSet<String> =
            std::collections::HashSet::new();
        let mut max_vram_mb = 0.0f64;
        let mut active_sources = 0u32;
        let mut hidden_running = 0u32;
        let mut total_filters = 0u32;
        let mut enabled_filters = 0u32;
        let mut total_est_vram_mb = 0.0f64;

        for s in &snap.sources {
            let enabled_f = s.filters.iter().filter(|f| f.enabled).count() as u32;
            let total_f = s.filters.len() as u32;
            let enabled_vid_f = s.filters.iter().filter(|f| f.enabled && f.is_video).count() as u32;

            total_filters += total_f;
            enabled_filters += enabled_f;

            let is_active = s.active || s.showing;
            if is_active {
                active_sources += 1;
            }

            let est_vram_mb = Self::estimate_vram_mb(s, enabled_vid_f);
            if is_active {
                total_est_vram_mb += est_vram_mb;
            }
            max_vram_mb = max_vram_mb.max(est_vram_mb);

            let downscale_ratio = if s.showing
                && s.width > 0
                && s.height > 0
                && s.rendered_width > 0
                && s.rendered_height > 0
                && (s.width as u64) * (s.height as u64) >= 640 * 480
            {
                ((s.width as f64) * (s.height as f64))
                    / ((s.rendered_width as f64) * (s.rendered_height as f64))
            } else {
                1.0
            };

            let mut issues = Vec::new();
            let mut sev = if is_active {
                Severity::Ok
            } else {
                Severity::Idle
            };
            let mut quick_fix = String::new();
            let mut quick_fix_label = String::new();
            let cpu_ms = (s.tick_ms.max(0.0)) + (s.render_cpu_ms.max(0.0));
            let cpu_peak_ms = (s.tick_max_ms.max(0.0)) + (s.render_cpu_max_ms.max(0.0));
            let gpu_ms = s.render_gpu_ms.max(0.0);
            let gpu_peak_ms = s.render_gpu_max_ms.max(0.0);
            let total_ms = cpu_ms + gpu_ms;
            let frame_pct = if budget_ms > 0.1 {
                (total_ms / budget_ms) * 100.0
            } else {
                0.0
            };
            let frame_norm = (frame_pct / 50.0).clamp(0.0, 1.0);
            let mut impact = frame_pct * 4.0 + est_vram_mb + (enabled_f as f64) * 3.0;

            if frame_pct >= 50.0 {
                issues.push(format!("Heavy Frame Cost ({frame_pct:.0}%)"));
                sev = sev.max(Severity::Crit);
                impact += 120.0;
            } else if frame_pct >= 20.0 {
                issues.push(format!("High Frame Cost ({frame_pct:.0}%)"));
                sev = sev.max(Severity::Warn);
                impact += 60.0;
            }

            if s.async_input_fps >= 10.0
                && s.async_rendered_fps > 0.0
                && s.async_rendered_fps < s.async_input_fps * 0.85
            {
                issues.push(format!(
                    "Async FPS Drop ({:.1}/{:.1} fps)",
                    s.async_rendered_fps, s.async_input_fps
                ));
                sev = sev.max(Severity::Warn);
                impact += 35.0;
            }

            if s.missing_files > 0 {
                issues.push(format!("Missing Files ({})", s.missing_files));
                sev = sev.max(Severity::Crit);
                impact += 100.0;
            }

            if s.is_browser && !s.showing && !s.browser_shutdown_hidden && !s.scenes.is_empty() {
                issues.push("Hidden Browser Running".to_string());
                sev = sev.max(Severity::Warn);
                hidden_running += 1;
                impact += 80.0;
                if quick_fix.is_empty() {
                    quick_fix = "shutdown_hidden".to_string();
                    quick_fix_label = "Shutdown When Hidden".to_string();
                }
            } else if s.is_browser && !s.showing && !s.browser_shutdown_hidden {
                issues.push("Shutdown-When-Hidden Off".to_string());
                sev = sev.max(Severity::Ok);
                if quick_fix.is_empty() {
                    quick_fix = "shutdown_hidden".to_string();
                    quick_fix_label = "Shutdown When Hidden".to_string();
                }
            }

            if s.is_browser && s.browser_fps > 30 && s.active {
                issues.push(format!("High Browser FPS ({})", s.browser_fps));
                sev = sev.max(Severity::Warn);
                impact += 25.0;
            }

            if s.is_media && !s.showing && s.media_state == "playing" && !s.media_close_inactive {
                issues.push("Hidden Media Playing".to_string());
                sev = sev.max(Severity::Warn);
                hidden_running += 1;
                impact += 70.0;
                if quick_fix.is_empty() {
                    quick_fix = "close_inactive".to_string();
                    quick_fix_label = "Close When Inactive".to_string();
                }
            }

            if downscale_ratio >= cfg.oversize_ratio_warn && s.showing {
                issues.push(format!(
                    "Oversized Asset ({downscale_ratio:.1}x scaled down)"
                ));
                sev = sev.max(Severity::Warn);
                impact += downscale_ratio * 8.0;
            }

            if enabled_f >= cfg.filter_warn_count {
                issues.push(format!("Heavy Filter Stack ({enabled_f} active)"));
                sev = sev.max(Severity::Warn);
                impact += (enabled_f as f64) * 5.0;
            }

            if est_vram_mb >= cfg.vram_warn_mb && is_active {
                issues.push(format!("High VRAM ({est_vram_mb:.0} MB)"));
                sev = sev.max(if est_vram_mb >= cfg.vram_warn_mb * 2.5 {
                    Severity::Crit
                } else {
                    Severity::Warn
                });
            }

            if let Some(&cap_n) = capture_map.get(s.uuid.as_str()) {
                issues.push(format!("Capture Conflict ({cap_n} in scene)"));
                sev = sev.max(Severity::Warn);
                impact += 40.0;
            }

            if quick_fix.is_empty() && s.is_browser {
                quick_fix = "refresh_browser".to_string();
                quick_fix_label = "Refresh Browser".to_string();
            }

            let res_text = if s.width > 0 && s.height > 0 {
                if s.showing && s.rendered_width > 0 && s.rendered_height > 0 {
                    format!(
                        "{}x{} -> {}x{}",
                        s.width, s.height, s.rendered_width, s.rendered_height
                    )
                } else {
                    format!("{}x{}", s.width, s.height)
                }
            } else if s.has_audio {
                "Audio".to_string()
            } else {
                "—".to_string()
            };

            let scenes_text = if s.scenes.is_empty() {
                "Global".to_string()
            } else if s.scenes.len() <= 2 {
                s.scenes.join(", ")
            } else {
                format!("{}, +{}", s.scenes[0], s.scenes.len() - 1)
            };

            for f in &s.filters {
                let kind = if f.is_video && f.is_audio {
                    "Video + Audio"
                } else if f.is_video {
                    "Video"
                } else if f.is_audio {
                    "Audio"
                } else {
                    "Filter"
                };
                let f_cpu = f.tick_ms.max(0.0) + f.render_cpu_ms.max(0.0);
                let f_gpu = f.render_gpu_ms.max(0.0);
                let f_total = f_cpu + f_gpu;
                let f_pct = if budget_ms > 0.1 {
                    (f_total / budget_ms) * 100.0
                } else {
                    0.0
                };
                let f_sev = if !f.enabled || !is_active {
                    Severity::Idle
                } else if f_pct >= 50.0 {
                    Severity::Crit
                } else if f_pct >= 20.0 {
                    Severity::Warn
                } else {
                    Severity::Ok
                };
                let f_key = format!("flt:{}", f.uuid);
                let f_hist = self.record_frame_history(f_key.clone(), f_pct);
                seen_hist_keys.insert(f_key);
                filters.push(FilterRow {
                    uuid: f.uuid.clone(),
                    parent_uuid: s.uuid.clone(),
                    parent_name: s.name.clone(),
                    name: f.name.clone(),
                    id: f.id.clone(),
                    display_type: f.display_type.clone(),
                    kind: kind.to_string(),
                    enabled: f.enabled,
                    parent_active: is_active,
                    cpu_ms: f_cpu,
                    gpu_ms: f_gpu,
                    total_ms: f_total,
                    frame_pct: f_pct,
                    frame_norm: (f_pct / 50.0).clamp(0.0, 1.0),
                    frame_history: f_hist,
                    severity: f_sev,
                });
            }

            let src_key = format!("src:{}", s.uuid);
            let src_hist = self.record_frame_history(src_key.clone(), frame_pct);
            seen_hist_keys.insert(src_key);

            let issues_text = issues.join(" · ");
            sources.push(SourceRow {
                uuid: s.uuid.clone(),
                name: s.name.clone(),
                id: s.id.clone(),
                display_type: s.display_type.clone(),
                state: Self::source_state(s).to_string(),
                active: s.active,
                showing: s.showing,
                muted: s.muted,
                has_video: s.has_video,
                has_audio: s.has_audio,
                in_current_scene: s.in_current_scene,
                is_browser: s.is_browser,
                is_media: s.is_media,
                scenes_text,
                scene_count: s.scenes.len() as u32,
                width: s.width,
                height: s.height,
                rendered_width: s.rendered_width,
                rendered_height: s.rendered_height,
                res_text,
                est_vram_mb,
                vram_norm: 0.0,
                cpu_ms,
                cpu_peak_ms,
                gpu_ms,
                gpu_peak_ms,
                total_ms,
                frame_pct,
                frame_norm,
                frame_history: src_hist,
                async_input_fps: s.async_input_fps,
                async_rendered_fps: s.async_rendered_fps,
                browser_url: s.browser_url.clone(),
                downscale_ratio,
                enabled_filters: enabled_f,
                total_filters: total_f,
                issues,
                issues_text,
                quick_fix,
                quick_fix_label,
                severity: sev,
                impact_score: impact,
            });
        }

        // Normalize source VRAM bars relative to max (or warn threshold).
        let vram_scale = max_vram_mb.max(cfg.vram_warn_mb).max(1.0);
        for row in &mut sources {
            row.vram_norm = (row.est_vram_mb / vram_scale).clamp(0.0, 1.0);
        }

        // Sort sources by impact score descending by default.
        sources.sort_by(|a, b| {
            b.impact_score
                .partial_cmp(&a.impact_score)
                .unwrap_or(std::cmp::Ordering::Equal)
                .then_with(|| a.name.cmp(&b.name))
        });

        let src_row_by_uuid: HashMap<&str, &SourceRow> =
            sources.iter().map(|r| (r.uuid.as_str(), r)).collect();

        // Build scene rollups.
        let mut scenes = Vec::with_capacity(snap.scenes.len());
        let mut max_scene_vram = 0.0f64;
        for sc in &snap.scenes {
            let mut active_cnt = 0u32;
            let mut f_cnt = 0u32;
            let mut vram_sum = 0.0f64;
            let mut issue_cnt = 0u32;
            let mut heaviest_name = "—".to_string();
            let mut heaviest_vram = -1.0f64;
            let mut sev = if sc.is_current {
                Severity::Ok
            } else {
                Severity::Idle
            };

            for su in &sc.source_uuids {
                if let Some(sr) = src_row_by_uuid.get(su.as_str()) {
                    if sr.active || sr.showing {
                        active_cnt += 1;
                    }
                    f_cnt += sr.enabled_filters;
                    vram_sum += sr.est_vram_mb;
                    if sr.severity >= Severity::Warn {
                        issue_cnt += sr.issues.len() as u32;
                        sev = sev.max(sr.severity);
                    }
                    if sr.est_vram_mb > heaviest_vram {
                        heaviest_vram = sr.est_vram_mb;
                        heaviest_name = sr.name.clone();
                    }
                }
            }
            max_scene_vram = max_scene_vram.max(vram_sum);
            let cap_n = scene_capture_counts
                .get(sc.name.as_str())
                .copied()
                .unwrap_or(0);
            if cap_n >= 2 {
                sev = sev.max(Severity::Warn);
            }
            let status = if sc.is_current {
                "Program"
            } else if sc.is_preview {
                "Preview"
            } else {
                "Idle"
            };
            let sc_cpu = sc.tick_ms.max(0.0) + sc.render_cpu_ms.max(0.0);
            let sc_gpu = sc.render_gpu_ms.max(0.0);
            let sc_total = sc_cpu + sc_gpu;
            let sc_pct = if budget_ms > 0.1 {
                (sc_total / budget_ms) * 100.0
            } else {
                0.0
            };
            if sc_pct >= 50.0 {
                sev = sev.max(Severity::Crit);
            } else if sc_pct >= 20.0 {
                sev = sev.max(Severity::Warn);
            }
            let sc_active = sc.is_current || sc.is_preview;
            for f in &sc.filters {
                total_filters += 1;
                if f.enabled {
                    enabled_filters += 1;
                    f_cnt += 1;
                }
                let kind = if f.is_video && f.is_audio {
                    "Video + Audio"
                } else if f.is_video {
                    "Video"
                } else if f.is_audio {
                    "Audio"
                } else {
                    "Filter"
                };
                let f_cpu = f.tick_ms.max(0.0) + f.render_cpu_ms.max(0.0);
                let f_gpu = f.render_gpu_ms.max(0.0);
                let f_total = f_cpu + f_gpu;
                let f_pct = if budget_ms > 0.1 {
                    (f_total / budget_ms) * 100.0
                } else {
                    0.0
                };
                let f_sev = if !f.enabled || !sc_active {
                    Severity::Idle
                } else if f_pct >= 50.0 {
                    Severity::Crit
                } else if f_pct >= 20.0 {
                    Severity::Warn
                } else {
                    Severity::Ok
                };
                let f_key = format!("flt:{}", f.uuid);
                let f_hist = self.record_frame_history(f_key.clone(), f_pct);
                seen_hist_keys.insert(f_key);
                filters.push(FilterRow {
                    uuid: f.uuid.clone(),
                    parent_uuid: sc.uuid.clone(),
                    parent_name: format!("{} (Scene)", sc.name),
                    name: f.name.clone(),
                    id: f.id.clone(),
                    display_type: f.display_type.clone(),
                    kind: kind.to_string(),
                    enabled: f.enabled,
                    parent_active: sc_active,
                    cpu_ms: f_cpu,
                    gpu_ms: f_gpu,
                    total_ms: f_total,
                    frame_pct: f_pct,
                    frame_norm: (f_pct / 50.0).clamp(0.0, 1.0),
                    frame_history: f_hist,
                    severity: f_sev,
                });
            }

            let sc_key = format!("scn:{}", sc.uuid);
            let sc_hist = self.record_frame_history(sc_key.clone(), sc_pct);
            seen_hist_keys.insert(sc_key);

            scenes.push(SceneRow {
                uuid: sc.uuid.clone(),
                name: sc.name.clone(),
                status: status.to_string(),
                is_current: sc.is_current,
                source_count: sc.source_uuids.len() as u32,
                active_count: active_cnt,
                filter_count: f_cnt,
                est_vram_mb: vram_sum,
                vram_norm: 0.0,
                cpu_ms: sc_cpu,
                gpu_ms: sc_gpu,
                total_ms: sc_total,
                frame_pct: sc_pct,
                frame_norm: (sc_pct / 50.0).clamp(0.0, 1.0),
                frame_history: sc_hist,
                capture_count: cap_n,
                issue_count: issue_cnt,
                heaviest_source: heaviest_name,
                severity: sev,
            });
        }
        self.frame_history.retain(|k, _| seen_hist_keys.contains(k));
        let scene_vram_scale = max_scene_vram.max(cfg.vram_warn_mb).max(1.0);
        for sc in &mut scenes {
            sc.vram_norm = (sc.est_vram_mb / scene_vram_scale).clamp(0.0, 1.0);
        }

        // Track process RAM slopes & build process rows.
        let live_pids: HashMap<u32, ()> = snap.processes.iter().map(|p| (p.pid, ())).collect();
        self.ram_history
            .retain(|pid, _| live_pids.contains_key(pid));

        let mut processes = Vec::with_capacity(snap.processes.len());
        let mut max_proc_ram = 0.0f64;
        let mut total_ram_mb = 0.0f64;
        let mut total_cpu_pct = 0.0f64;
        let mut browser_proc_count = 0u32;
        let mut browser_ram_mb = 0.0f64;

        for p in &snap.processes {
            total_ram_mb += p.ram_mb;
            total_cpu_pct += p.cpu_pct;
            max_proc_ram = max_proc_ram.max(p.ram_mb);
            let is_browser_proc = p.name.to_ascii_lowercase().contains("browser");
            if is_browser_proc {
                browser_proc_count += 1;
                browser_ram_mb += p.ram_mb;
            }

            let hist = self.ram_history.entry(p.pid).or_default();
            hist.push_back((snap.timestamp_ms, p.ram_mb));
            while hist.len() > MAX_RAM_HISTORY {
                hist.pop_front();
            }
            let slope = if hist.len() >= 4 {
                let (t0, m0) = hist.front().copied().unwrap_or((0, 0.0));
                let (t1, m1) = hist.back().copied().unwrap_or((0, 0.0));
                let dt_ms = t1.saturating_sub(t0);
                if dt_ms >= RAM_SLOPE_MIN_MS {
                    ((m1 - m0) / (dt_ms as f64 / 1000.0)) * 60.0
                } else {
                    0.0
                }
            } else {
                0.0
            };

            let mut issues = Vec::new();
            let mut sev = Severity::Ok;
            if is_browser_proc && p.ram_mb >= cfg.browser_ram_warn_mb {
                issues.push(format!("High Browser RAM ({:.0} MB)", p.ram_mb));
                sev = sev.max(Severity::Warn);
            }
            if slope >= RAM_CLIMB_WARN_MB_PER_MIN {
                issues.push(format!("RAM Climbing (+{slope:.0} MB/min)"));
                sev = sev.max(Severity::Warn);
            }
            if p.cpu_pct >= 25.0 {
                issues.push(format!("High CPU ({:.1}%)", p.cpu_pct));
                sev = sev.max(if p.cpu_pct >= 45.0 {
                    Severity::Crit
                } else {
                    Severity::Warn
                });
            }

            let issues_text = issues.join(" · ");
            processes.push(ProcessRow {
                pid: p.pid,
                parent_pid: p.parent_pid,
                name: p.name.clone(),
                role: p.role.clone(),
                cpu_pct: p.cpu_pct,
                ram_mb: p.ram_mb,
                ram_norm: 0.0,
                ram_slope_mb_per_min: slope,
                threads: p.threads,
                handles: p.handles,
                severity: sev,
                issues,
                issues_text,
            });
        }
        let proc_ram_scale = max_proc_ram.max(cfg.browser_ram_warn_mb).max(1.0);
        for p in &mut processes {
            p.ram_norm = (p.ram_mb / proc_ram_scale).clamp(0.0, 1.0);
        }
        processes.sort_by(|a, b| {
            b.ram_mb
                .partial_cmp(&a.ram_mb)
                .unwrap_or(std::cmp::Ordering::Equal)
        });

        let src_issues: u32 = sources
            .iter()
            .filter(|s| s.severity >= Severity::Warn)
            .map(|s| s.issues.len() as u32)
            .sum();
        let proc_issues: u32 = processes
            .iter()
            .filter(|p| p.severity >= Severity::Warn)
            .map(|p| p.issues.len() as u32)
            .sum();
        let issue_count = src_issues + proc_issues;

        let mut overall = Severity::Ok;
        for st in &pipeline {
            overall = overall.max(st.severity);
        }
        for s in &sources {
            if s.severity >= Severity::Warn {
                overall = overall.max(s.severity);
            }
        }
        for p in &processes {
            if p.severity >= Severity::Warn {
                overall = overall.max(p.severity);
            }
        }

        ResMonView {
            current_scene: snap.current_scene.clone(),
            frame_budget_ms: budget_ms,
            pipeline,
            sources,
            scenes,
            filters,
            processes,
            summary: ResMonSummary {
                total_sources: snap.sources.len() as u32,
                active_sources,
                hidden_running,
                total_filters,
                enabled_filters,
                total_est_vram_mb,
                total_ram_mb,
                total_cpu_pct,
                browser_proc_count,
                browser_ram_mb,
                issue_count,
                profiler_available: snap.profiler_available,
                overall,
            },
        }
    }
}

pub fn format_resource_report(view: &ResMonView) -> String {
    let mut out = String::new();
    out.push_str(&format!(
        "OBS Resource Monitor Report (Plexus Forge v1.0.2)\nScene: {} | Frame Budget: {:.2} ms | Sources: {} active / {} total | Est. VRAM: {:.0} MB | Total RAM (OBS + CEF): {:.0} MB | Issues: {}\n",
        if view.current_scene.is_empty() {
            "(none)"
        } else {
            &view.current_scene
        },
        view.frame_budget_ms,
        view.summary.active_sources,
        view.summary.total_sources,
        view.summary.total_est_vram_mb,
        view.summary.total_ram_mb,
        view.summary.issue_count
    ));

    if !view.pipeline.is_empty() {
        out.push_str("\nPipeline Timings:\n");
        for st in &view.pipeline {
            out.push_str(&format!(
                "- {:<10} avg {:>6.2} ms | peak {:>6.2} ms ({:.0}% budget)\n",
                st.label, st.avg_ms, st.max_ms, st.budget_pct
            ));
        }
    }

    let flagged: Vec<&SourceRow> = view
        .sources
        .iter()
        .filter(|s| s.severity >= Severity::Warn)
        .collect();
    if !flagged.is_empty() {
        out.push_str("\nFlagged Sources:\n");
        for s in flagged.iter().take(15) {
            out.push_str(&format!(
                "- {} [{}] ({}): {}\n",
                s.name, s.display_type, s.state, s.issues_text
            ));
        }
    }

    out.push_str("\nTop Sources by Frame Cost / Impact:\n");
    for s in view.sources.iter().take(10) {
        out.push_str(&format!(
            "- {:<24} {:<14} CPU {:>5.2}ms | GPU {:>5.2}ms ({:>4.1}%) | {:>6.1} MB | {} flt\n",
            s.name,
            s.display_type,
            s.cpu_ms,
            s.gpu_ms,
            s.frame_pct,
            s.est_vram_mb,
            s.enabled_filters
        ));
    }

    if !view.processes.is_empty() {
        out.push_str("\nProcesses:\n");
        for p in &view.processes {
            out.push_str(&format!(
                "- PID {:<6} {:<22} ({:<12}) CPU {:>4.1}% | RAM {:>6.0} MB | trend {:+.1} MB/min\n",
                p.pid, p.name, p.role, p.cpu_pct, p.ram_mb, p.ram_slope_mb_per_min
            ));
        }
    }
    out
}
