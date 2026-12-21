#pragma once

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>

class ObsCollector {
public:
    ObsCollector();
    ~ObsCollector();

    void set_profiler_active(bool enable, bool enable_gpu);
    bool has_source_profiler() const { return profiler_available_; }
    void clear_caches();

    QJsonObject collect_snapshot();

    // Task Manager actions (safe UUID lookup + refcount discipline)
    bool toggle_visibility_in_current_scene(const QString &source_uuid);
    bool toggle_mute(const QString &source_uuid);
    bool toggle_filter_enabled(const QString &filter_uuid);
    bool refresh_browser_source(const QString &source_uuid);
    bool apply_quick_fix(const QString &source_uuid, const QString &fix_kind);
    void open_source_properties(const QString &source_uuid);
    void open_source_filters(const QString &source_uuid);
    void switch_to_scene(const QString &scene_uuid);

private:
    struct ProcSample {
        unsigned long long sys_time = 0;
        unsigned long long proc_time = 0;
    };

    QJsonArray collect_pipeline();
    QJsonArray collect_processes();

    QHash<unsigned long, ProcSample> prev_proc_;
    QHash<QString, int> missing_file_cache_;
    int tick_count_ = 0;
    bool profiler_available_ = false;
    bool profiler_enabled_ = false;
    bool gpu_profiler_enabled_ = false;
};
