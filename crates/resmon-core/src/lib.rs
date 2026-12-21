pub mod analyzer;
pub mod config;
pub mod model;
pub mod svg;

pub use analyzer::{format_resource_report, ResMonEngine};
pub use config::{load_config, save_config, ResMonConfig};
pub use model::{
    FilterRow, PipelineStage, ProcessRow, RawFilter, RawPipelineNode, RawProcess,
    RawResMonSnapshot, RawScene, RawSource, ResMonSummary, ResMonView, SceneRow, Severity,
    SourceRow,
};
pub use svg::{compile_svg_path, ui_icon, PathOp, SvgError};

#[cfg(test)]
mod tests {
    use super::*;
    use std::time::{SystemTime, UNIX_EPOCH};

    fn sample_source(uuid: &str, name: &str) -> RawSource {
        RawSource {
            uuid: uuid.into(),
            name: name.into(),
            id: "image_source".into(),
            display_type: "Image".into(),
            active: true,
            showing: true,
            muted: false,
            width: 1920,
            height: 1080,
            rendered_width: 1920,
            rendered_height: 1080,
            in_current_scene: true,
            scenes: vec!["Main".into()],
            filters: vec![],
            has_video: true,
            has_audio: false,
            tick_ms: 0.0,
            tick_max_ms: 0.0,
            render_cpu_ms: 0.0,
            render_cpu_max_ms: 0.0,
            render_gpu_ms: 0.0,
            render_gpu_max_ms: 0.0,
            async_input_fps: 0.0,
            async_rendered_fps: 0.0,
            is_browser: false,
            browser_shutdown_hidden: false,
            browser_url: String::new(),
            browser_fps: 0,
            is_media: false,
            media_state: String::new(),
            media_close_inactive: false,
            missing_files: 0,
            is_capture: false,
        }
    }

    fn base_snap(ts_ms: u64) -> RawResMonSnapshot {
        RawResMonSnapshot {
            timestamp_ms: ts_ms,
            target_fps: 60.0,
            profiler_available: true,
            current_scene: "Main".into(),
            pipeline: vec![],
            sources: vec![],
            scenes: vec![RawScene {
                uuid: "sc-main".into(),
                name: "Main".into(),
                is_current: true,
                is_preview: false,
                source_uuids: vec![],
                filters: vec![],
                tick_ms: 0.0,
                render_cpu_ms: 0.0,
                render_gpu_ms: 0.0,
            }],
            processes: vec![],
        }
    }

    #[test]
    fn computes_profiler_deltas_correctly() {
        let cfg = ResMonConfig::default();
        let mut eng = ResMonEngine::new();
        // libobs profiler_time_entry.time_delta is in microseconds (usec)
        let mut s1 = base_snap(1000);
        s1.pipeline.push(RawPipelineNode {
            name: "obs_graphics_thread(16.6667 ms)".into(),
            total_us: 2_000 * 60,
            total_count: 60,
            max_us: 5_000,
        });
        let v1 = eng.push_snapshot(&s1, &cfg);
        assert_eq!(v1.pipeline.len(), 1);
        assert!((v1.pipeline[0].avg_ms - 2.0).abs() < 0.05);

        let mut s2 = base_snap(2000);
        s2.pipeline.push(RawPipelineNode {
            name: "obs_graphics_thread(16.6667 ms)".into(),
            total_us: 2_000 * 60 + 10_000 * 60,
            total_count: 120,
            max_us: 12_000,
        });
        let v2 = eng.push_snapshot(&s2, &cfg);
        assert!(v2.pipeline[0].avg_ms > 4.0);
        assert!((v2.pipeline[0].max_ms - 12.0).abs() < 0.05);
    }

    #[test]
    fn ranks_heavy_cpu_gpu_source_by_frame_budget_percentage() {
        let cfg = ResMonConfig::default();
        let mut eng = ResMonEngine::new();
        let mut s = base_snap(1000);
        let light = sample_source("s-light", "Static Logo");
        let mut heavy = sample_source("s-heavy", "Blur Shader");
        heavy.tick_ms = 0.5;
        heavy.render_cpu_ms = 2.0;
        heavy.render_gpu_ms = 7.5; // 10.0 ms / 16.67 ms = 60% Crit
        s.sources.push(light);
        s.sources.push(heavy);
        let v = eng.push_snapshot(&s, &cfg);
        assert_eq!(v.sources[0].name, "Blur Shader");
        assert!((v.sources[0].cpu_ms - 2.5).abs() < 0.01);
        assert!((v.sources[0].gpu_ms - 7.5).abs() < 0.01);
        assert!(v.sources[0].frame_pct >= 59.0);
        assert_eq!(v.sources[0].severity, Severity::Crit);
        assert!(v.sources[0]
            .issues
            .iter()
            .any(|i| i.contains("Heavy Frame Cost")));
    }

    #[test]
    fn flags_hidden_running_browser_with_quick_fix() {
        let cfg = ResMonConfig::default();
        let mut eng = ResMonEngine::new();
        let mut s = base_snap(1000);
        let mut br = sample_source("u1", "Alerts Overlay");
        br.id = "browser_source".into();
        br.display_type = "Browser".into();
        br.is_browser = true;
        br.showing = false;
        br.active = false; // Even off-scene, shutdown=false keeps CEF renderer alive in RAM
        br.browser_shutdown_hidden = false;
        br.browser_fps = 60;
        s.sources.push(br);
        let v = eng.push_snapshot(&s, &cfg);
        assert_eq!(v.summary.hidden_running, 1);
        assert_eq!(v.sources[0].quick_fix, "shutdown_hidden");
        assert!(v.sources[0]
            .issues
            .iter()
            .any(|i| i.contains("Hidden Browser")));
    }

    #[test]
    fn detects_async_fps_stutter_on_capture_or_camera() {
        let cfg = ResMonConfig::default();
        let mut eng = ResMonEngine::new();
        let mut s = base_snap(1000);
        let mut cam = sample_source("cam1", "Facecam");
        cam.id = "dshow_input".into();
        cam.async_input_fps = 60.0;
        cam.async_rendered_fps = 42.0; // 70% < 85%
        s.sources.push(cam);
        let v = eng.push_snapshot(&s, &cfg);
        assert_eq!(v.sources[0].severity, Severity::Warn);
        assert!(v.sources[0]
            .issues
            .iter()
            .any(|i| i.contains("Async FPS Drop")));
    }

    #[test]
    fn flags_hidden_playing_media_source() {
        let cfg = ResMonConfig::default();
        let mut eng = ResMonEngine::new();
        let mut s = base_snap(1000);
        let mut m = sample_source("m1", "Background Video");
        m.id = "ffmpeg_source".into();
        m.display_type = "Media".into();
        m.is_media = true;
        m.showing = false;
        m.active = true;
        m.media_state = "playing".into();
        m.media_close_inactive = false;
        s.sources.push(m);
        let v = eng.push_snapshot(&s, &cfg);
        assert_eq!(v.summary.hidden_running, 1);
        assert_eq!(v.sources[0].quick_fix, "close_inactive");
    }

    #[test]
    fn detects_oversized_downscaled_asset() {
        let cfg = ResMonConfig::default();
        let mut eng = ResMonEngine::new();
        let mut s = base_snap(1000);
        let mut img = sample_source("i1", "Huge 4K Badge");
        img.width = 3840;
        img.height = 2160;
        img.rendered_width = 240;
        img.rendered_height = 135;
        s.sources.push(img);
        let v = eng.push_snapshot(&s, &cfg);
        assert!(v.sources[0].downscale_ratio > 200.0);
        assert!(v.sources[0]
            .issues
            .iter()
            .any(|i| i.contains("Oversized Asset")));
    }

    #[test]
    fn detects_multi_capture_conflict_in_same_scene() {
        let cfg = ResMonConfig::default();
        let mut eng = ResMonEngine::new();
        let mut s = base_snap(1000);
        let mut g1 = sample_source("c1", "Game Capture");
        g1.is_capture = true;
        let mut g2 = sample_source("c2", "Display Capture");
        g2.is_capture = true;
        s.scenes[0].source_uuids = vec!["c1".into(), "c2".into()];
        s.sources.push(g1);
        s.sources.push(g2);
        let v = eng.push_snapshot(&s, &cfg);
        assert!(v
            .sources
            .iter()
            .all(|r| r.issues.iter().any(|i| i.contains("Capture Conflict"))));
        assert_eq!(v.scenes[0].capture_count, 2);
    }

    #[test]
    fn detects_heavy_filter_stack_and_missing_files() {
        let cfg = ResMonConfig::default();
        let mut eng = ResMonEngine::new();
        let mut s = base_snap(1000);
        let mut src = sample_source("f1", "Webcam");
        src.missing_files = 1;
        for i in 0..4 {
            src.filters.push(RawFilter {
                uuid: format!("fl-{i}"),
                name: format!("Filter {i}"),
                id: "color_filter".into(),
                display_type: "Color".into(),
                enabled: true,
                is_video: true,
                is_audio: false,
                tick_ms: 0.0,
                render_cpu_ms: 0.0,
                render_gpu_ms: 0.0,
            });
        }
        s.sources.push(src);
        let v = eng.push_snapshot(&s, &cfg);
        assert_eq!(v.filters.len(), 4);
        assert_eq!(v.sources[0].severity, Severity::Crit);
        assert!(v.sources[0]
            .issues
            .iter()
            .any(|i| i.contains("Missing Files")));
        assert!(v.sources[0]
            .issues
            .iter()
            .any(|i| i.contains("Heavy Filter Stack")));
    }

    #[test]
    fn detects_per_pid_ram_climbing_slope() {
        let cfg = ResMonConfig::default();
        let mut eng = ResMonEngine::new();
        let mut last = None;
        for i in 0..20u64 {
            let mut s = base_snap(10_000 + i * 1000);
            s.processes.push(RawProcess {
                pid: 4242,
                parent_pid: 1000,
                name: "obs-browser-page.exe".into(),
                role: "Browser".into(),
                cpu_pct: 4.2,
                ram_mb: 300.0 + (i as f64) * 2.0, // +120 MB/min
                threads: 18,
                handles: 400,
            });
            last = Some(eng.push_snapshot(&s, &cfg));
        }
        let v = last.unwrap();
        assert!(v.processes[0].ram_slope_mb_per_min > 80.0);
        assert!(v.processes[0]
            .issues
            .iter()
            .any(|i| i.contains("RAM Climbing")));
    }

    #[test]
    fn estimates_vram_with_video_filter_passes() {
        let cfg = ResMonConfig::default();
        let mut eng = ResMonEngine::new();
        let mut s = base_snap(1000);
        let mut src = sample_source("v1", "Cam");
        src.filters.push(RawFilter {
            uuid: "fv1".into(),
            name: "LUT".into(),
            id: "clut_filter".into(),
            display_type: "LUT".into(),
            enabled: true,
            is_video: true,
            is_audio: false,
            ..Default::default()
        });
        s.sources.push(src);
        let v = eng.push_snapshot(&s, &cfg);
        // 1920*1080*4 = 8.2944 MB * 2 passes ≈ 15.82 MiB
        assert!((v.sources[0].est_vram_mb - 15.82).abs() < 0.2);
    }

    #[test]
    fn formats_diagnostic_report() {
        let cfg = ResMonConfig::default();
        let mut eng = ResMonEngine::new();
        let mut s = base_snap(1000);
        s.sources.push(sample_source("u1", "Main Cam"));
        let v = eng.push_snapshot(&s, &cfg);
        let rep = format_resource_report(&v);
        assert!(rep.contains("OBS Resource Monitor Report"));
        assert!(rep.contains("Main Cam"));
    }

    #[test]
    fn compiles_all_builtin_ui_icons() {
        for name in [
            "gear",
            "refresh",
            "copy",
            "eye",
            "eye_off",
            "volume_off",
            "wrench",
            "warning",
            "check",
            "play",
            "pause",
            "filter",
            "layers",
            "cpu",
        ] {
            let (d, vb) = ui_icon(name).expect(name);
            let ops = compile_svg_path(d, vb).expect(name);
            assert!(!ops.is_empty(), "{name} produced no ops");
        }
    }

    #[test]
    fn saves_and_loads_config_atomically() {
        let dir = std::env::temp_dir().join(format!(
            "obs_resmon_cfg_test_{}",
            SystemTime::now()
                .duration_since(UNIX_EPOCH)
                .unwrap_or_default()
                .as_nanos()
        ));
        let path = dir.join("config.json");
        let mut cfg = ResMonConfig {
            poll_interval_ms: 250, // clamped to 500
            default_tab: "processes".into(),
            filter_warn_count: 6,
            header_sources: "AAAA".into(),
            ..Default::default()
        };
        cfg.sanitize();
        assert_eq!(cfg.poll_interval_ms, 500);
        save_config(&path, &cfg).unwrap();
        let loaded = load_config(&path);
        assert_eq!(loaded.poll_interval_ms, 500);
        assert_eq!(loaded.default_tab, "processes");
        assert_eq!(loaded.filter_warn_count, 6);
        assert_eq!(loaded.header_sources, "AAAA");
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn includes_scene_level_filters_and_rolls_frame_history() {
        let cfg = ResMonConfig::default();
        let mut eng = ResMonEngine::new();
        for tick in 0..35u64 {
            let mut s = base_snap(1000 + tick * 1000);
            s.scenes[0].filters.push(RawFilter {
                uuid: "sf-1".into(),
                name: "Scene Blur".into(),
                id: "blur_filter".into(),
                display_type: "Blur".into(),
                enabled: true,
                is_video: true,
                is_audio: false,
                ..Default::default()
            });
            let mut src = sample_source("u1", "Cam");
            src.render_gpu_ms = (tick % 5) as f64;
            s.sources.push(src);
            let v = eng.push_snapshot(&s, &cfg);
            if tick == 34 {
                assert_eq!(v.filters.len(), 1);
                assert!(v.filters[0].parent_name.contains("(Scene)"));
                assert_eq!(v.scenes[0].filter_count, 1);
                assert_eq!(v.sources[0].frame_history.len(), 30);
            }
        }
        // Removing source prunes stale history cleanly
        let v_empty = eng.push_snapshot(&base_snap(40_000), &cfg);
        assert!(v_empty.sources.is_empty());
        assert_eq!(v_empty.filters.len(), 0);
    }

    #[test]
    fn profiler_counter_rollback_resets_stale_ema_and_peak() {
        let cfg = ResMonConfig::default();
        let mut eng = ResMonEngine::new();

        let mut s1 = base_snap(1000);
        s1.pipeline.push(RawPipelineNode {
            name: "render_video".into(),
            total_us: 80_000,
            total_count: 10,
            max_us: 15_000,
        });
        let v1 = eng.push_snapshot(&s1, &cfg);
        assert!((v1.pipeline[0].avg_ms - 8.0).abs() < 0.01);
        assert!((v1.pipeline[0].max_ms - 15.0).abs() < 0.01);

        // Simulate profiler reset: counters drop back down to much lower values.
        let mut s2 = base_snap(2000);
        s2.pipeline.push(RawPipelineNode {
            name: "render_video".into(),
            total_us: 4_000,
            total_count: 4,
            max_us: 2_000,
        });
        let v2 = eng.push_snapshot(&s2, &cfg);
        assert!((v2.pipeline[0].avg_ms - 1.0).abs() < 0.01, "expected fresh 1.0 ms avg after rollback, got {}", v2.pipeline[0].avg_ms);
        assert!((v2.pipeline[0].max_ms - 2.0).abs() < 0.01, "expected reset peak 2.0 ms after rollback, got {}", v2.pipeline[0].max_ms);
    }

    #[test]
    fn disappeared_pipeline_stage_clears_cached_baseline() {
        let cfg = ResMonConfig::default();
        let mut eng = ResMonEngine::new();

        let mut s1 = base_snap(1000);
        s1.pipeline.push(RawPipelineNode {
            name: "render_video".into(),
            total_us: 100_000,
            total_count: 10,
            max_us: 20_000,
        });
        let _ = eng.push_snapshot(&s1, &cfg);

        // Stage disappears for one tick.
        let _ = eng.push_snapshot(&base_snap(2000), &cfg);

        // Stage returns with completely new cumulative numbers (even if larger than before).
        let mut s3 = base_snap(3000);
        s3.pipeline.push(RawPipelineNode {
            name: "render_video".into(),
            total_us: 20_000,
            total_count: 20,
            max_us: 2_000,
        });
        let v3 = eng.push_snapshot(&s3, &cfg);
        assert!((v3.pipeline[0].avg_ms - 1.0).abs() < 0.01);
        assert!((v3.pipeline[0].max_ms - 2.0).abs() < 0.01);
    }
}
